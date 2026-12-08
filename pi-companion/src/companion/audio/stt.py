"""Speech-to-text on the Pi (Milestone 4 slice B): where an utterance starts and
ends in the body's microphone, and Whisper on the Pi 5's CPU.

``Endpointer`` finds one utterance in a stream of 20 ms frames: it learns the
room's level, starts when the sound is clearly above it, and ends after a pause.
``WhisperStt`` turns the utterance into text, in English or German (whichever
Whisper finds more likely for this sentence; other languages are not considered).

Two engines (2026-12-07):
- **whisper.cpp** (``WhisperCpp``, the default when installed): 8-bit models, and the encoder's
  window cut to the sentence plus 2 s instead of Whisper's fixed 30 s. On the Pi 5 a sentence
  takes 0.2-0.8 s with base (faster-whisper: ~3 s, whatever its length). Models in
  state/stt/cpp/ggml-<size>-q8_0.bin (tools/get_whisper_cpp.sh).
- **faster-whisper** (``FasterWhisper``): the 30 s window; models in state/stt/<size>/
  (tools/get_stt_models.sh). Used when whisper.cpp or its model is missing, or when chosen.
"""

from __future__ import annotations

import json
import logging
import math
import re
import threading
import time
from array import array
from dataclasses import dataclass
from pathlib import Path
from typing import Any

from companion.audio.frames import SAMPLE_RATE

log = logging.getLogger(__name__)

FRAME_S = 0.02
LANGUAGES = ("en", "de")


