"""Lip-sync, level 1: the head's mouth follows the loudness of the speech.

The hub hands over every 20 ms frame it sends to the body with the moment the
body will play it; this turns pairs of frames into a mouth level (0..1, from
their loudness in dB) and sends `mouth` to the head at that moment, ~25 per
second. When the speech ends or is stopped the mouth closes.
"""

from __future__ import annotations

import asyncio
import contextlib
import logging
import math
import time
from collections import deque
from collections.abc import Awaitable, Callable

log = logging.getLogger(__name__)

# The body starts playing ~150 ms (its prefill) after the first frame reaches it,
# plus the network and the codec's DMA buffers.
PLAYBACK_DELAY_S = 0.20
QUIET_DB = -42.0  # at or below: closed
LOUD_DB = -14.0  # at or above: fully open
FRAMES_PER_LEVEL = 2  # 40 ms per mouth message


def frame_level(pcm: bytes) -> float:
    """Mouth opening 0..1 for 16-bit PCM, from its RMS in dB below full scale."""
    n = len(pcm) // 2
    if n == 0:
        return 0.0
    import numpy as np

    x = np.frombuffer(pcm[: n * 2], dtype="<i2").astype(np.float32)
    rms = float(np.sqrt(np.mean(x * x))) / 32768.0
    if rms <= 0.0:
        return 0.0
    db = 20.0 * math.log10(rms)
    return min(1.0, max(0.0, (db - QUIET_DB) / (LOUD_DB - QUIET_DB)))


class MouthTrack:
    """Collects (play time, level) and sends each level to the head on time."""

    def __init__(
        self, send: Callable[[float], Awaitable[None]], cue: Callable[[str], Awaitable[None]] | None = None
    ) -> None:
        self._send = send
        # Slice E: `speech` start / phrase / stop for the head, at the play time of a phrase's first
        # frame (beats and blinks at the ends of phrases).
        self._cue = cue
        self._next_phrase = False
        self._started = False
        self._queue: deque[tuple[float, float | str]] = deque()
        self._pending: list[float] = []
        self._pending_at = 0.0
        self._wake = asyncio.Event()
        self._done = False
        self._task = asyncio.get_running_loop().create_task(self._run())

    def phrase(self) -> None:
        """The next frame starts a new phrase (sentence): the head hears of it as it plays."""
        self._next_phrase = True

    def add(self, pcm: bytes, play_at: float) -> None:
        """One frame the body will play at `play_at` (time.monotonic())."""
        if self._next_phrase and self._cue is not None:
            self._flush()
            self._queue.append((play_at, "phrase" if self._started else "start"))
            self._started = True
            self._wake.set()
        self._next_phrase = False
        if not self._pending:
            self._pending_at = play_at
        self._pending.append(frame_level(pcm))
        if len(self._pending) >= FRAMES_PER_LEVEL:
            self._flush()

    def _flush(self) -> None:
        if self._pending:
            self._queue.append((self._pending_at, max(self._pending)))
            self._pending = []
            self._wake.set()

    async def finish(self) -> None:
        """The speech is complete: play out the levels, then close the mouth."""
        self._flush()
        self._done = True
        self._wake.set()
        with contextlib.suppress(asyncio.CancelledError):
            await self._task

    async def stop(self) -> None:
        """Stopped mid-sentence: close the mouth now."""
        self._task.cancel()
        with contextlib.suppress(asyncio.CancelledError):
            await self._task
        await self._safe_send(0.0)
        await self._safe_cue("stop")

    async def _run(self) -> None:
        last = -1.0
        while True:
            if not self._queue:
                if self._done:
                    break
                self._wake.clear()
                await self._wake.wait()
                continue
            at, level = self._queue.popleft()
            delay = at - time.monotonic()
            if delay > 0:
                await asyncio.sleep(delay)
            elif delay < -0.1 and not isinstance(level, str):
                continue  # already played: skip, don't let the mouth lag behind
            if isinstance(level, str):
                await self._safe_cue(level)
                continue
            level = round(level, 2)
            if level != last:
                await self._safe_send(level)
                last = level
        await asyncio.sleep(FRAMES_PER_LEVEL * 0.02)
        await self._safe_send(0.0)
        await self._safe_cue("stop")

    async def _safe_cue(self, state: str) -> None:
        if self._cue is None or not self._started:
            return
        if state == "stop":
            self._started = False
        try:
            await self._cue(state)
        except Exception as exc:
            log.debug("speech cue: %s", exc)

    async def _safe_send(self, level: float) -> None:
        try:
            await self._send(level)
        except Exception as exc:  # the head may be away; speech goes on without the mouth
            log.debug("mouth: %s", exc)
