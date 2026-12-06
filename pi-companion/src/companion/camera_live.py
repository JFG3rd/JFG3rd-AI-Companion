"""The panel's live view of the body camera, relayed by the Pi (2026-12-05).

The body's MJPEG route (``GET /api/camera.mjpg``) needs the camera key, which no browser may have.
So the Pi holds **one** stream from the body while anyone watches and hands each new JPEG to every
panel viewer over the panel's own authenticated WebSocket (binary messages). A slow viewer only ever
gets the newest frame. The stream ends when the last viewer leaves, when the body ends it (privacy,
5 minutes) or when the body is gone; the viewers are then told why.

The body sends the stream as HTTP/1.1 chunked transfer, with multipart parts that each carry a
``Content-Length`` (components/web_server, ``live_task``).
"""

from __future__ import annotations

import asyncio
import contextlib
import logging
import ssl
from collections.abc import Awaitable, Callable
from dataclasses import dataclass, field

log = logging.getLogger(__name__)

MAX_FRAME = 512 * 1024  # bigger than anything the body sends (640x360 q70: ~11 KB)
CONNECT_TIMEOUT_S = 4.0
READ_TIMEOUT_S = 6.0  # the body sends ~8 frames a second; this long without bytes: it is gone

# (host, port, key, TLS context or None) or None: no camera. A paired body serves HTTPS (M1.4).
Target = Callable[[], "tuple[str, int, str, ssl.SSLContext | None] | None"]


class StreamError(Exception):
    """The stream could not start or broke; the text is for the viewers."""


class Dechunker:
    """HTTP/1.1 chunked transfer -> the bytes inside, fed piece by piece."""

    def __init__(self) -> None:
        self._buf = bytearray()
        self._left = 0  # bytes left in the current chunk (+2 for its CRLF once it is read)
        self._in_data = False
        self.done = False

    def feed(self, data: bytes) -> bytes:
        self._buf += data
        out = bytearray()
        while not self.done:
            if self._in_data:
                if self._left:
                    take = min(self._left, len(self._buf))
                    if not take:
                        break
                    out += self._buf[:take]
                    del self._buf[:take]
                    self._left -= take
                    continue
                if len(self._buf) < 2:
                    break
                del self._buf[:2]  # the CRLF after the chunk
                self._in_data = False
                continue
            end = self._buf.find(b"\r\n")
            if end < 0:
                if len(self._buf) > 64:
                    raise StreamError("the stream is garbled")
                break
            size_text = bytes(self._buf[:end]).split(b";")[0].strip()
            del self._buf[: end + 2]
            try:
                size = int(size_text, 16)
            except ValueError as exc:
                raise StreamError("the stream is garbled") from exc
            if size == 0:
                self.done = True
                break
            self._left = size
            self._in_data = True
        return bytes(out)


class Frame(bytes):
    """A JPEG from the stream, with its part headers (lower-case names), e.g. the head's ``x-head`` stamp."""

    head: dict[str, str]


class PartParser:
    """multipart/x-mixed-replace with Content-Length -> whole JPEGs (as Frame, with their part headers)."""

    def __init__(self) -> None:
        self._buf = bytearray()
        self._need: int | None = None  # the body length of the part being read
        self._head: dict[str, str] = {}

    def feed(self, data: bytes) -> list[bytes]:
        self._buf += data
        frames: list[bytes] = []
        while True:
            if self._need is None:
                head_end = self._buf.find(b"\r\n\r\n")
                if head_end < 0:
                    if len(self._buf) > 1024:
                        raise StreamError("the stream is garbled")
                    break
                head = bytes(self._buf[:head_end]).decode("latin-1")
                del self._buf[: head_end + 4]
                length = None
                self._head = {}
                for line in head.split("\r\n"):
                    name, _, value = line.partition(":")
                    self._head[name.strip().lower()] = value.strip()
                    if name.strip().lower() == "content-length":
                        with contextlib.suppress(ValueError):
                            length = int(value.strip())
                if length is None or not 0 < length <= MAX_FRAME:
                    raise StreamError("a frame without a usable length")
                self._need = length
            if len(self._buf) < self._need:
                break
            frame = Frame(self._buf[: self._need])
            frame.head = self._head
            frames.append(frame)
            del self._buf[: self._need]
            self._need = None
            # the CRLF after the part, before the next boundary
            while self._buf[:2] == b"\r\n":
                del self._buf[:2]
        return frames


@dataclass(eq=False)
class Viewer:
    send: Callable[[bytes], Awaitable[None]]
    ended: Callable[[str], Awaitable[None]]
    latest: bytes | None = None
    wake: asyncio.Event = field(default_factory=asyncio.Event)
    task: asyncio.Task[None] | None = None


