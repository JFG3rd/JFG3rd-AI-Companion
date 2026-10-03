"""Text-to-speech with Piper, on the Pi (nothing leaves the room).

Voices: English and German (user decision 2026-10-03), a choice of voices per
language with pitch and speed (audio/voices.py), downloaded once into
state/voices/ (tools/get_voices.sh). Piper speaks at the voice's own rate
(22.05 kHz); the audio link runs at 16 kHz, so the output is low-pass
filtered and resampled. Synthesis runs in a worker thread, sentence by
sentence, and is streamed while it is still being made.
"""

from __future__ import annotations

import asyncio
import logging
import re
import threading
from collections import OrderedDict
from collections.abc import AsyncIterator
from pathlib import Path
from typing import Any

from companion.audio.frames import SAMPLE_RATE
from companion.audio.voices import LANGS, VoiceChoice, VoiceSettings

log = logging.getLogger(__name__)

VOICES = LANGS  # the languages the robot speaks
_SENTENCES = re.compile(r"(?<=[.!?;:])\s+")


class TtsUnavailable(RuntimeError):
    pass


def resample(pcm: bytes, rate_in: float, rate_out: int = SAMPLE_RATE) -> bytes:
    """16-bit mono PCM from rate_in to rate_out (a short low-pass first when going down)."""
    import numpy as np

    x = np.frombuffer(pcm, dtype=np.int16).astype(np.float32)
    if rate_in == rate_out or x.size == 0:
        return pcm
    if rate_out < rate_in:
        # Windowed-sinc low-pass at 0.45 * rate_out against aliasing.
        taps = 31
        fc = 0.45 * rate_out / rate_in
        n = np.arange(taps) - (taps - 1) / 2
        h = 2 * fc * np.sinc(2 * fc * n) * np.hamming(taps)
        x = np.convolve(x, h / h.sum(), mode="same")
    n_out = round(x.size * rate_out / rate_in)
    t_in = np.arange(x.size) / rate_in
    t_out = np.arange(n_out) / rate_out
    y = np.interp(t_out, t_in, x)
    return np.clip(y, -32768, 32767).astype(np.int16).tobytes()


class PiperTts:
    """Piper voices chosen per language (VoiceSettings); up to MAX_LOADED kept in memory."""

    MAX_LOADED = 4  # ~100-150 MB each

    def __init__(self, voices_dir: Path, settings: VoiceSettings | None = None) -> None:
        self._dir = voices_dir
        self.settings = settings or VoiceSettings()
        self._voices: OrderedDict[str, Any] = OrderedDict()
        self._load_lock = threading.Lock()

    def model_path(self, voice_id: str) -> Path:
        return self._dir / f"{voice_id}.onnx"

    def installed(self, voice_id: str) -> bool:
        return self.model_path(voice_id).exists() and self.model_path(voice_id).stat().st_size > 0

    def available(self, lang: str = "en") -> bool:
        if lang not in LANGS:
            return False
        try:
            import piper  # noqa: F401
        except ImportError:
            return False
        return self.installed(self.settings.choice[lang].voice)

    async def preload(self) -> None:
        """Load each language's voice ahead of time (each takes ~2 s on the Pi 5)."""
        for lang in LANGS:
            if self.available(lang):
                try:
                    await asyncio.to_thread(self._voice, self.settings.choice[lang].voice)
                except TtsUnavailable as exc:
                    log.warning("%s", exc)

    def _voice(self, voice_id: str) -> Any:
        with self._load_lock:
            if voice_id in self._voices:
                self._voices.move_to_end(voice_id)
                return self._voices[voice_id]
            try:
                from piper import PiperVoice
            except ImportError as exc:
                raise TtsUnavailable("piper-tts is not installed (pip install '.[voice]')") from exc
            if not self.installed(voice_id):
                raise TtsUnavailable(f"voice {voice_id} is not installed (tools/get_voices.sh)")
            self._voices[voice_id] = PiperVoice.load(str(self.model_path(voice_id)))
            # Too many: drop the least recently used, but never a language's own
            # voice (previews must not make the next sentence 2 s late).
            active = {c.voice for c in self.settings.choice.values()}
            for old in [v for v in self._voices if v not in active and v != voice_id]:
                if len(self._voices) <= self.MAX_LOADED:
                    break
                del self._voices[old]
                log.info("voice %s unloaded", old)
            log.info("voice %s loaded", voice_id)
            return self._voices[voice_id]

    @staticmethod
    def _synthesize_sentence(voice: Any, text: str, choice: VoiceChoice) -> bytes:
        # Pitch: the samples are played faster (higher) or slower (deeper), and
        # Piper speaks slower or faster by the same factor so the pace stays.
        pitch = 1.0 + choice.pitch / 100
        base = getattr(voice.config, "length_scale", None) or 1.0
        length = base * pitch * 100 / choice.speed
        speaker = choice.speaker if getattr(voice.config, "num_speakers", 1) > 1 else None
        from piper import SynthesisConfig

        cfg = SynthesisConfig(speaker_id=speaker, length_scale=length)
        pcm = b"".join(chunk.audio_int16_bytes for chunk in voice.synthesize(text, syn_config=cfg))
        return resample(pcm, voice.config.sample_rate * pitch)

    async def speak(
        self, text: str, lang: str = "en", choice: VoiceChoice | None = None
    ) -> AsyncIterator[bytes]:
        """16 kHz PCM, sentence by sentence, as soon as each is ready.

        `choice` overrides the language's voice (Preview)."""
        choice = choice or self.settings.choice[lang]
        voice = await asyncio.to_thread(self._voice, choice.voice)
        for sentence in (s for s in _SENTENCES.split(text.strip()) if s):
            yield await asyncio.to_thread(self._synthesize_sentence, voice, sentence, choice)
