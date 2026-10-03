"""Text-to-speech with Piper, on the Pi (nothing leaves the room).

Voices: English and German (user decision 2026-10-03), downloaded once into
state/voices/ (tools/get_voices.sh). Piper speaks at the voice's own rate
(22.05 kHz); the audio link runs at 16 kHz, so the output is low-pass
filtered and resampled. Synthesis runs in a worker thread, sentence by
sentence, and is streamed while it is still being made.
"""

from __future__ import annotations

import asyncio
import logging
import re
from collections.abc import AsyncIterator
from pathlib import Path
from typing import Any

from companion.audio.frames import SAMPLE_RATE

log = logging.getLogger(__name__)

VOICES = {"en": "en_US-lessac-medium", "de": "de_DE-thorsten-medium"}
_SENTENCES = re.compile(r"(?<=[.!?;:])\s+")


class TtsUnavailable(RuntimeError):
    pass


def resample(pcm: bytes, rate_in: int, rate_out: int = SAMPLE_RATE) -> bytes:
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
    def __init__(self, voices_dir: Path) -> None:
        self._dir = voices_dir
        self._voices: dict[str, Any] = {}

    def model_path(self, lang: str) -> Path:
        if lang not in VOICES:
            raise ValueError(f"language must be one of {', '.join(VOICES)}")
        return self._dir / f"{VOICES[lang]}.onnx"

    def available(self, lang: str = "en") -> bool:
        try:
            import piper  # noqa: F401
        except ImportError:
            return False
        return self.model_path(lang).exists()

    async def preload(self) -> None:
        """Load the installed voices ahead of time (each takes ~2 s on the Pi 5)."""
        for lang in VOICES:
            if self.available(lang):
                try:
                    await asyncio.to_thread(self._voice, lang)
                except TtsUnavailable as exc:
                    log.warning("%s", exc)

    def _voice(self, lang: str) -> Any:
        if lang not in self._voices:
            try:
                from piper import PiperVoice
            except ImportError as exc:
                raise TtsUnavailable("piper-tts is not installed (pip install '.[voice]')") from exc
            path = self.model_path(lang)
            if not path.exists():
                raise TtsUnavailable(f"voice {path.name} is missing (tools/get_voices.sh)")
            self._voices[lang] = PiperVoice.load(str(path))
            log.info("voice %s loaded", path.name)
        return self._voices[lang]

    def _synthesize_sentence(self, voice: Any, text: str) -> bytes:
        rate = voice.config.sample_rate
        if hasattr(voice, "synthesize_stream_raw"):  # piper-tts 1.2
            pcm = b"".join(voice.synthesize_stream_raw(text))
        else:  # piper-tts 1.3: AudioChunk objects
            pcm = b"".join(chunk.audio_int16_bytes for chunk in voice.synthesize(text))
        return resample(pcm, rate)

    async def speak(self, text: str, lang: str = "en") -> AsyncIterator[bytes]:
        """16 kHz PCM, sentence by sentence, as soon as each is ready."""
        voice = await asyncio.to_thread(self._voice, lang)
        for sentence in (s for s in _SENTENCES.split(text.strip()) if s):
            yield await asyncio.to_thread(self._synthesize_sentence, voice, sentence)
