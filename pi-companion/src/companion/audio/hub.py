"""The body's audio connection (ws://<pi>:8765/audio).

Streams speech to the body's speaker in real time: never more than `lead_s`
ahead of what the speaker has played (the body's jitter buffer holds 4 s), so
a stop takes effect quickly. Receives the body's microphone frames (slice B)
and hands them to `on_mic`.
"""

from __future__ import annotations

import asyncio
import contextlib
import logging
import time
from collections.abc import AsyncIterator, Callable

from websockets.asyncio.server import ServerConnection
from websockets.exceptions import ConnectionClosed

from companion.audio.frames import FRAME_BYTES, SAMPLE_RATE, Kind, decode, encode
from companion.audio.lipsync import PLAYBACK_DELAY_S

log = logging.getLogger(__name__)

FRAME_S = FRAME_BYTES / 2 / SAMPLE_RATE  # 20 ms
STALL_S = 0.1  # behind real time by more than this: the speech paused, pace afresh
BURST_S = 0.3  # sent at once at the start; then twice real time up to the lead


class AudioNotConnected(RuntimeError):
    pass


class AudioHub:
    def __init__(self, lead_s: float = 1.5, hello_timeout_s: float = 5.0) -> None:
        self._lead_s = lead_s
        self._hello_timeout_s = hello_timeout_s
        self._conn: ServerConnection | None = None
        self.device: str | None = None
        self._seq = 0
        self._send_lock = asyncio.Lock()
        self.playing = False
        self.on_mic: Callable[[bytes], None] | None = None
        self.on_mic_ref: Callable[[bytes], None] | None = None  # the echo test's mic + reference frames
        # Barge-in by voice (slice F): the body's setting (sent at every connect) and its report.
        self.barge_mode: tuple[bool, int] = (False, 10)
        self.on_barge: Callable[[], None] | None = None
        self.barge_at = 0.0  # when the body last reported speech over the robot (monotonic)
        self.capture_wanted = False  # the body forgets capture_start when its link drops: sent again
        self.frames_out = 0

    @property
    def connected(self) -> bool:
        return self._conn is not None

    async def handle(self, conn: ServerConnection) -> None:
        """One body audio connection: a hello, then frames until it closes."""
        peer = conn.remote_address
        try:
            first = await asyncio.wait_for(conn.recv(), self._hello_timeout_s)
            frame = decode(first) if isinstance(first, bytes) else None
            if frame is None or frame.kind != Kind.HELLO:
                await conn.close(1008, "expected an audio hello")
                return
        except (TimeoutError, ValueError, ConnectionClosed):
            with contextlib.suppress(ConnectionClosed):
                await conn.close(1008, "no audio hello")
            return
        if self._conn is not None:
            log.warning("a new audio connection replaces the old one")
            with contextlib.suppress(ConnectionClosed):
                await self._conn.close(1001, "replaced")
        self._conn = conn
        self.device = frame.payload.decode(errors="replace")
        log.info("audio link from %s (%s)", self.device, peer[0] if peer else "?")
        if self.capture_wanted:
            # Listening (the wake phrase, always) while the link dropped: carry on.
            with contextlib.suppress(ConnectionClosed, AudioNotConnected):
                await self._send(Kind.CAPTURE_START)
            log.info("audio link back: microphone on again")
        with contextlib.suppress(ConnectionClosed, AudioNotConnected):
            await self._send_barge_mode()
        try:
            async for raw in conn:
                if not isinstance(raw, bytes):
                    continue
                try:
                    f = decode(raw)
                except ValueError:
                    continue
                if f.kind == Kind.MIC_PCM and self.on_mic is not None:
                    # The body sends several 20 ms frames at once (fewer Wi-Fi packets); the listeners
                    # count each call as 20 ms.
                    for i in range(0, len(f.payload), FRAME_BYTES):
                        self.on_mic(f.payload[i : i + FRAME_BYTES])
                elif f.kind == Kind.MIC_REF and self.on_mic_ref is not None:
                    self.on_mic_ref(f.payload)
                elif f.kind == Kind.BARGE_IN:
                    self.barge_at = time.monotonic()
                    log.info("barge-in: someone talks over the robot")
                    if self.on_barge is not None:
                        self.on_barge()
        except ConnectionClosed:
            pass
        finally:
            if self._conn is conn:
                self._conn = None
                self.playing = False
                log.warning("audio link closed")

    async def _send(self, kind: Kind, payload: bytes = b"") -> None:
        conn = self._conn
        if conn is None:
            raise AudioNotConnected("the body's audio link is not connected")
        async with self._send_lock:
            self._seq = (self._seq + 1) & 0xFFFF
            await conn.send(encode(kind, self._seq, payload))

    async def play(
        self, pcm_chunks: AsyncIterator[bytes], on_frame: Callable[[bytes, float], None] | None = None
    ) -> float:
        """Stream 16 kHz mono PCM to the speaker; returns the seconds played.

        Paced to real time plus `lead_s`. Cancelling it stops the speaker at once.
        """
        sent_s = 0.0
        first_sent: float | None = None
        start = time.monotonic()
        pending = b""
        self.playing = True
        try:
            async for chunk in pcm_chunks:
                pending += chunk
                while len(pending) >= FRAME_BYTES:
                    frame, pending = pending[:FRAME_BYTES], pending[FRAME_BYTES:]
                    ahead = sent_s - (time.monotonic() - start)
                    if ahead < -STALL_S:
                        # The speech paused (the next sentence was still being written): the body
                        # played silence meanwhile. Pace afresh from here, as at the start.
                        shift = -ahead
                        start += shift
                        if first_sent is not None:
                            first_sent += shift
                        ahead = 0.0
                    if ahead > self._lead_s:
                        await asyncio.sleep(ahead - self._lead_s)
                    elif ahead > BURST_S:
                        # Twice real time: builds the lead without flooding the
                        # body's small TCP receive queue (a burst stalled it).
                        await asyncio.sleep(FRAME_S / 2)
                    await self._send(Kind.SPEAKER_PCM, frame)
                    self.frames_out += 1
                    if on_frame is not None:
                        if first_sent is None:
                            first_sent = time.monotonic()
                        # When the body plays it (lip-sync): its prefill, then real time.
                        on_frame(frame, first_sent + PLAYBACK_DELAY_S + sent_s)
                    sent_s += FRAME_BYTES / 2 / SAMPLE_RATE
            if pending:
                await self._send(Kind.SPEAKER_PCM, pending if len(pending) % 2 == 0 else pending[:-1])
                sent_s += len(pending) / 2 / SAMPLE_RATE
            await self._send(Kind.SPEAKER_END)
            # Until the speaker has played it out (what is still buffered on the body).
            await asyncio.sleep(max(0.0, sent_s - (time.monotonic() - start)) + 0.15)
            return sent_s
        except asyncio.CancelledError:
            with contextlib.suppress(AudioNotConnected, ConnectionClosed):
                await self._send(Kind.SPEAKER_STOP)
            raise
        finally:
            self.playing = False

    async def stop(self) -> None:
        await self._send(Kind.SPEAKER_STOP)

    async def set_volume(self, volume: int) -> None:
        if not 0 <= volume <= 100:
            raise ValueError("volume must be 0..100")
        await self._send(Kind.VOLUME, bytes([volume]))

    async def set_volume_max(self, top: int) -> None:
        """The speaker maximum: the codec's volume at volume 100; the volume spans 40 dB below it."""
        if not 20 <= top <= 100:
            raise ValueError("speaker maximum must be 20..100")
        await self._send(Kind.VOLUME_MAX, bytes([top]))

    async def set_barge_mode(self, on: bool, margin_db: int) -> None:
        """Barge-in on the body: its echo canceller and detector run while it speaks."""
        self.barge_mode = (on, margin_db)
        if self.connected:
            await self._send_barge_mode()

    async def _send_barge_mode(self) -> None:
        on, margin = self.barge_mode
        await self._send(Kind.BARGE_MODE, bytes([1 if on else 0, max(3, min(30, margin))]))

    async def ref_test(self, on: bool, trace: bool = False) -> None:
        """The echo test: the body sends its mic and its codec's echo reference (MIC_REF) meanwhile.
        With `trace`, instead, while it speaks: the raw mic, the cleaned mic and the reference."""
        await self._send(Kind.REF_TEST, bytes([0 if not on else 2 if trace else 1]))

    async def set_muted(self, on: bool) -> None:
        """The body's speaker mute (its own switch; the panel may set it too)."""
        await self._send(Kind.MUTE, bytes([1 if on else 0]))

    async def capture(self, on: bool) -> None:
        self.capture_wanted = on
        await self._send(Kind.CAPTURE_START if on else Kind.CAPTURE_STOP)
