"""Speech-to-text on the Pi (Milestone 4 slice B): where an utterance starts and
ends in the body's microphone, and faster-whisper on the Pi 5's CPU.

``Endpointer`` finds one utterance in a stream of 20 ms frames: it learns the
room's level, starts when the sound is clearly above it, and ends after a pause.
``WhisperStt`` turns the utterance into text, in English or German (whichever
Whisper finds more likely for this sentence; other languages are not considered).
Models live in state/stt/<size>/ (tools/get_stt_models.sh).
"""

from __future__ import annotations

import logging
import math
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


class WhisperStt:
    """faster-whisper models from ``model_dir``/<size>, loaded on first use (int8, the Pi's 4 cores)."""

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

    def preload(self) -> None:
        self._model(self.size)
