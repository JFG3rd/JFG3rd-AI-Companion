"""The listening service (Milestone 4 slice B, stage 3): when the robot listens, and what it heard.

Three modes, saved in state/listen.json and switched in the panel or the console:

* ``tap`` (default): a click on the body's Talk key (or ``listen``) hears one sentence;
* ``wake``: the microphone stays on and a wake phrase (openWakeWord, on the Pi's CPU)
  starts one sentence; the robot answers "Yes?" first;
* ``always``: every sentence it hears is taken as meant for it.

The Talk key works in every mode. Privacy (the body's red key) stops everything:
the body sends no sound then, whatever the Pi asks. While the robot speaks it does
not listen (it would hear itself). What it heard goes to the log, the panel and,
as a short card, the body; replies come with slice C (echo) and M6 (Claude).
"""

from __future__ import annotations

import asyncio
import contextlib
import json
import logging
import time
from collections import deque
from collections.abc import Awaitable, Callable
from pathlib import Path
from typing import Any

from companion.audio.hub import AudioHub
from companion.audio.listen import MicRecorder
from companion.audio.stt import SttUnavailable, Transcript, WhisperStt
from companion.stackchan.protocol import MsgType, Role, display_text_fields
from companion.stackchan.websocket import DeviceServer, NotConnectedError

log = logging.getLogger(__name__)

MODES = ("tap", "wake", "always")
CARD_ID = "listen"
WAKE_THRESHOLD = 0.7  # 0.5 let a phone call trigger it (0.80 once, 2026-12-01)
WAKE_HITS = 2  # ... in this many 80 ms chunks in a row: a deliberate phrase scores high for longer
WAKE_CHUNK = 1280  # samples: openWakeWord's 80 ms
STOP_AFTER_S = 1.5  # a Talk tap stops listening only after this long


