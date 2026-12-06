"""The panel's live view, relayed by the Pi (camera_live.py)."""

from __future__ import annotations

import asyncio

import pytest

from companion.camera_live import Dechunker, LiveRelay, PartParser, StreamError

KEY = "0123456789abcdef0123456789abcdef"


def _part(jpeg: bytes) -> bytes:
    return b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %d\r\n\r\n" % len(jpeg) + jpeg + b"\r\n"


def _chunk(data: bytes) -> bytes:
    return b"%x\r\n" % len(data) + data + b"\r\n"


def test_dechunk_and_parts_in_any_pieces():
    frames = [b"\xff\xd8one", b"\xff\xd8second frame", b"\xff\xd8" + b"x" * 3000]
    # as the body sends it: the head, the JPEG and the CRLF of each part as separate chunks
    wire = b"".join(_chunk(p) for f in frames for p in (_part(f)[: -len(f) - 2], f, b"\r\n")) + b"0\r\n\r\n"
    for step in (1, 7, 64, len(wire)):
        dechunk, parser, got = Dechunker(), PartParser(), []
        for i in range(0, len(wire), step):
            got += parser.feed(dechunk.feed(wire[i : i + step]))
        assert got == frames
        assert dechunk.done


def test_garbled_streams_are_refused():
    with pytest.raises(StreamError):
        Dechunker().feed(b"zz\r\n")
    with pytest.raises(StreamError):
        PartParser().feed(b"--frame\r\nContent-Type: image/jpeg\r\n\r\n")  # no length
    with pytest.raises(StreamError):
        PartParser().feed(b"--frame\r\nContent-Length: 99999999\r\n\r\n")


class _FakeBody:
    """An HTTP server that answers /api/camera.mjpg like the body (chunked multipart)."""

    def __init__(self, frames: list[bytes], status: int = 200, hold: bool = False) -> None:
        self.frames = frames
        self.status = status
        self.hold = hold  # keep the stream open after the frames (until the client goes)
        self.requests: list[str] = []
        self.closed = asyncio.Event()

    async def handle(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        head = (await reader.readuntil(b"\r\n\r\n")).decode()
        self.requests.append(head)
        if f"X-Camera-Key: {KEY}" not in head:
            self.status = 401
        if self.status != 200:
            writer.write(b"HTTP/1.1 %d No\r\nContent-Length: 0\r\n\r\n" % self.status)
        else:
            writer.write(
                b"HTTP/1.1 200 OK\r\nContent-Type: multipart/x-mixed-replace; boundary=frame\r\n"
                b"Transfer-Encoding: chunked\r\n\r\n"
            )
            for f in self.frames:
                writer.write(_chunk(_part(f)))
                await writer.drain()
                await asyncio.sleep(0.01)
            if self.hold:
                await reader.read()  # until the Pi hangs up
            else:
                writer.write(b"0\r\n\r\n")
        await writer.drain()
        writer.close()
        self.closed.set()


async def _serve(body: _FakeBody):  # type: ignore[no-untyped-def]
    server = await asyncio.start_server(body.handle, "127.0.0.1", 0)
    return server, server.sockets[0].getsockname()[1]


async def test_one_stream_for_two_viewers_then_the_body_ends_it():
    body = _FakeBody([b"\xff\xd8a", b"\xff\xd8b", b"\xff\xd8c"])
    server, port = await _serve(body)
    relay = LiveRelay(lambda: ("127.0.0.1", port, KEY, None))
    seen: dict[str, list[bytes]] = {"one": [], "two": []}
    why: dict[str, str] = {}
    done = asyncio.Event()

    def viewer(name: str):  # type: ignore[no-untyped-def]
        async def send(frame: bytes) -> None:
            seen[name].append(frame)

        async def ended(text: str) -> None:
            why[name] = text
            if len(why) == 2:
                done.set()

        return send, ended

    relay.watch(*viewer("one"))
    relay.watch(*viewer("two"))
    await asyncio.wait_for(done.wait(), 5)
    assert len(body.requests) == 1  # one stream from the body for both
    assert relay.frames == 3 and relay.viewers == 0
    for name in ("one", "two"):
        assert seen[name] and seen[name][-1] == b"\xff\xd8c"  # a slow viewer may skip, never reorder
        assert "ended" in why[name]
    server.close()


async def test_the_last_viewer_leaving_stops_the_stream():
    body = _FakeBody([b"\xff\xd8a"], hold=True)
    server, port = await _serve(body)
    relay = LiveRelay(lambda: ("127.0.0.1", port, KEY, None))
    got = asyncio.Event()

    async def send(frame: bytes) -> None:
        got.set()

    async def ended(text: str) -> None:
        raise AssertionError("a viewer who left is not told")

    v = relay.watch(send, ended)
    await asyncio.wait_for(got.wait(), 5)
    await relay.leave(v)
    await asyncio.wait_for(body.closed.wait(), 5)  # the Pi hung up on the body
    assert relay.viewers == 0
    server.close()


@pytest.mark.parametrize(("status", "text"), [(401, "locked"), (403, "privacy"), (503, "busy")])
async def test_refusals_are_told(status, text):
    body = _FakeBody([], status=status)
    server, port = await _serve(body)
    relay = LiveRelay(lambda: ("127.0.0.1", port, KEY, None))
    told: list[str] = []
    done = asyncio.Event()

    async def send(frame: bytes) -> None:
        pass

    async def ended(why: str) -> None:
        told.append(why)
        done.set()

    relay.watch(send, ended)
    await asyncio.wait_for(done.wait(), 5)
    assert text in told[0]
    server.close()


async def test_no_camera():
    relay = LiveRelay(lambda: None)
    told: list[str] = []
    done = asyncio.Event()

    async def send(frame: bytes) -> None:
        pass

    async def ended(why: str) -> None:
        told.append(why)
        done.set()

    relay.watch(send, ended)
    await asyncio.wait_for(done.wait(), 5)
    assert "no camera" in told[0]
