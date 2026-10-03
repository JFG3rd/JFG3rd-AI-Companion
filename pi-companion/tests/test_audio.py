"""The body's audio link (Milestone 4): framing, the hub over a real WebSocket, say/volume."""

import asyncio
import contextlib
import math
import struct

import pytest
from websockets.asyncio.client import connect

from companion.audio.frames import FRAME_BYTES, Kind, decode, encode
from companion.audio.hub import AudioHub
from companion.audio.tts import resample
from companion.cli import Command, CommandError, CommandRunner, parse_command


def test_frame_round_trip_and_refusals():
    pcm = bytes(range(256)) * 2
    f = decode(encode(Kind.SPEAKER_PCM, 513, pcm))
    assert (f.kind, f.seq, f.payload) == (Kind.SPEAKER_PCM, 513, pcm)
    assert encode(Kind.HELLO, 1, b"x")[:4] == b"AU\x01\x01"
    with pytest.raises(ValueError):
        decode(b"XX" + encode(Kind.HELLO, 1)[2:])  # bad magic
    with pytest.raises(ValueError):
        decode(encode(Kind.SPEAKER_PCM, 1, b"abcd")[:-1])  # length mismatch
    with pytest.raises(ValueError):
        decode(b"AU\x01\x63" + struct.pack("<HH", 1, 0))  # unknown kind


def test_resample_keeps_a_tone_and_the_length():
    np = pytest.importorskip("numpy")
    rate = 22050
    t = np.arange(rate) / rate
    tone = (np.sin(2 * math.pi * 440 * t) * 10000).astype("<i2").tobytes()
    out = np.frombuffer(resample(tone, rate, 16000), dtype="<i2")
    assert abs(out.size - 16000) <= 1
    # Still a 440 Hz tone of the same loudness: count zero crossings, check the peak.
    crossings = np.count_nonzero(np.diff(np.signbit(out[200:-200].astype(int))))
    assert 850 <= crossings <= 866  # 0.975 s of 440 Hz
    assert 9000 <= np.abs(out[200:-200]).max() <= 10500


@pytest.mark.parametrize(
    ("line", "expected"),
    [
        ("say Hello there", Command("say", ("en", "Hello there"))),
        ("say de Guten Morgen", Command("say", ("de", "Guten Morgen"))),
        ("say de", Command("say", ("en", "de"))),  # one word: it is the text
        ("volume 40", Command("volume", (40,))),
        ("voice stop", Command("voice", ("stop",))),
    ],
)
def test_parse_voice_commands(line, expected):
    assert parse_command(line) == expected


@pytest.mark.parametrize("line", ["say", "volume", "volume 101", "voice", "voice go"])
def test_parse_voice_command_errors(line):
    with pytest.raises(CommandError):
        parse_command(line)


class FakeTts:
    """Half a second of 'speech' per sentence, made at once."""

    def __init__(self) -> None:
        self.said: list[tuple[str, str]] = []

    def available(self, lang: str) -> bool:
        return lang in ("en", "de")

    async def speak(self, text: str, lang: str):
        self.said.append((lang, text))
        yield b"\x01\x00" * 8000


class BodyAudio:
    """The body's side of /audio: says hello, records every frame it gets."""

    def __init__(self, url: str) -> None:
        self.url = url
        self.frames: list = []
        self.ready = asyncio.Event()

    async def run(self) -> None:
        async with connect(self.url) as ws:
            await ws.send(encode(Kind.HELLO, 0, b"body-test"))
            self.ready.set()
            async for raw in ws:
                self.frames.append(decode(raw))


@pytest.fixture
async def body_audio(server):
    server.audio = AudioHub(lead_s=0.2)
    body = BodyAudio(f"ws://127.0.0.1:{server.port}/audio")
    task = asyncio.create_task(body.run())
    await asyncio.wait_for(body.ready.wait(), 5)
    for _ in range(50):
        if server.audio.connected:
            break
        await asyncio.sleep(0.02)
    yield body
    task.cancel()
    with contextlib.suppress(asyncio.CancelledError, Exception):
        await task


async def test_hub_streams_paced_frames_and_an_end(server, body_audio):
    hub = server.audio
    assert hub.device == "body-test"
    t0 = asyncio.get_running_loop().time()

    async def speech():
        yield b"\x00\x00" * 16000  # one second
        yield b"\x00\x00" * 100  # and a part frame

    played = await hub.play(speech())
    took = asyncio.get_running_loop().time() - t0
    await asyncio.sleep(0.05)
    pcm = [f for f in body_audio.frames if f.kind == Kind.SPEAKER_PCM]
    assert len(pcm) == 51 and all(len(f.payload) == FRAME_BYTES for f in pcm[:-1])
    assert len(pcm[-1].payload) == 200
    assert body_audio.frames[-1].kind == Kind.SPEAKER_END
    assert played == pytest.approx(1.00625)
    assert 0.8 <= took <= 1.6  # paced to real time (a 0.2 s lead), then waits for the speaker


async def test_say_volume_and_stop(server, body_audio):
    tts = FakeTts()
    runner = CommandRunner(server, server.latency, tts=tts)
    assert "speaking (de)" in await runner.run(parse_command("say de Hallo Welt"))
    await asyncio.sleep(0.1)
    assert tts.said == [("de", "Hallo Welt")]
    assert "speech stopped" in await runner.run(parse_command("voice stop"))
    await asyncio.sleep(0.1)
    assert body_audio.frames[-1].kind == Kind.SPEAKER_STOP
    assert "nothing is playing" in await runner.run(parse_command("voice stop"))
    assert "volume 35" in await runner.run(parse_command("volume 35"))
    await asyncio.sleep(0.05)
    assert (body_audio.frames[-1].kind, body_audio.frames[-1].payload) == (Kind.VOLUME, bytes([35]))


async def test_say_without_the_body(server):
    runner = CommandRunner(server, server.latency, tts=FakeTts())
    assert "not connected" in await runner.run(parse_command("say Hello"))