class WakeDetector:
    """openWakeWord on 16 kHz frames; ``feed`` returns True when the phrase was heard."""

    def __init__(self, model_dir: Path, model: str) -> None:
        import numpy as np
        from openwakeword.model import Model

        self._np = np
        self.name = model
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
        say: Callable[[str], Awaitable[Any]] | None = None,
    ) -> None:
        self._server = server
        self.stt = stt
        self._settings_path = settings_path
        self._wake_dir = wake_dir
        self.say = say
        self.mode = "tap"
        self.wake_model = "hey_jarvis_v0.1"  # a stand-in until "hey robot" is trained
        self.state = "idle"  # idle | waiting (for the wake phrase or a sentence) | listening | thinking
        # What was heard goes to the panel and the body; into the log file only when switched on
        # (a phone call once ended up there, 2026-12-01).
        self.log_text = False
        self.history: deque[dict[str, Any]] = deque(maxlen=20)
        self._recorder: MicRecorder | None = None
        self._loop_task: asyncio.Task[None] | None = None
        self._once_task: asyncio.Task[Transcript | None] | None = None
        self._wake: WakeDetector | None = None
        self._stopping: asyncio.Task[None] | None = None
        self._announce_task: asyncio.Task[None] | None = None
        self._once_started = 0.0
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

    def _save(self) -> None:
        self._settings_path.parent.mkdir(parents=True, exist_ok=True)
        self._settings_path.write_text(
            json.dumps({"mode": self.mode, "wake_model": self.wake_model, "log_text": self.log_text})
        )

    def set_log_text(self, on: bool) -> str:
        self.log_text = on
        self._save()
        return "what is heard now also goes into the log" if on else "what is heard stays out of the log"

    # ------------------------------------------------------------------ status
    def wake_phrases(self) -> list[str]:
        """The installed wake-phrase models (state/wake/<name>.onnx), e.g. hey_jarvis_v0.1."""
        shared = {"melspectrogram", "embedding_model", "silero_vad"}
        with contextlib.suppress(OSError):
            return sorted(
                p.stem
                for p in self._wake_dir.glob("*.onnx")
                if p.stem not in shared and p.stat().st_size > 10000
            )
        return []

    @staticmethod
    def phrase_name(model: str) -> str:
        return model.split("_v")[0].replace("_", " ")

    async def set_phrase(self, model: str) -> str:
        """Switch the wake phrase (an installed model, by its file name or its words)."""
        names = {m: m for m in self.wake_phrases()} | {self.phrase_name(m): m for m in self.wake_phrases()}
        chosen = names.get(model) or names.get(model.replace("_", " "))
        if chosen is None:
            have = ", ".join(self.phrase_name(m) for m in self.wake_phrases()) or "none"
            return f"no wake phrase '{model}' installed (have: {have}; tools/get_wake_models.sh NAME)"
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
        return f'wake phrase: "{self.phrase_name(chosen)}"'

    def status(self) -> dict[str, Any]:
        """JSON-ready, for the control panel."""
        top = self._server.state.last_state.get("top_touch")
        return {
            "wake_phrases": [{"id": m, "name": self.phrase_name(m)} for m in self.wake_phrases()],
            "top_touch": top if isinstance(top, int) and self._server.connected else None,
            "mode": self.mode,
            "state": self.state,
            "model": self.stt.size,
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

    async def set_mode(self, mode: str) -> str:
        if mode not in MODES:
            return f"mode must be one of {', '.join(MODES)}"
        if mode == "wake":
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

    async def listen_once(self, wait_s: float = 8.0) -> Transcript | None:
        """One sentence, now (the Talk key, the console, the panel). The mode's loop pauses meanwhile."""
        paused = self._loop_task is not None and not self._loop_task.done()
        await self._stop_loop()
        try:
            return await self._hear(wait_s, show_listening=True)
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

    async def _hear(self, wait_s: float, show_listening: bool) -> Transcript | None:
        hub = self._hub()
        assert self._recorder is not None
        await self._quiet(hub)
        self.state = "listening"
        if show_listening:
            await self._card("Listening...", "Say it now.", ttl_s=int(wait_s) + 15)
        try:
            ep = await self._recorder.utterance(wait_s)
        finally:
            self.state = "idle"
        if not ep.started:
            if show_listening:
                await self._clear_card()
            return None
        self.state = "thinking"
        try:
            t = await asyncio.to_thread(self.stt.transcribe, ep.audio)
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
                    await self._hear(wait_s=60.0, show_listening=False)
                else:
                    await self._wait_for_wake()
                    if self.say:
                        with contextlib.suppress(Exception):
                            await self.say("Yes?")
                    await self._hear(wait_s=6.0, show_listening=True)
            except NotConnectedError:
                self.state = "idle"
                await asyncio.sleep(3)
            except asyncio.CancelledError:
                self.state = "idle"
                raise
            except Exception:
                log.exception("listening loop")
                await asyncio.sleep(3)

    async def _wait_for_wake(self) -> None:
        hub = self._hub()
        assert self._recorder is not None
        if self._wake is None:
            self._wake = WakeDetector(self._wake_dir, self.wake_model)
        heard = asyncio.Event()
        wake = self._wake
        wake.reset()

        def on_frame(pcm: bytes) -> None:
            if not hub.playing and wake.feed(pcm):
                heard.set()

        await self._quiet(hub)
        self.state = "waiting"
        self._recorder.on_frame = on_frame
        await hub.capture(True)
        try:
            await heard.wait()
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
        last: tuple[str, str, bool] | None = None
        sent_at = 0.0
        while True:
            await asyncio.sleep(poll_s)
            privacy = bool(self._server.body.privacy)
            now = (self.state, self.mode, privacy)
            if now == last and time.monotonic() - sent_at < every_s:
                continue
            roles = [r for r in (Role.BODY, Role.HEAD) if self._server.session(r) is not None]
            if not roles:
                last = None
                continue
            fields: dict[str, Any] = {"state": "idle" if privacy else self.state, "mode": self.mode}
            if self.mode == "wake":
                fields["phrase"] = self.status()["wake_phrase"][:24]
            # The body's status bar, and the head's LEDs (green while it listens).
            for role in roles:
                with contextlib.suppress(NotConnectedError, TimeoutError, ValueError):
                    await self._server.send(MsgType.LISTEN_STATE, to=role, **fields)
            last, sent_at = now, time.monotonic()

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