def frame_dbfs(pcm: bytes) -> float:
    samples = array("h", pcm[: len(pcm) // 2 * 2])
    if not samples:
        return -120.0
    rms = math.sqrt(sum(s * s for s in samples) / len(samples))
    return 20 * math.log10(rms / 32768) if rms > 0 else -120.0


SHORT_S = 1.5  # utterances shorter than this get silence around them
PAD_S = 0.4
MAX_TOKENS_BASE = 16  # words Whisper may write: this many plus some per second of speech
MAX_TOKENS_PER_S = 8.0


@dataclass
class EndpointConfig:
    above_floor_db: float = 12.0  # speech: this far above the room's level
    min_level_dbfs: float = -55.0  # ... and at least this loud
    start_s: float = 0.06  # this much speech starts an utterance
    end_silence_s: float = 0.8  # this much quiet after speech ends it
    preroll_s: float = 0.3  # kept from before the start (the first syllable)
    max_s: float = 15.0  # an utterance is cut here
    floor_rise_db_s: float = 3.0  # the room's level follows a louder room this slowly


class Endpointer:
    """Feed 20 ms frames; ``done`` once one utterance has been heard (``audio`` then holds it)."""

    def __init__(self, cfg: EndpointConfig | None = None) -> None:
        self.cfg = cfg or EndpointConfig()
        self.floor_db = -70.0
        self._floor_seeded = False
        self._preroll: list[bytes] = []
        self._speech: list[bytes] = []
        self._run = 0  # frames in a row above the threshold (before the start)
        self._quiet = 0  # frames in a row below it (after the start)
        self.started = False
        self.done = False
        self.cut = False  # ended at max_s rather than at a pause

    @property
    def audio(self) -> bytes:
        return b"".join(self._speech)

    @property
    def seconds(self) -> float:
        return len(self._speech) * FRAME_S

    def start_with(self, frames: list[bytes]) -> None:
        """Speech has already begun (the body's barge-in, slice F): these frames are its start. The
        room's level is the quietest of them (the body sends what came before the speech too)."""
        if not frames or self.started:
            for f in frames:
                self.feed(f)
            return
        self.floor_db = min(frame_dbfs(f) for f in frames)
        self._floor_seeded = True
        self.started = True
        self._speech = list(frames)

    def feed(self, frame: bytes) -> None:
        if self.done:
            return
        level = frame_dbfs(frame)
        cfg = self.cfg
        loud = level >= max(self.floor_db + cfg.above_floor_db, cfg.min_level_dbfs)
        if not self.started:
            # The room's level: follows a quieter room at once, a louder one slowly.
            if not self._floor_seeded:
                self.floor_db, self._floor_seeded = level, True
            elif not loud:
                self.floor_db = min(level, self.floor_db + cfg.floor_rise_db_s * FRAME_S)
            self._preroll.append(frame)
            keep = round(cfg.preroll_s / FRAME_S) + round(cfg.start_s / FRAME_S)
            del self._preroll[:-keep]
            self._run = self._run + 1 if loud else 0
            if self._run * FRAME_S >= cfg.start_s:
                self.started = True
                self._speech = list(self._preroll)
            return
        self._speech.append(frame)
        self._quiet = 0 if loud else self._quiet + 1
        if self._quiet * FRAME_S >= cfg.end_silence_s:
            del self._speech[-self._quiet + round(0.2 / FRAME_S) :]  # keep 0.2 s of the pause
            self.done = True
        elif self.seconds >= cfg.max_s:
            self.done = self.cut = True


@dataclass(frozen=True)
class Transcript:
    text: str
    language: str
    language_prob: float
    audio_s: float
    detect_s: float  # deciding the language (0: decided while transcribing)
    transcribe_s: float
    model: str

    def describe(self) -> str:
        return (
            f'"{self.text}" ({self.language} {self.language_prob:.0%}; {self.audio_s:.1f} s of speech, '
            f"{self.detect_s + self.transcribe_s:.2f} s to text with {self.model})"
        )


class SttUnavailable(RuntimeError):
    pass


class FasterWhisper:
    """faster-whisper models from ``model_dir``/<size>, loaded on first use (int8, the Pi's 4 cores)."""

    name = "faster-whisper"

    def __init__(self, model_dir: Path, size: str = "base", threads: int = 4) -> None:
        self.model_dir = model_dir
        self.size = size
        self.threads = threads
        self._models: dict[str, Any] = {}

    def installed(self, size: str) -> bool:
        return (self.model_dir / size / "model.bin").exists()

    def _model(self, size: str) -> Any:
        if size not in self._models:
            if not self.installed(size):
                raise SttUnavailable(f"the {size} model is not installed (tools/get_stt_models.sh {size})")
            try:
                from faster_whisper import WhisperModel
            except ImportError as exc:  # pragma: no cover - the [listen] extra
                raise SttUnavailable("faster-whisper is not installed (pip install -e '.[listen]')") from exc
            started = time.monotonic()
            self._models[size] = WhisperModel(
                str(self.model_dir / size), device="cpu", compute_type="int8", cpu_threads=self.threads
            )
            log.info("stt: %s model loaded in %.1f s", size, time.monotonic() - started)
        return self._models[size]

    def transcribe(
        self, pcm: bytes, size: str | None = None, language: str | None = None, hint: str | None = None
    ) -> Transcript:
        """Text of one utterance (16 kHz mono 16-bit PCM). Blocking: run it in a thread.

        hint: words that are likely now (Whisper's hotwords), e.g. "thanks" while a card is up."""
        import numpy as np

        size = size or self.size
        model = self._model(size)
        audio = np.frombuffer(pcm, dtype=np.int16).astype(np.float32) / 32768.0
        if len(audio) < SHORT_S * SAMPLE_RATE:
            # A single short word ("thanks", 0.6 s) often came back as nothing: give it some silence.
            pad = np.zeros(int(PAD_S * SAMPLE_RATE), dtype=np.float32)
            audio = np.concatenate([pad, audio, pad])
        started = time.monotonic()
        options = {
            "beam_size": 1,
            "condition_on_previous_text": False,
            "without_timestamps": True,
            "vad_filter": False,  # the Endpointer already cut out the utterance
            # One pass, and no more words than the clip can hold: on 1.6 s of room noise Whisper
            # retried at five higher temperatures, up to 448 tokens each, and took 43 s (2026-12-03).
            "temperature": 0.0,
            "max_new_tokens": int(MAX_TOKENS_BASE + MAX_TOKENS_PER_S * len(pcm) / 2 / SAMPLE_RATE),
        }
        if hint:
            options["hotwords"] = hint
        prob = 1.0
        if language is None:
            # One pass: Whisper finds the language from the same audio it transcribes (deciding it
            # separately encoded everything twice). Only English and German count: anything else
            # is transcribed again in the likelier of the two.
            segments, info = model.transcribe(audio, language=None, **options)
            probs = dict(info.all_language_probs or [])
            total = sum(probs.get(lang, 0.0) for lang in LANGUAGES) or 1.0
            if info.language in LANGUAGES:
                language = info.language
            else:
                language = max(LANGUAGES, key=lambda lang: probs.get(lang, 0.0))
                segments, _ = model.transcribe(audio, language=language, **options)
            prob = probs.get(language, 0.0) / total
        else:
            segments, _ = model.transcribe(audio, language=language, **options)
        detected = time.monotonic()  # the work happens while the segments are read below
        text = " ".join(s.text.strip() for s in segments).strip()
        done = time.monotonic()
        return Transcript(
            text, language, prob, len(pcm) / 2 / SAMPLE_RATE, detected - started, done - detected, size
        )

    def preload(self, size: str | None = None) -> None:
        self._model(size or self.size)


CTX_PER_S = 50  # the encoder's window: 50 positions per second (1500 = Whisper's 30 s)
CTX_MARGIN_S = 2.0  # room around the speech: with 1 s, short words came out in Greek or Polish and
# one German sentence repeated itself (2026-12-07); 2 s fixed both at ~0.05 s more
CTX_STEP = 32
CTX_MAX = 1500


def audio_ctx(seconds: float) -> int:
    """whisper.cpp's encoder window for this much audio: the audio plus the margin, in steps."""
    ctx = math.ceil((seconds + CTX_MARGIN_S) * CTX_PER_S / CTX_STEP) * CTX_STEP
    return min(CTX_MAX, ctx)


SOUND_LABEL = re.compile(
    r"\[[^\]]*\]|\((?:[^()]*(?:music|applause|laugh|noise|sound|popping|silence|"
    r"blank|inaudible|musik|lachen|geräusch|stille)[^()]*)\)|\*[^*]+\*",
    re.IGNORECASE,
)


def without_sound_labels(text: str) -> str:
    """whisper.cpp writes what it hears in silence or noise: [BLANK_AUDIO], (upbeat music), *cough*.
    That is not speech: removed (faster-whisper left such clips empty)."""
    return " ".join(SOUND_LABEL.sub(" ", text).split())


REPEATED = re.compile(r"(\S.{3,}?)(?:[\s.,!?]+\1){2,}[.!?]?", re.IGNORECASE)


def without_repeats(text: str) -> str:
    """A phrase three times or more in a row is Whisper stuck in a loop: kept once ("tense. tense.
    tense." from tiny on a short word, 2026-12-07). Short words ("no, no, no") stay."""
    return REPEATED.sub(lambda m: m.group(1), text)


def pick_language(probs: dict[str, float]) -> tuple[str, float]:
    """English or German, whichever is likelier, and its share of the two."""
    language = max(LANGUAGES, key=lambda lang: probs.get(lang, 0.0))
    total = sum(probs.get(lang, 0.0) for lang in LANGUAGES) or 1.0
    return language, probs.get(language, 0.0) / total


class WhisperCpp:
    """whisper.cpp (pywhispercpp, built on the Pi) with 8-bit models from ``model_dir``/cpp.

    The encoder only looks at the sentence plus a margin (``audio_ctx``), so a short sentence is
    quick. The language is decided first (English or German), then the text in that language.
    One model is used by one thread at a time (a lock per model)."""

    name = "whisper.cpp"
    QUANT = "q8_0"

    def __init__(self, model_dir: Path, threads: int = 4) -> None:
        self.model_dir = model_dir / "cpp"
        self.threads = threads
        self._models: dict[str, Any] = {}
        self._locks: dict[str, threading.Lock] = {}
        self._guard = threading.Lock()

    def path(self, size: str) -> Path:
        return self.model_dir / f"ggml-{size}-{self.QUANT}.bin"

    @staticmethod
    def available() -> bool:
        try:
            import pywhispercpp.model  # noqa: F401
        except (ImportError, OSError):  # OSError: its libraries not found (see tools/get_whisper_cpp.sh)
            return False
        return True

    def installed(self, size: str) -> bool:
        return self.path(size).exists() and self.available()

    def _model(self, size: str) -> tuple[Any, threading.Lock]:
        with self._guard:
            if size not in self._models:
                if not self.path(size).exists():
                    raise SttUnavailable(
                        f"the whisper.cpp {size} model is not installed (tools/get_whisper_cpp.sh)"
                    )
                try:
                    from pywhispercpp.model import Model
                except (ImportError, OSError) as exc:
                    raise SttUnavailable("whisper.cpp is not installed (tools/get_whisper_cpp.sh)") from exc
                logging.getLogger("pywhispercpp").setLevel(logging.WARNING)  # two lines per sentence
                started = time.monotonic()
                model = Model(
                    str(self.path(size)),
                    redirect_whispercpp_logs_to=None,
                    n_threads=self.threads,
                    print_progress=False,
                    print_realtime=False,
                    print_timestamps=False,
                    no_context=True,
                    # Timestamps on: without them, in the short window, short sentences came out
                    # three or four times over ("What is the weather like today? What is ...").
                    no_timestamps=False,
                    single_segment=True,
                    temperature=0.0,
                    temperature_inc=0.2,  # a pass that went wrong (repeating itself) is redone warmer
                    suppress_blank=True,
                )
                # One short pass: language detection runs with the window of the pass before it,
                # which must not be the full 30 s.
                silence = b"\0" * SAMPLE_RATE
                self._models[size], self._locks[size] = model, threading.Lock()
                self._run(model, silence, "en", None)
                log.info("stt: whisper.cpp %s model loaded in %.1f s", size, time.monotonic() - started)
            return self._models[size], self._locks[size]

    def _run(
        self, model: Any, pcm: bytes, language: str | None, hint: str | None
    ) -> tuple[str, str, float, float]:
        """(text, language, its probability, seconds spent deciding the language)."""
        import numpy as np

        audio = np.frombuffer(pcm, dtype=np.int16).astype(np.float32) / 32768.0
        if len(audio) < SHORT_S * SAMPLE_RATE:
            pad = np.zeros(int(PAD_S * SAMPLE_RATE), dtype=np.float32)
            audio = np.concatenate([pad, audio, pad])
        seconds = len(audio) / SAMPLE_RATE
        prob, detect_s = 1.0, 0.0
        if language is None:
            started = time.monotonic()
            _, probs = model.auto_detect_language(audio)
            language, prob = pick_language({k: float(v) for k, v in probs.items()})
            detect_s = time.monotonic() - started
        segments = model.transcribe(
            audio,
            language=language,
            audio_ctx=audio_ctx(seconds),
            max_tokens=int(MAX_TOKENS_BASE + MAX_TOKENS_PER_S * len(pcm) / 2 / SAMPLE_RATE),
            # No hint: whisper.cpp takes it as the text before, and "Stop following me" then came
            # out ten times over (2026-12-07). Settings stay between calls: always clear it.
            initial_prompt="",
        )
        text = without_repeats(without_sound_labels(" ".join(s.text.strip() for s in segments)))
        return text, language, prob, detect_s

    def transcribe(
        self, pcm: bytes, size: str, language: str | None = None, hint: str | None = None
    ) -> Transcript:
        model, lock = self._model(size)
        with lock:
            started = time.monotonic()
            text, language, prob, detect_s = self._run(model, pcm, language, hint)
            total = time.monotonic() - started
        return Transcript(
            text,
            language,
            prob,
            len(pcm) / 2 / SAMPLE_RATE,
            detect_s,
            total - detect_s,
            f"{size} ({self.name})",
        )

    def preload(self, size: str) -> None:
        self._model(size)


ENGINES = ("auto", WhisperCpp.name, FasterWhisper.name)


class WhisperStt:
    """The speech-to-text the companion uses: a model size and an engine.

    engine "auto" uses whisper.cpp where it and the model are installed, else faster-whisper.
    The choice (size, engine) is kept in ``model_dir``/choice.json once changed."""

    def __init__(self, model_dir: Path, size: str = "base", threads: int = 4, engine: str = "auto") -> None:
        self.model_dir = model_dir
        self.size = size
        self.engine = engine
        self.cpp = WhisperCpp(model_dir, threads)
        self.fw = FasterWhisper(model_dir, size, threads)
        self._choice = model_dir / "choice.json"
        try:
            saved = json.loads(self._choice.read_text())
            self.size = str(saved.get("size", self.size))
            if saved.get("engine") in ENGINES:
                self.engine = saved["engine"]
        except (OSError, ValueError, AttributeError):
            pass

    def backend(self, size: str | None = None) -> FasterWhisper | WhisperCpp:
        size = size or self.size
        if self.engine == WhisperCpp.name or (self.engine == "auto" and self.cpp.installed(size)):
            return self.cpp
        return self.fw

    def installed(self, size: str) -> bool:
        if self.engine == WhisperCpp.name:
            return self.cpp.installed(size)
        if self.engine == FasterWhisper.name:
            return self.fw.installed(size)
        return self.cpp.installed(size) or self.fw.installed(size)

    def describe(self) -> str:
        return f"{self.size} ({self.backend().name})"

    def choose(self, size: str | None = None, engine: str | None = None) -> None:
        if size is not None:
            self.size = size
        if engine is not None:
            if engine not in ENGINES:
                raise ValueError(f"engine: {' | '.join(ENGINES)}")
            self.engine = engine
        try:
            self._choice.parent.mkdir(parents=True, exist_ok=True)
            self._choice.write_text(json.dumps({"size": self.size, "engine": self.engine}))
        except OSError as exc:
            log.warning("stt: could not save the choice: %s", exc)

    def transcribe(
        self, pcm: bytes, size: str | None = None, language: str | None = None, hint: str | None = None
    ) -> Transcript:
        """Text of one utterance (16 kHz mono 16-bit PCM). Blocking: run it in a thread.

        hint: words that are likely now (e.g. "thanks" while a card is up)."""
        size = size or self.size
        return self.backend(size).transcribe(pcm, size, language, hint)

    def preload(self) -> None:
        self.backend().preload(self.size)
