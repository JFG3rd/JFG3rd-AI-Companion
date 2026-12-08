"""The listening service (Milestone 4 slice B, stage 3): when the robot listens, and what it heard.

Three modes, saved in state/listen.json and switched in the panel or the console:

* ``tap`` (default): a click on the body's Talk key (or ``listen``) hears one sentence;
* ``wake``: the microphone stays on and a wake phrase starts one sentence; the robot
  answers "Yes?" first. Either a trained openWakeWord model (state/wake/*.onnx) or a
  phrase typed in the panel ("say:hey robot"), spotted by Whisper in short utterances;
  words said after a typed phrase in the same breath are the sentence;
* ``always``: every sentence it hears is taken as meant for it.

The Talk key works in every mode. Privacy (the body's red key) stops everything:
the body sends no sound then, whatever the Pi asks. While the robot speaks it does
not listen (it would hear itself). What it heard goes to the log, the panel and,
as a short card, the body; replies come with slice C (echo) and M6 (Claude).
"""

from __future__ import annotations

import asyncio
import contextlib
import importlib.util
import json
import logging
import re
import sys
import time
from collections import deque
from collections.abc import AsyncIterator, Awaitable, Callable
from difflib import SequenceMatcher
from pathlib import Path
from typing import Any

from companion.audio.commands import CommandContext, match_command, run_command
from companion.audio.hub import AudioHub
from companion.audio.listen import MicRecorder
from companion.audio.replies import REPLY_MODES, reply_for
from companion.audio.stt import SttUnavailable, Transcript, WhisperStt
from companion.llm.claude import SPOKEN_ERRORS, ClaudeError
from companion.llm.sentences import sentences
from companion.llm.tags import implied_gesture, split_tags, strip_tags
from companion.stackchan.protocol import MsgType, Role, display_text_fields
from companion.stackchan.websocket import DeviceServer, NotConnectedError
from companion.workspace import describe

log = logging.getLogger(__name__)

MODES = ("tap", "wake", "always")
CARD_ID = "listen"
FOLLOW_UP_S = 6.0  # after a spoken Claude answer it listens this long for more, no wake phrase (slice D)
FOLLOW_UP_RANGE = (2.0, 20.0)  # what the setting allows (0 switches it off)
BARGE_MARGIN_DB = 14  # barge-in: a voice must reach -55 dBFS + this after the echo canceller (-41)
BARGE_MARGIN_RANGE = (3, 30)
# The body camera (2026-12-04): what is shown on the Workspace page, and what Claude is asked.
LOOK_SHOWN = {
    "what": {"en": "What is this?", "de": "Was ist das?"},
    "see": {"en": "What do you see?", "de": "Was siehst du?"},
    "scan": {"en": "Scan this document.", "de": "Scanne dieses Dokument."},
}
LOOK_PROMPT = {
    "see": {
        "en": "What do you see? (A picture from your own camera in your face: what is in front of you, where "
        "you are looking. If a person is there, it is likely the one talking to you.)",
        "de": "Was siehst du? (Ein Bild von deiner eigenen Kamera in deinem Gesicht: was vor dir ist, "
        "wohin du schaust. Ist eine Person zu sehen, ist es wahrscheinlich die, die mit dir spricht.)",
    },
    "what": {
        "en": "What is this? (A picture from your own camera in your body: I am showing you something.)",
        "de": "Was ist das? (Ein Bild von deiner eigenen Kamera in deinem Körper: Ich zeige dir etwas.)",
    },
    "scan": {
        "en": "Scan this document (a picture from your own camera): write out all its text exactly, keeping "
        "its structure, as markdown. Then a last paragraph that starts with 'Summary:' and sums it up in two "
        "or three sentences.",
        "de": "Scanne dieses Dokument (ein Bild von deiner eigenen Kamera): Schreib den ganzen Text genau "
        "ab, mit seiner Gliederung, als Markdown. Dann ein letzter Absatz, der mit 'Zusammenfassung:' "
        "beginnt und es in zwei oder drei Sätzen zusammenfasst.",
    },
}
LOOK_WAIT = {"en": "Let me see.", "de": "Moment, ich schaue."}
_SUMMARY = re.compile(r"^\W*(summary|zusammenfassung)\W*:\s*", re.IGNORECASE)
CALM_WRITTEN_S = 6.0  # a written answer (workspace): the feeling stays a little longer, then neutral
WAKE_THRESHOLD = 0.7  # 0.5 let a phone call trigger it (0.80 once, 2026-12-01)
WAKE_HITS = 2  # ... in this many 80 ms chunks in a row: a deliberate phrase scores high for longer
WAKE_CHUNK = 1280  # samples: openWakeWord's 80 ms
VERIFY_S = 3.0  # a trained phrase's trigger: Whisper checks this much of the audio before it
STOP_AFTER_S = 1.5  # a Talk tap stops listening only after this long
TYPED = "say:"  # wake_model prefix of a typed phrase (spotted by Whisper)
SPOT_MAX_S = 5.0  # longer utterances are conversation, not a wake phrase: not transcribed
SPOT_MATCH = 0.8  # how alike the heard words and the phrase must be (0..1): "hey robert" 0.84, "hey bob" 0.75
SPOT_MODELS = ("tiny", "base")  # the first installed one spots the phrase (tiny is fastest)
MAX_TYPED = 8
_PHRASE_OK = re.compile(r"^[\w' -]{2,40}$")


def _words(text: str) -> list[tuple[str, str]]:
    """(normalised, original) per word: lower case, punctuation dropped."""
    out = []
    for tok in text.split():
        norm = re.sub(r"[^\w']", "", tok.lower())
        if norm:
            out.append((norm, tok))
    return out


def match_phrase(phrase: str, text: str) -> str | None:
    """None if ``phrase`` is not in ``text``; otherwise what was said after it (may be "").
    Tolerant of small mishearings ("hey robert" for "hey robot") and of one word more or less."""
    want = " ".join(w for w, _ in _words(phrase))
    heard = _words(text)
    n = len(want.split())
    if not want or not heard:
        return None
    best, best_end = 0.0, -1
    for size in {max(1, n - 1), n, n + 1}:
        for i in range(0, max(1, len(heard) - size + 1)):
            window = " ".join(w for w, _ in heard[i : i + size])
            score = SequenceMatcher(None, want, window).ratio()
            if score > best:
                best, best_end = score, min(i + size, len(heard))
    if best < SPOT_MATCH:
        return None
    return " ".join(orig for _, orig in heard[best_end:]).strip(" ,.;:!?-")