class LiveRelay:
    def __init__(self, target: Target, name: str = "body") -> None:
        self.name = name
        self._target = target
        self._viewers: set[Viewer] = set()
        self._stream: asyncio.Task[None] | None = None
        self.frames = 0

    @property
    def viewers(self) -> int:
        return len(self._viewers)

    def watch(
        self, send: Callable[[bytes], Awaitable[None]], ended: Callable[[str], Awaitable[None]]
    ) -> Viewer:
        """A new viewer: frames go to send(); ended(why) once the view stops for them."""
        viewer = Viewer(send, ended)
        viewer.task = asyncio.create_task(self._feed(viewer))
        self._viewers.add(viewer)
        if self._stream is None or self._stream.done():
            self._stream = asyncio.create_task(self._run())
        return viewer

    async def leave(self, viewer: Viewer) -> None:
        """A viewer stops watching (or its page closed); the stream stops with the last one."""
        if viewer not in self._viewers:
            return
        self._viewers.discard(viewer)
        if viewer.task is not None:
            viewer.task.cancel()
            with contextlib.suppress(asyncio.CancelledError):
                await viewer.task
        if not self._viewers and self._stream is not None:
            self._stream.cancel()
            with contextlib.suppress(asyncio.CancelledError):
                await self._stream
            self._stream = None

    async def stop(self) -> None:
        for viewer in list(self._viewers):
            await self.leave(viewer)

    @staticmethod
    async def _feed(viewer: Viewer) -> None:
        while True:
            await viewer.wake.wait()
            viewer.wake.clear()
            frame, viewer.latest = viewer.latest, None
            if frame:
                await viewer.send(frame)

    async def _run(self) -> None:
        why = "the live view ended (after 5 minutes, or privacy)"
        try:
            await self._stream_frames()
        except asyncio.CancelledError:
            raise
        except StreamError as exc:
            why = str(exc)
        except (OSError, TimeoutError, asyncio.IncompleteReadError, ssl.SSLError):
            why = f"the {self.name} stopped answering"
        except Exception:
            log.exception("camera live view failed")
            why = "the live view failed; see the companion log"
        log.info("%s camera live view: %s (%d frames)", self.name, why, self.frames)
        for viewer in list(self._viewers):
            self._viewers.discard(viewer)
            if viewer.task is not None:
                viewer.task.cancel()
            with contextlib.suppress(Exception):
                await viewer.ended(why)
        self._stream = None

    async def _stream_frames(self) -> None:
        target = self._target()
        if target is None:
            raise StreamError(f"the {self.name} has no camera, or is not connected")
        host, port, key, tls = target
        reader, writer = await asyncio.wait_for(
            asyncio.open_connection(host, port, ssl=tls, server_hostname=host if tls else None),
            CONNECT_TIMEOUT_S,
        )
        try:
            writer.write(
                (
                    f"GET /api/camera.mjpg HTTP/1.1\r\nHost: {host}\r\nX-Camera-Key: {key}\r\n"
                    "Connection: close\r\n\r\n"
                ).encode()
            )
            await writer.drain()
            status = await asyncio.wait_for(reader.readline(), READ_TIMEOUT_S)
            parts = status.split()
            code = int(parts[1]) if len(parts) > 1 and parts[1].isdigit() else 0
            chunked = False
            while True:
                line = await asyncio.wait_for(reader.readline(), READ_TIMEOUT_S)
                if line in (b"\r\n", b"\n", b""):
                    break
                name, _, value = line.decode("latin-1").partition(":")
                if name.strip().lower() == "transfer-encoding" and "chunked" in value.lower():
                    chunked = True
            if code != 200:
                raise StreamError(
                    {
                        401: "the camera is locked (no camera key yet)",
                        403: "privacy is on",
                        503: "the camera is busy",
                    }.get(code, f"the {self.name} refused the live view (HTTP {code})")
                )
            log.info("%s camera live view: started for %d viewer(s)", self.name, len(self._viewers))
            dechunk = Dechunker() if chunked else None
            parser = PartParser()
            while True:
                data = await asyncio.wait_for(reader.read(65536), READ_TIMEOUT_S)
                if not data:
                    return  # the body ended it (5 minutes, privacy)
                inner = dechunk.feed(data) if dechunk else data
                for frame in parser.feed(inner):
                    self.frames += 1
                    for viewer in self._viewers:
                        viewer.latest = frame
                        viewer.wake.set()
                if dechunk and dechunk.done:
                    return
        finally:
            writer.close()
            with contextlib.suppress(Exception):
                await writer.wait_closed()
