"""The body's microphone on the Pi (Milestone 4 slice B).

The body sends its microphone as `mic_pcm` frames on the audio link while the
Pi has asked it to (`capture_start` / `capture_stop`) and privacy is off; the
body enforces privacy itself. ``MicRecorder`` collects them; the first use is
``listen record`` in the console, which saves a WAV file and reports the levels,
so the microphone can be judged before speech-to-text is built on it.
"""

from __future__ import annotations

import asyncio
import io
import math
import time
import wave
from array import array
from collections import deque
from collections.abc import Callable
from pathlib import Path

from companion.audio.frames import FRAME_BYTES, SAMPLE_RATE
from companion.audio.hub import AudioHub
from companion.audio.stt import Endpointer


def wav_bytes(pcm: bytes) -> bytes:
    """16 kHz mono 16-bit PCM as a WAV file."""
    out = io.BytesIO()
    with wave.open(out, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SAMPLE_RATE)
        w.writeframes(pcm)
    return out.getvalue()


def levels_dbfs(pcm: bytes) -> tuple[float, float]:
    """Peak and RMS in dB below full scale (-inf for silence)."""
    samples = array("h", pcm[: len(pcm) // 2 * 2])
    if not samples:
        return -math.inf, -math.inf
    peak = max(abs(s) for s in samples)
    rms = math.sqrt(sum(s * s for s in samples) / len(samples))

    def db(v: float) -> float:
        return 20 * math.log10(v / 32768) if v > 0 else -math.inf

    return db(peak), db(rms)


RECENT_FRAMES = 200  # 4 s of 20 ms frames


class MicRecorder:
    """Collects the body's microphone frames while recording."""

    def __init__(self, hub: AudioHub) -> None:
        self._hub = hub
        self._chunks: list[bytes] | None = None
        self._endpointer: Endpointer | None = None
        self.on_frame: Callable[[bytes], None] | None = None  # every frame (the wake phrase detector)
        # The last few seconds of frames as they came, with their time: after a barge-in the body sends
        # what was said before anyone listened (slice F).
        self._recent: deque[tuple[float, bytes]] = deque(maxlen=RECENT_FRAMES)
        hub.on_mic = self._on_mic

    def _on_mic(self, payload: bytes) -> None:
        self._recent.append((time.monotonic(), payload))
        if self._chunks is not None:
            self._chunks.append(payload)
        if self._endpointer is not None:
            self._endpointer.feed(payload)
        if self.on_frame is not None:
            self.on_frame(payload)

    async def utterance(
        self, wait_s: float = 8.0, poll_s: float = 0.05, since: float | None = None
    ) -> Endpointer:
        """Listen for one utterance: until a pause after speech, at most `wait_s` for speech to start
        (then ``started`` is False), at most the endpointer's max_s for the speech itself. With `since`
        (a monotonic time), the frames received from then on count too (a barge-in's first words)."""
        ep = Endpointer()
        if since is not None:
            ep.start_with([frame for at, frame in list(self._recent) if at >= since])
        self._endpointer = ep
        await self._hub.capture(True)
        began = time.monotonic()
        try:
            while not ep.done:
                await asyncio.sleep(poll_s)
                waited = time.monotonic() - began
                if (not ep.started and waited > wait_s) or waited > wait_s + ep.cfg.max_s:
                    break
        finally:
            await self._hub.capture(False)
            self._endpointer = None
        return ep

    async def record(self, seconds: float) -> tuple[bytes, int]:
        """Listen for `seconds`; the PCM and the number of frames received."""
        self._chunks = []
        await self._hub.capture(True)
        try:
            await asyncio.sleep(seconds)
        finally:
            await self._hub.capture(False)
            await asyncio.sleep(0.1)  # frames already on the way
            chunks, self._chunks = self._chunks, None
        return b"".join(chunks), len(chunks)


def save_recording(directory: Path, pcm: bytes) -> Path:
    directory.mkdir(parents=True, exist_ok=True)
    path = directory / time.strftime("%Y%m%d-%H%M%S.wav")
    path.write_bytes(wav_bytes(pcm))
    return path


def describe_recording(seconds: float, pcm: bytes, frames: int, path: Path) -> str:
    expected = round(seconds * SAMPLE_RATE * 2 / FRAME_BYTES)
    peak, rms = levels_dbfs(pcm)
    lost = max(0, expected - frames)
    if frames == 0:
        return "nothing received: is privacy on (the red key), or the body's audio link down?"
    quiet = " (very quiet: speak closer, or the mic gain is low)" if peak < -30 else ""
    clipped = " (clipping: too loud)" if peak > -0.5 else ""
    return (
        f"recorded {len(pcm) / 2 / SAMPLE_RATE:.1f} s ({frames} frames, {lost} missing): "
        f"peak {peak:.0f} dBFS, rms {rms:.0f} dBFS{quiet}{clipped} -> {path}"
    )