class WakeDetector:
    """openWakeWord on 16 kHz frames; ``feed`` returns True when the phrase was heard."""

    def __init__(self, model_dir: Path, model: str) -> None:
        import numpy as np
        from openwakeword.model import Model

        self._np = np
        self.name = model
        # Models trained here (wake_train.py) say which phrase they are for: Whisper checks each trigger.
        self.verify_phrase: str | None = None
        with contextlib.suppress(OSError, ValueError, KeyError):
            meta = json.loads((model_dir / f"{model}.json").read_text())
            if meta.get("verify"):
                self.verify_phrase = str(meta["phrase"])
        self._model = Model(
            wakeword_models=[str(model_dir / f"{model}.onnx")],
            inference_framework="onnx",
            melspec_model_path=str(model_dir / "melspectrogram.onnx"),
            embedding_model_path=str(model_dir / "embedding_model.onnx"),
        )
        self._buf = bytearray()
        self.last_score = 0.0
        self._hits = 0

    def feed(self, pcm: bytes) -> bool:
        self._buf += pcm
        heard = False
        while len(self._buf) >= WAKE_CHUNK * 2:
            chunk = self._np.frombuffer(bytes(self._buf[: WAKE_CHUNK * 2]), dtype=self._np.int16)
            del self._buf[: WAKE_CHUNK * 2]
            scores = self._model.predict(chunk)
            self.last_score = max(scores.values()) if scores else 0.0
            self._hits = self._hits + 1 if self.last_score >= WAKE_THRESHOLD else 0
            heard = heard or self._hits >= WAKE_HITS
        return heard

    def reset(self) -> None:
        self._model.reset()
        self._buf.clear()
        self._hits = 0


class ListenService:
    def __init__(
        self,
        server: DeviceServer,
        stt: WhisperStt,
        settings_path: Path,
        wake_dir: Path,
        say: Callable[..., Awaitable[Any]] | None = None,
        stop_speaking: Callable[[], Awaitable[Any]] | None = None,
    ) -> None:
        self._server = server
        self.stt = stt
        self._settings_path = settings_path
        self._wake_dir = wake_dir
        self.say = say
        # Speak sentences as they come (Claude's answer while it is written; slice B); set by the companion.
        self.say_stream: Callable[[AsyncIterator[str], str], Awaitable[bool]] | None = None
        self.stop_speaking = stop_speaking  # a Talk tap while it speaks stops the speech and listens
        self.reply = "canned"  # what it says to what it heard: off | echo | canned (replies.py) | claude
        self.brain: Any = None  # ClaudeChat (llm/claude.py) for the claude mode; set by the companion
        self.cards: Any = None  # CardShow (cards/show.py): the weather card after a weather answer
        self.archive: Any = None  # Archive (archive.py): Claude's answers kept on the Pi (T4)
        self.express: Callable[[list[Any]], Awaitable[None]] | None = None  # emotion tags (slice C)
        self.calm_later: Callable[[float], None] | None = None  # back to neutral after them
        self.camera: Any = None  # BodyCamera (camera.py): what is this? / scan; set by the companion
        self.head_camera: Any = None  # the head's camera (camera.py, role HEAD): what do you see?
        self.last_lang = "en"  # the language last heard: the panel's camera buttons answer in it
        self._source = "voice"  # where the next question comes from (voice, or typed: listen hear)
        # Words likely now, for Whisper (e.g. "thanks" while a card waits to be closed); set by the companion.
        self.expect: Callable[[], str | None] | None = None
        self.commands: CommandContext | None = None  # voice commands (commands.py); set by the companion
        self.captions: Any = (
            None  # Captions (captions.py): what it heard, under the body; set by the companion
        )
        self.mode = "tap"
        self.follow_up_s = FOLLOW_UP_S  # 0: off
        self.barge_in = True  # talking over it stops it and is heard (slice F; the body cancels its echo)
        self.barge_margin = BARGE_MARGIN_DB
        self.wake_model = "hey_jarvis_v0.1"  # a stand-in until "hey robot" is trained
        self.state = "idle"  # idle | waiting (for the wake phrase or a sentence) | listening | thinking
        self.asking = False  # thinking while Claude answers (not while turning speech into text)
        # What was heard goes to the panel and the body; into the log file only when switched on
        # (a phone call once ended up there, 2026-12-01).
        self.log_text = False
        self.typed: list[str] = []  # phrases typed in the panel, spotted by Whisper
        self.last_wake: str | None = None  # how the wake phrase was last heard (for the panel)
        self.history: deque[dict[str, Any]] = deque(maxlen=20)
        self._recorder: MicRecorder | None = None
        self._loop_task: asyncio.Task[None] | None = None
        self._once_task: asyncio.Task[Any] | None = None
        self._wake: WakeDetector | None = None
        self._stopping: asyncio.Task[None] | None = None
        self._announce_task: asyncio.Task[None] | None = None
        self._once_started = 0.0
        self._ask_task: asyncio.Task[None] | None = None  # listening for a question's answer
        self._train_proc: asyncio.subprocess.Process | None = None
        self._train_phrase: str | None = None
        self.last_error: str | None = None
        self._load()

    # ------------------------------------------------------------------ settings
    def _load(self) -> None:
        with contextlib.suppress(OSError, ValueError, TypeError):
            data = json.loads(self._settings_path.read_text())
            if data.get("mode") in MODES:
                self.mode = data["mode"]
            if isinstance(data.get("wake_model"), str):
                self.wake_model = data["wake_model"]
            self.log_text = data.get("log_text") is True
            if data.get("reply") in REPLY_MODES:
                self.reply = data["reply"]
            if isinstance(data.get("barge_in"), bool):
                self.barge_in = data["barge_in"]
            margin = data.get("barge_margin")
            if isinstance(margin, int) and BARGE_MARGIN_RANGE[0] <= margin <= BARGE_MARGIN_RANGE[1]:
                self.barge_margin = margin
            follow = data.get("follow_up_s")
            if isinstance(follow, (int, float)) and not isinstance(follow, bool):
                lo, hi = FOLLOW_UP_RANGE
                self.follow_up_s = 0.0 if follow <= 0 else min(max(float(follow), lo), hi)
            typed = data.get("typed")
            if isinstance(typed, list):
                self.typed = [p for p in typed if isinstance(p, str) and _PHRASE_OK.match(p)][:MAX_TYPED]

    def _save(self) -> None:
        self._settings_path.parent.mkdir(parents=True, exist_ok=True)
        self._settings_path.write_text(
            json.dumps(
                {
                    "mode": self.mode,
                    "wake_model": self.wake_model,
                    "log_text": self.log_text,
                    "typed": self.typed,
                    "reply": self.reply,
                    "follow_up_s": self.follow_up_s,
                    "barge_in": self.barge_in,
                    "barge_margin": self.barge_margin,
                }
            )
        )

    def set_reply(self, mode: str) -> str:
        if mode not in REPLY_MODES:
            return f"replies must be one of {', '.join(REPLY_MODES)}"
        self.reply = mode
        self._save()
        return {
            "off": "replies off: it only shows what it heard",
            "echo": "replies: it says back what it heard",
            "canned": "replies: fixed answers to everyday phrases, otherwise it says it back",
            "claude": "replies: Claude answers (what it hears is sent to Anthropic)",
        }[mode]

    def set_follow_up(self, seconds: float) -> str:
        """How long it keeps listening after a spoken Claude answer (0: not at all)."""
        lo, hi = FOLLOW_UP_RANGE
        if seconds != 0 and not lo <= seconds <= hi:
            return f"follow-up: off, or {lo:g} to {hi:g} seconds"
        self.follow_up_s = float(seconds)
        self._save()
        if not seconds:
            return "follow-up off: after an answer it waits for the Talk key or the wake phrase again"
        return f"follow-up: after an answer it listens {seconds:g} s more (no wake phrase needed)"

    async def set_barge(self, on: bool | None = None, margin: int | None = None) -> str:
        """Barge-in by voice: on/off, and how far a voice must stand above the robot's own (dB)."""
        lo, hi = BARGE_MARGIN_RANGE
        if margin is not None and not lo <= margin <= hi:
            return f"barge-in margin: {lo} to {hi} dB"
        if on is not None:
            self.barge_in = on
        if margin is not None:
            self.barge_margin = margin
        self._save()
        await self._push_barge()
        if not self.barge_in:
            return "barge-in off: only a tap stops it while it speaks"
        return (
            f"barge-in on: talk over it and it stops and listens (margin {self.barge_margin} dB; "
            "higher: fewer false stops, lower: hears softer voices)"
        )

    async def _push_barge(self) -> None:
        hub = self._server.audio
        if hub is None:
            return
        hub.on_barge = self.on_barge
        with contextlib.suppress(Exception):
            await hub.set_barge_mode(self.barge_in, self.barge_margin)

    def on_barge(self) -> None:
        """The body heard someone talk over the robot (slice F): stop the speech and listen, the
        first words included (the body sent them right after its report)."""
        if not self.barge_in or self._server.body.privacy:
            return
        hub = self._server.audio
        since = hub.barge_at if hub is not None else None
        if self._once_task is not None and not self._once_task.done():
            if hub is None or not hub.playing:
                return  # already listening
            self._once_task.cancel()
        self._once_started = time.monotonic()
        self._once_task = asyncio.get_running_loop().create_task(self._interrupt_and_listen(since))

    def set_log_text(self, on: bool) -> str:
        self.log_text = on
        self._save()
        return "what is heard now also goes into the log" if on else "what is heard stays out of the log"

    # ------------------------------------------------------------------ status
    def trained_phrases(self) -> list[str]:
        """The installed wake-phrase models (state/wake/<name>.onnx), e.g. hey_jarvis_v0.1."""
        shared = {"melspectrogram", "embedding_model", "silero_vad"}
        with contextlib.suppress(OSError):
            return sorted(
                p.stem
                for p in self._wake_dir.glob("*.onnx")
                if p.stem not in shared and p.stat().st_size > 10000
            )
        return []

    def wake_phrases(self) -> list[str]:
        """Every wake phrase to choose from: the trained models, then the typed phrases."""
        return self.trained_phrases() + [TYPED + p for p in self.typed]

    @staticmethod
    def phrase_name(model: str) -> str:
        if model.startswith(TYPED):
            return model[len(TYPED) :]
        return re.sub(r"_v[\d.]+$", "", model).replace("_", " ")  # hey_jarvis_v0.1, hey_robot_v1

    @property
    def typed_phrase(self) -> str | None:
        """The phrase Whisper listens for, when a typed phrase is the wake phrase."""
        return self.wake_model[len(TYPED) :] if self.wake_model.startswith(TYPED) else None

    def spot_model(self) -> str | None:
        return next((m for m in SPOT_MODELS if self.stt.installed(m)), None)

    async def set_phrase(self, model: str) -> str:
        """Switch the wake phrase: an installed model (by its file name or its words), or any phrase
        typed in (Whisper spots it; it is added to the list)."""
        model = " ".join(model.split())
        if model.startswith(TYPED):
            model = model[len(TYPED) :].strip()
        names = {m: m for m in self.trained_phrases()} | {
            self.phrase_name(m): m for m in self.trained_phrases()
        }
        chosen = names.get(model) or names.get(model.replace("_", " "))
        detector: WakeDetector | None = None
        if chosen is None:
            phrase = model.lower()
            if not _PHRASE_OK.match(phrase) or not 1 <= len(phrase.split()) <= 5:
                return "a wake phrase is 1 to 5 words (letters, spaces, ' and -), at most 40 characters"
            if self.spot_model() is None:
                return "a typed phrase needs a speech model (tools/get_stt_models.sh tiny)"
            if phrase not in self.typed:
                self.typed = ([*self.typed, phrase])[-MAX_TYPED:]
            chosen = TYPED + phrase
        else:
            try:
                detector = WakeDetector(self._wake_dir, chosen)
            except Exception as exc:
                return f"the wake phrase can't run: {exc}"
        self.wake_model, self._wake = chosen, detector
        self._save()
        if self.mode == "wake":  # listen for the new one from now on
            await self._stop_loop()
            self.start()
        log.info("wake phrase: %s", self.phrase_name(chosen))
        how = " (typed: spotted by Whisper)" if detector is None else ""
        return f'wake phrase: "{self.phrase_name(chosen)}"{how}'

    # ------------------------------------------------------------------ training (stage 2)
    @property
    def _train_dir(self) -> Path:
        return self._wake_dir.parent / "wake_train"

    def training(self) -> dict[str, Any] | None:
        """The running training's progress, else the last one's (for the panel)."""
        from companion.audio.wake_train import slug

        files = []
        if self._train_phrase:
            files.append(self._train_dir / slug(self._train_phrase) / "progress.json")
        with contextlib.suppress(OSError):
            files += sorted(
                self._train_dir.glob("*/progress.json"), key=lambda p: p.stat().st_mtime, reverse=True
            )
        for f in files:
            with contextlib.suppress(OSError, ValueError):
                data = json.loads(f.read_text())
                data["running"] = self._train_proc is not None and self._train_proc.returncode is None
                return data
        return None

    async def train(self, phrase: str) -> str:
        """Train a wake-phrase model for a phrase in the background (companion.audio.wake_train); when it
        is done and the phrase is the typed wake phrase in use, the model takes over."""
        phrase = " ".join(phrase.lower().split())
        if phrase.startswith(TYPED):
            phrase = phrase[len(TYPED) :].strip()
        if not _PHRASE_OK.match(phrase) or not 1 <= len(phrase.split()) <= 5:
            return "a wake phrase is 1 to 5 words (letters, spaces, ' and -), at most 40 characters"
        if self._train_proc is not None and self._train_proc.returncode is None:
            return f'already training "{self._train_phrase}" (listen train stop)'
        if importlib.util.find_spec("torch") is None:
            return "training needs PyTorch on the Pi: tools/get_wake_train.sh"
        from companion.audio.wake_train import slug

        log_file = self._train_dir / slug(phrase) / "train.log"
        log_file.parent.mkdir(parents=True, exist_ok=True)
        with log_file.open("ab") as out:
            self._train_proc = await asyncio.create_subprocess_exec(
                sys.executable,
                "-m",
                "companion.audio.wake_train",
                phrase,
                "--state",
                str(self._wake_dir.parent),
                stdout=out,
                stderr=asyncio.subprocess.STDOUT,
            )
        self._train_phrase = phrase
        asyncio.get_running_loop().create_task(self._after_training(self._train_proc, phrase))
        log.info('training a wake-phrase model for "%s"', phrase)
        return f'training "{phrase}" in the background (an hour or more; progress on the panel)'

    async def stop_training(self) -> str:
        proc = self._train_proc
        if proc is None or proc.returncode is not None:
            return "no training is running"
        proc.terminate()
        await proc.wait()
        return f'training "{self._train_phrase}" stopped (started again, it continues where it was)'

    async def _after_training(self, proc: asyncio.subprocess.Process, phrase: str) -> None:
        code = await proc.wait()
        if code != 0:
            log.warning('training "%s" ended with code %s (see state/wake_train/)', phrase, code)
            return
        from companion.audio.wake_train import slug

        model = f"{slug(phrase)}_v1"
        log.info('wake-phrase model for "%s" trained: %s', phrase, model)
        if self.wake_model == TYPED + phrase:  # the trained model takes over from the Whisper spotting
            await self.set_phrase(model)

    def status(self) -> dict[str, Any]:
        """JSON-ready, for the control panel."""
        top = self._server.state.last_state.get("top_touch")
        return {
            "wake_phrases": [
                {"id": m, "name": self.phrase_name(m), "typed": m.startswith(TYPED)}
                for m in self.wake_phrases()
            ],
            "wake_typed": self.typed_phrase is not None,
            "last_wake": self.last_wake,
            "training": self.training(),
            "top_touch": top if isinstance(top, int) and self._server.connected else None,
            "mode": self.mode,
            "reply": self.reply,
            "follow_up_s": self.follow_up_s,
            "barge_in": self.barge_in,
            "barge_margin": self.barge_margin,
            "state": self.state,
            "asking": self.asking,
            "model": self.stt.describe(),
            "wake_phrase": self.phrase_name(self.wake_model),
            "wake_model": self.wake_model,
            "privacy": self._server.body.privacy,
            "error": self.last_error,
            "log_text": self.log_text,
            "history": list(self.history)[-8:],
        }

    def describe(self) -> str:
        s = self.status()
        phrase = s["wake_phrase"]
        lines = [f'listening: mode {s["mode"]} ({s["state"]}), model {s["model"]}, wake phrase "{phrase}"']
        if s["privacy"]:
            lines.append("privacy is ON: the body sends no sound")
        lines += [f"  {h['when']} {h['language']}: {h['text']}" for h in s["history"][-3:]]
        return "\n".join(lines)

    # ------------------------------------------------------------------ control
    def start(self) -> None:
        """Run the mode's loop (wake, always); called once the companion runs, and after changes."""
        if self._announce_task is None or self._announce_task.done():
            self._announce_task = asyncio.get_running_loop().create_task(self._announce())
        if self._loop_task is None or self._loop_task.done():
            self._loop_task = asyncio.get_running_loop().create_task(self._run_mode())
        hub = self._server.audio
        if hub is not None and hub.on_barge is None:  # once: the body learns the setting at connect
            hub.on_barge = self.on_barge
            hub.barge_mode = (self.barge_in, self.barge_margin)

    async def set_mode(self, mode: str) -> str:
        if mode not in MODES:
            return f"mode must be one of {', '.join(MODES)}"
        if mode == "wake" and self.typed_phrase is not None:
            if self.spot_model() is None:
                return "a typed phrase needs a speech model (tools/get_stt_models.sh tiny)"
        elif mode == "wake":
            try:
                self._wake = WakeDetector(self._wake_dir, self.wake_model)
            except Exception as exc:
                return f"the wake phrase can't run: {exc} (pip install openwakeword; models in state/wake)"
        self.mode = mode
        self._save()
        await self._stop_loop()
        self.start()
        log.info("listening mode: %s", mode)
        return f"listening mode: {mode}" + (
            f' (say "{self.status()["wake_phrase"]}")' if mode == "wake" else ""
        )

    def on_button(self, key: str, action: str, source: Role = Role.BODY) -> None:
        """The Talk key: hear one sentence now. On the body a second click while listening stops it;
        a tap on the head only starts (user, 2026-12-01: touching it again is too easy)."""
        if key != "talk" or action != "click":
            return
        if self._server.body.privacy:  # no "Listening..." card either: nothing is heard
            log.info("talk (%s) ignored: privacy is on", source.value)
            return
        hub = self._server.audio
        if hub is not None and hub.playing and self.stop_speaking is not None:
            # It is speaking: a tap stops it and listens (barge-in), from the head or the body.
            if self._once_task is None or self._once_task.done():
                self._once_started = time.monotonic()
                self._once_task = asyncio.get_running_loop().create_task(self._interrupt_and_listen())
            return
        if self._once_task is not None and not self._once_task.done():
            if source is Role.HEAD:
                return
            # A second tap stops it, but not a double tap or a bouncy sensor (the head's top sent
            # two clicks 0.24 s apart, 2026-12-01): only after it has listened for a moment.
            if time.monotonic() - self._once_started >= STOP_AFTER_S:
                self._once_task.cancel()
            return
        self._once_started = time.monotonic()
        self._once_task = asyncio.get_running_loop().create_task(self.listen_once())

    def on_privacy(self, on: bool) -> None:
        loop = asyncio.get_running_loop()
        if on:
            if self._once_task is not None and not self._once_task.done():
                self._once_task.cancel()
            self._stopping = loop.create_task(self._stop_loop())
            self.state = "idle"
        else:
            self.start()

    async def _interrupt_and_listen(self, since: float | None = None) -> Transcript | None:
        log.info("%s while speaking: speech stopped, listening", "voice" if since else "talk")
        if self.stop_speaking is not None:
            with contextlib.suppress(Exception):
                await self.stop_speaking()
        return await self.listen_once(since=since)

    async def listen_once(self, wait_s: float = 8.0, since: float | None = None) -> Transcript | None:
        """One sentence, now (the Talk key, the console, the panel). The mode's loop pauses meanwhile."""
        paused = self._loop_task is not None and not self._loop_task.done()
        await self._stop_loop()
        try:
            t = await self._hear(wait_s, show_listening=True, since=since)
            if await self._respond(t):
                await self._follow_up()
            return t
        except NotConnectedError as exc:
            self.last_error = str(exc)
            return None
        finally:
            if paused:
                self.start()

    # ------------------------------------------------------------------ the work
    def _hub(self) -> AudioHub:
        hub = self._server.audio
        if hub is None or not hub.connected:
            raise NotConnectedError("the body's audio link is not connected")
        if self._recorder is None or self._recorder._hub is not hub:
            self._recorder = MicRecorder(hub)
        return hub

    async def _quiet(self, hub: AudioHub) -> None:
        """Until the robot has finished speaking (it would hear itself), then the room's echo."""
        while hub.playing:  # noqa: ASYNC110 - the hub's flag, set by its own task
            await asyncio.sleep(0.05)
        await asyncio.sleep(0.3)

    async def _hear(
        self, wait_s: float, show_listening: bool, since: float | None = None
    ) -> Transcript | None:
        hub = self._hub()
        assert self._recorder is not None
        await self._quiet(hub)
        self.state = "listening"
        if show_listening:
            await self._card("Listening...", "Say it now.", ttl_s=int(wait_s) + 15)
        try:
            ep = await self._recorder.utterance(wait_s, since=since)
        finally:
            self.state = "idle"
        if not ep.started:
            if show_listening:
                await self._clear_card()
            return None
        self.state = "thinking"
        try:
            hint = self.expect() if self.expect is not None else None
            t = await asyncio.to_thread(self.stt.transcribe, ep.audio, None, None, hint)
        except SttUnavailable as exc:
            self.last_error = str(exc)
            log.warning("listen: %s", exc)
            return None
        finally:
            self.state = "idle"
        self.last_error = None
        if self.log_text:
            log.info("heard: %s", t.describe())
        else:
            log.info(
                "heard: %d words (%s, %.1f s of speech, %.2f s to text with %s)",
                len(t.text.split()),
                t.language,
                t.audio_s,
                t.detect_s + t.transcribe_s,
                t.model,
            )
        if not t.text:
            await self._clear_card()
            return t
        if self.captions is not None:
            with contextlib.suppress(Exception):
                await self.captions.you(t.text)
        self.history.append(
            {
                "when": time.strftime("%H:%M:%S"),
                "text": t.text,
                "language": t.language,
                "speech_s": round(t.audio_s, 1),
                "stt_s": round(t.detect_s + t.transcribe_s, 1),
                "model": t.model,
            }
        )
        await self._card("I heard", t.text, ttl_s=10)
        return t

    async def _run_mode(self) -> None:
        """The wake and always modes: listen until stopped (privacy, a mode change, a Talk click)."""
        while self.mode in ("wake", "always"):
            if self._server.body.privacy:
                self.state = "idle"
                return  # on_privacy restarts it
            try:
                if self.mode == "always":
                    self.state = "waiting"
                    await self._respond(await self._hear(wait_s=60.0, show_listening=False))
                elif self.typed_phrase is not None:
                    rest, lang = await self._spot_typed(self.typed_phrase)
                    if len(rest.split()) >= 2:  # "hey robot, what time is it": the sentence came along
                        if await self._heard_text(rest, lang):
                            await self._follow_up()
                    else:
                        await self._answer_and_hear()
                else:
                    await self._wait_for_wake()
                    await self._answer_and_hear()
            except NotConnectedError:
                self.state = "idle"
                await asyncio.sleep(3)
            except asyncio.CancelledError:
                self.state = "idle"
                raise
            except Exception:
                log.exception("listening loop")
                await asyncio.sleep(3)

    async def _answer_and_hear(self) -> None:
        if self.say:
            with contextlib.suppress(Exception):
                await self.say("Yes?")
        if await self._respond(await self._hear(wait_s=6.0, show_listening=True)):
            await self._follow_up()

    async def _follow_up(self) -> None:
        """Slice D: after Claude has answered aloud, listen a few seconds more without the wake phrase
        or a tap (green LEDs, the curious face, from listen_state). Silence ends it; a voice command is
        done and ends it too ("stop", "louder"); another question is answered and the window opens
        again. Not in the always mode (it listens anyway) or with privacy on."""
        while self.follow_up_s > 0 and self.mode != "always" and not self._server.body.privacy:
            log.info("follow-up: %g s of listening once it has spoken", self.follow_up_s)
            t = await self._hear(self.follow_up_s, show_listening=False)
            if t is None or not t.text:
                log.info("follow-up: nothing more, back to waiting")
                return
            if not await self._respond(t):
                return

    def _follow_up_later(self) -> None:
        """The follow-up after an answer to typed text (`listen hear`): in the background, like a Talk
        tap (the mode's loop pauses meanwhile; a tap or privacy ends it)."""
        if self.follow_up_s <= 0 or self.mode == "always":
            return
        if self._once_task is not None and not self._once_task.done():
            return

        async def run() -> None:
            paused = self._loop_task is not None and not self._loop_task.done()
            await self._stop_loop()
            try:
                await self._follow_up()
            except NotConnectedError as exc:
                self.last_error = str(exc)
            finally:
                if paused:
                    self.start()

        self._once_started = time.monotonic()
        self._once_task = asyncio.get_running_loop().create_task(run())

    async def _command(self, text: str, lang: str) -> bool:
        """A voice command: done (and its answer spoken). False if the text is no command now."""
        m = match_command(text) if self.commands is not None else None
        if m is None or self.commands is None:
            return False
        said = await run_command(m, lang, self.commands)
        if said is None:
            return False
        if self.history and self.history[-1]["text"] == text:
            self.history[-1]["reply"] = f"[{m.intent}] {said}".strip()
        if said and self.say is not None:
            with contextlib.suppress(Exception):
                await self.say(said, lang)
        return True

    async def listen_for_commands(self, still_wanted: Callable[[], bool], timeout_s: float = 120.0) -> None:
        """Listen for commands only while ``still_wanted()`` (a question of the radar calibration):
        nothing else is answered, and the mode's loop pauses meanwhile."""
        paused = self._loop_task is not None and not self._loop_task.done()
        await self._stop_loop()
        deadline = time.monotonic() + timeout_s
        try:
            while still_wanted() and not self._server.body.privacy:
                left = deadline - time.monotonic()
                if left <= 0:
                    break
                hearing = asyncio.ensure_future(self._hear(wait_s=min(left, 30.0), show_listening=False))
                while not hearing.done():  # the question may be answered on the screen meanwhile
                    await asyncio.wait({hearing}, timeout=0.5)
                    if not still_wanted() and not hearing.done():
                        hearing.cancel()
                        with contextlib.suppress(asyncio.CancelledError):
                            await hearing
                        return
                t = hearing.result()
                if t is not None and t.text and still_wanted():
                    await self._command(t.text, "de" if t.language == "de" else "en")
        except NotConnectedError as exc:
            self.last_error = str(exc)
        finally:
            if paused:
                self.start()

    def ask_for_commands(self, still_wanted: Callable[[], bool]) -> None:
        """Start listen_for_commands in the background (the previous question's listening ends)."""
        loop = asyncio.get_running_loop()
        old = self._ask_task

        async def run() -> None:
            if old is not None and not old.done():
                old.cancel()
                with contextlib.suppress(asyncio.CancelledError):
                    await old
            if self._once_task is not None and not self._once_task.done():
                with contextlib.suppress(Exception):
                    await self._once_task  # a Talk tap is listening: let it finish first
            await self.listen_for_commands(still_wanted)

        self._ask_task = loop.create_task(run())

    async def _respond(self, t: Transcript | None, lang: str | None = None) -> bool:
        """Say something to what was heard (a voice command, else the reply mode); note it in the history.
        True if Claude answered aloud: then the follow-up window opens (slice D)."""
        if t is None or not t.text:
            return False
        lang = "de" if (lang or t.language) == "de" else "en"
        self.last_lang = lang
        source, self._source = self._source, "voice"  # typed (listen hear) once, then voice again
        if await self._command(t.text, lang):
            return False
        if self.reply == "claude" and self.brain is not None and self.say_stream is not None:
            # Slice B: each sentence is spoken as soon as Claude has written it.
            if await self.say_stream(self._claude_sentences(t.text, lang, source), lang):
                return True
            reply = await self._ask_claude(t.text, lang)
        elif self.reply == "claude":
            reply = await self._ask_claude(t.text, lang)
        else:
            reply = reply_for(t.text, lang, self.reply)
        if not reply or self.say is None:
            return False
        if self.history and self.history[-1]["text"] == t.text:
            self.history[-1]["reply"] = reply
        try:
            await self.say(reply, lang)
        except Exception:
            return False
        return self.reply == "claude"

    async def ask_typed(
        self,
        text: str,
        lang: str,
        attachments: list[Any] | None = None,
        speak: bool = True,
        prompt: str | None = None,
    ) -> None:
        """A message from the workspace page (T5): into the same conversation; the answer is spoken
        (and shown), or only written on the page (then it may be long)."""
        if self.brain is None:
            raise ClaudeError("other", "Claude is not set up")
        if self.brain.busy or self.asking:
            raise ClaudeError("busy", "still answering the last question")
        extra = {"attachments": attachments, "typed": "spoken" if speak else "screen", "source": "workspace"}
        question = f"{text} {describe(attachments or [])}".strip()
        gen = self._claude_sentences(question, lang, "workspace", extra, prompt=prompt or text)
        if speak and self.say_stream is not None and await self.say_stream(gen, lang):
            return  # it speaks (the rest runs on; a Talk tap or Stop ends it)
        first = True
        async for sentence in gen:  # written on the page only (or no voice to speak with)
            clean, tags = split_tags(sentence)
            if first and getattr(self.brain, "emotions", False) and (nod := implied_gesture(clean, tags)):
                tags.append(nod)
            first = False
            if tags and self.express is not None:
                await self.express(tags)
        if self.calm_later is not None:
            self.calm_later(CALM_WRITTEN_S)

    async def look(self, kind: str, lang: str | None = None) -> str:
        """The body camera: "what" (Claude says what it sees) or "scan" (the full text on the Workspace
        page, a short summary spoken); the head camera: "see" (what the robot sees where it looks; the
        body's if the head has none or is away). Returns a line for the console or the panel."""
        from companion.camera import SPOKEN as CAMERA_SPOKEN
        from companion.camera import CameraError

        lang = "de" if (lang or self.last_lang) == "de" else "en"
        camera = self.camera
        if kind == "see" and self.head_camera is not None and self.head_camera.available:
            camera = self.head_camera
        if camera is None or self.brain is None:
            return "the camera or Claude is not set up"
        if self.brain.busy or self.asking:
            return "still answering the last question"
        try:
            # The body's viewfinder first (3, 2, 1); the head has none.
            pic = await camera.snapshot(aim_s=0 if camera is self.head_camera else camera.countdown)
        except CameraError as exc:
            if self.say is not None:
                with contextlib.suppress(Exception):
                    await self.say(CAMERA_SPOKEN[exc.kind][lang], lang)
            return f"no picture: {exc}"
        shown, prompt = LOOK_SHOWN[kind][lang], LOOK_PROMPT[kind][lang]
        if kind in ("what", "see"):
            await self.ask_typed(shown, lang, [pic], speak=True, prompt=prompt)
            return "a picture went to Claude; the answer is spoken"
        if self.say is not None:
            with contextlib.suppress(Exception):
                await self.say(LOOK_WAIT[lang], lang)
        extra = {"attachments": [pic], "typed": "screen", "source": "workspace"}
        summary: list[str] = []
        first: list[str] = []
        in_summary = False
        async for sentence in self._claude_sentences(
            f"{shown} {describe([pic])}", lang, "workspace", extra, prompt
        ):
            clean = strip_tags(sentence).strip()
            if len(first) < 3:
                first.append(clean)
            if m := _SUMMARY.match(clean):
                in_summary = True
                clean = clean[m.end() :]
            if in_summary and clean:
                summary.append(clean)
        spoken = " ".join(summary or first)
        if spoken and self.say is not None:
            with contextlib.suppress(Exception):
                await self.say(spoken, lang)
        return "scanned: the text is on the Workspace page; the summary is spoken"

    async def _claude_sentences(
        self,
        text: str,
        lang: str,
        source: str = "voice",
        extra: dict[str, Any] | None = None,
        prompt: str | None = None,
    ) -> AsyncIterator[str]:
        """Claude's answer, sentence by sentence as it is written (the face thinks until the first);
        if it cannot answer, why. The history gets the answer when it ends (or what was said, if
        a tap stopped it)."""
        said: list[str] = []
        answer: list[str] = []  # what Claude wrote (for the archive: no error texts, no cost notice)
        finished = False
        asked = time.monotonic()
        self.state, self.asking = "thinking", True
        try:
            try:
                async for sentence in sentences(self.brain.stream(prompt or text, lang, **(extra or {}))):
                    if not said:
                        self.state, self.asking = "idle", False
                        log.info("claude: first sentence written after %.1f s", time.monotonic() - asked)
                    said.append(strip_tags(sentence))
                    answer.append(said[-1])
                    yield sentence  # with its tags: they are shown when it is spoken
            except ClaudeError as exc:
                self.last_error = f"Claude: {exc}"
                said.append(SPOKEN_ERRORS.get(exc.kind, SPOKEN_ERRORS["other"])[lang])
                yield said[-1]
                return
            if not said:
                said.append(
                    "Darauf möchte ich lieber nicht antworten."
                    if lang == "de"
                    else "I'd rather not answer that."
                )
                yield said[-1]
            finished = True
            notice = self.brain.take_notice()
            if notice:
                said.append(notice)
                yield notice
        finally:
            self.state, self.asking = "idle", False
            if self.history and self.history[-1]["text"] == text:
                self.history[-1]["reply"] = " ".join(said)
                if self.brain.last:
                    self.history[-1]["claude_s"] = self.brain.last["first_s"]
                    self.history[-1]["cost"] = self.brain.last.get("cost_usd")
            if self.archive is not None and answer:
                with contextlib.suppress(Exception):
                    self.archive.add(
                        text, " ".join(answer), lang, source, self.brain.last if finished else None,
                        interrupted=not finished, attachments=(extra or {}).get("attachments"),
                    )  # fmt: skip

    async def _ask_claude(self, text: str, lang: str) -> str | None:
        """Claude's answer (the face thinks meanwhile); if it cannot answer, why, to be spoken."""
        if self.brain is None:
            return None
        self.state, self.asking = "thinking", True
        try:
            reply = await self.brain.reply(text, lang)
        except ClaudeError as exc:
            self.last_error = f"Claude: {exc}"
            return SPOKEN_ERRORS.get(exc.kind, SPOKEN_ERRORS["other"])[lang]
        finally:
            self.state, self.asking = "idle", False
        if self.history and self.history[-1]["text"] == text and self.brain.last:
            self.history[-1]["claude_s"] = self.brain.last["first_s"]
            self.history[-1]["cost"] = self.brain.last.get("cost_usd")
        return reply or (
            "Darauf möchte ich lieber nicht antworten." if lang == "de" else "I'd rather not answer that."
        )

    async def _spot_typed(self, phrase: str) -> tuple[str, str]:
        """Wait for a typed wake phrase: Whisper on each short utterance. Returns what followed it."""
        hub = self._hub()
        assert self._recorder is not None
        size = self.spot_model()
        if size is None:
            raise SttUnavailable("no speech model to spot the phrase (tools/get_stt_models.sh tiny)")
        while True:
            await self._quiet(hub)
            self.state = "waiting"
            ep = await self._recorder.utterance(wait_s=60.0)
            if not ep.started or ep.seconds > SPOT_MAX_S or hub.playing:
                continue
            t = await asyncio.to_thread(self.stt.transcribe, ep.audio, size)
            rest = match_phrase(phrase, t.text)
            if rest is None:
                if self.log_text:
                    log.info(
                        "not the wake phrase: %r (%.2f s, %s)", t.text, t.detect_s + t.transcribe_s, size
                    )
                continue
            self.last_wake = f'{time.strftime("%H:%M:%S")}: heard as "{t.text[:60]}"'
            log.info(
                'wake phrase "%s" heard (%.1f s of speech, %.2f s with %s)',
                phrase,
                ep.seconds,
                t.detect_s + t.transcribe_s,
                size,
            )
            return rest, t.language

    async def hear_text(self, text: str, lang: str = "en") -> None:
        """Typed text answered as if it had been heard (`listen hear`): a command, else the reply mode."""
        self._source = "typed"
        if await self._heard_text(text, "de" if lang == "de" else "en"):
            self._follow_up_later()

    async def _heard_text(self, text: str, lang: str = "en") -> bool:
        """A sentence that came with the wake phrase: shown like any other. True if Claude answered aloud."""
        if self.log_text:
            log.info("heard (with the wake phrase): %s", text)
        self.history.append(
            {
                "when": time.strftime("%H:%M:%S"),
                "text": text,
                "language": lang,
                "speech_s": 0,
                "stt_s": 0,
                "model": "",
            }
        )
        await self._card("I heard", text, ttl_s=10)
        return await self._respond(Transcript(text, lang, 1.0, 0.0, 0.0, 0.0, ""), lang)

    async def _wait_for_wake(self) -> None:
        hub = self._hub()
        assert self._recorder is not None
        if self._wake is None:
            self._wake = WakeDetector(self._wake_dir, self.wake_model)
        heard = asyncio.Event()
        wake = self._wake
        wake.reset()
        recent: deque[bytes] = deque(maxlen=int(VERIFY_S / 0.02))  # 20 ms frames
        verify_with = self.spot_model() if wake.verify_phrase else None
        snapshot: list[bytes] = []

        def on_frame(pcm: bytes) -> None:
            recent.append(pcm)
            if not heard.is_set() and not hub.playing and wake.feed(pcm):
                snapshot[:] = list(recent)
                heard.set()

        await self._quiet(hub)
        self.state = "waiting"
        self._recorder.on_frame = on_frame
        await hub.capture(True)
        try:
            while True:
                await heard.wait()
                if wake.verify_phrase is None or verify_with is None:
                    break
                t = await asyncio.to_thread(self.stt.transcribe, b"".join(snapshot), verify_with)
                if match_phrase(wake.verify_phrase, t.text) is not None:
                    self.last_wake = f'{time.strftime("%H:%M:%S")}: heard as "{t.text[:60]}" (checked)'
                    break
                log.info("wake trigger (%.2f) not confirmed by Whisper", wake.last_score)
                if self.log_text:
                    log.info("  it was: %r", t.text)
                wake.reset()
                heard.clear()
            log.info("wake phrase heard (%.2f)", wake.last_score)
        finally:
            self._recorder.on_frame = None
            with contextlib.suppress(Exception):
                await hub.capture(False)

    async def _stop_loop(self) -> None:
        task, self._loop_task = self._loop_task, None
        if task is not None and not task.done():
            task.cancel()
            with contextlib.suppress(asyncio.CancelledError):
                await task

    # ------------------------------------------------------------------ the body's status bar
    async def _announce(self, poll_s: float = 0.25, every_s: float = 5.0) -> None:
        """listen_state to the body and the head: on every change, and every few seconds (a device
        that just connected catches up)."""
        last: tuple[str, str, bool, bool, bool, bool | None, bool | None] | None = None
        sent_at = 0.0
        while True:
            await asyncio.sleep(poll_s)
            privacy = bool(self._server.body.privacy)
            muted = self._server.body.last_body_state.get("muted") is True
            follow, still = self._follow(), self._still()
            small_talk = bool(getattr(self.brain, "small_talk", False))
            now = (self.state, self.mode, privacy, small_talk, muted, follow, still)
            if now == last and time.monotonic() - sent_at < every_s:
                continue
            roles = [r for r in (Role.BODY, Role.HEAD) if self._server.session(r) is not None]
            if not roles:
                last = None
                continue
            fields: dict[str, Any] = {"state": "idle" if privacy else self.state, "mode": self.mode}
            if self.brain is not None:
                fields["small_talk"] = bool(getattr(self.brain, "small_talk", False))  # the body's menu
            if self.mode == "wake":
                fields["phrase"] = self.status()["wake_phrase"][:24]
            fields["muted"] = muted  # the head shows a crossed-out speaker
            if follow is not None:
                fields["follow"] = follow  # the body's menu switch (2026-12-07)
            if still is not None:
                fields["still"] = still  # the body's menu: hold the head still (2026-12-07)
            # The body's status bar, and the head's LEDs (green while it listens).
            for role in roles:
                with contextlib.suppress(NotConnectedError, TimeoutError, ValueError):
                    await self._server.send(MsgType.LISTEN_STATE, to=role, **fields)
            last, sent_at = now, time.monotonic()

    def _follow(self) -> bool | None:
        """Whether the head follows people (its `track` setting), None while no head reports it."""
        if self._server.session(Role.HEAD) is None:
            return None
        attention = (getattr(self._server.state, "last_state", None) or {}).get("attention")
        return bool(attention.get("enabled")) if isinstance(attention, dict) else None

    def _still(self) -> bool | None:
        """Whether the head holds still (`still`), None while no head reports it."""
        if self._server.session(Role.HEAD) is None:
            return None
        still = (getattr(self._server.state, "last_state", None) or {}).get("still")
        return still if isinstance(still, bool) else None

    # ------------------------------------------------------------------ the body's card
    def _card_free(self) -> bool:
        """Not over another card (the radar calibration's, an information card)."""
        shown = self._server.body.last_body_state.get("card_id")
        return not shown or shown == CARD_ID

    async def _card(self, title: str, text: str, ttl_s: int) -> None:
        if self._server.session(Role.BODY) is None or not self._card_free():
            return
        with contextlib.suppress(NotConnectedError, TimeoutError, ValueError):
            await self._server.send(
                MsgType.DISPLAY_SHOW, to=Role.BODY, **display_text_fields(text[:480], title, ttl_s, CARD_ID)
            )

    async def _clear_card(self) -> None:
        if self._server.session(Role.BODY) is None:
            return
        with contextlib.suppress(NotConnectedError, TimeoutError):
            await self._server.send(MsgType.DISPLAY_CLEAR, to=Role.BODY, id=CARD_ID)
