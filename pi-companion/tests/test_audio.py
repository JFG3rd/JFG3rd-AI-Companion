"""The body's audio link (Milestone 4): framing, the hub over a real WebSocket, say/volume."""

import asyncio
import contextlib
import math
import struct
import time

import pytest
from websockets.asyncio.client import connect

from companion.audio.frames import FRAME_BYTES, Kind, decode, encode
from companion.audio.hub import AudioHub
from companion.audio.tts import PiperTts, resample
from companion.audio.voices import CATALOGUE, VoiceChoice, VoiceSettings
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
        ("voice", Command("voice", ("show",))),
        ("voice list de", Command("voice", ("list", "de"))),
        ("voice use en ryan", Command("voice", ("use", "en", "en_US-ryan-medium", 0))),
        ("voice try de mls 12", Command("voice", ("try", "de", "de_DE-mls-medium", 12))),
        ("voice pitch en -10", Command("voice", ("pitch", "en", -10))),
        ("voice speed de 120", Command("voice", ("speed", "de", 120))),
    ],
)
def test_parse_voice_commands(line, expected):
    assert parse_command(line) == expected


@pytest.mark.parametrize(
    "line",
    [
        "say",
        "volume",
        "volume 101",
        "voice go",
        "voice use fr amy",
        "voice use en thorsten",  # a German voice
        "voice use en vctk 109",  # speakers 0..108
        "voice pitch en 40",
        "voice speed de 50",
        "voice reset",
    ],
)
def test_parse_voice_command_errors(line):
    with pytest.raises(CommandError):
        parse_command(line)


class FakeTts:
    """Half a second of 'speech' per sentence, made at once; every voice installed."""

    def __init__(self, settings: VoiceSettings | None = None) -> None:
        self.said: list[tuple[str, str, str]] = []
        self.settings = settings or VoiceSettings()

    def available(self, lang: str) -> bool:
        return lang in ("en", "de")

    def installed(self, voice_id: str) -> bool:
        return True

    async def speak(self, text: str, lang: str, choice: VoiceChoice | None = None):
        choice = choice or self.settings.choice[lang]
        self.said.append((lang, text, choice.voice))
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
    assert tts.said == [("de", "Hallo Welt", "de_DE-thorsten-medium")]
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


def test_voice_catalogue_is_consistent():
    assert len({v.id for v in CATALOGUE}) == len(CATALOGUE)
    assert {v.lang for v in CATALOGUE} == {"en", "de"}
    for v in CATALOGUE:
        assert v.kind in ("female", "male", "many", "")
        assert v.url_path.endswith(v.id) and v.url_path.startswith(f"{v.lang}/")
        assert (v.speakers > 1) == (v.kind == "many") or v.name == "thorsten_emotional"


def test_voice_settings_remembered_and_clamped(tmp_path):
    path = tmp_path / "voice.json"
    s = VoiceSettings(path)
    assert s.choice["en"].voice == "en_US-lessac-medium"
    s.update("en", voice="en_GB-vctk-medium", speaker=300, pitch=-60, speed=110)
    again = VoiceSettings(path)
    assert again.choice["en"].as_dict() == {
        "voice": "en_GB-vctk-medium",
        "speaker": 108,
        "pitch": -25,
        "speed": 110,
    }
    again.update("en", voice="en_US-ryan-medium")  # another voice starts at its first speaker
    assert again.choice["en"].speaker == 0
    # A broken file, or a voice in the wrong language, falls back to the defaults.
    path.write_text('{"en": {"voice": "de_DE-thorsten-medium"}, "de": "x"}')
    assert VoiceSettings(path).as_dict()["en"]["voice"] == "en_US-lessac-medium"
    path.write_text("not json")
    assert VoiceSettings(path).choice["de"].voice == "de_DE-thorsten-medium"


async def test_voice_commands(server, body_audio, tmp_path):
    tts = FakeTts(VoiceSettings(tmp_path / "voice.json"))
    runner = CommandRunner(server, server.latency, tts=tts)
    assert "ryan" in await runner.run(parse_command("voice use en ryan"))
    assert "pitch -10 %" in await runner.run(parse_command("voice pitch en -10"))
    assert "speaking (de)" in await runner.run(parse_command("voice try de kerstin"))
    await asyncio.sleep(0.05)
    assert tts.said[-1][2] == "de_DE-kerstin-low"
    assert tts.settings.choice["de"].voice == "de_DE-thorsten-medium"  # trying does not switch
    await runner.run(parse_command("say Hello"))
    await asyncio.sleep(0.05)
    assert tts.said[-1] == ("en", "Hello", "en_US-ryan-medium")
    listing = await runner.run(parse_command("voice list en"))
    assert "* en ryan" in listing and "thorsten" not in listing
    assert "lessac" in await runner.run(parse_command("voice reset en"))


def test_pitch_keeps_the_pace():
    np = pytest.importorskip("numpy")
    rate = 22050
    tone = (np.sin(2 * math.pi * 200 * np.arange(rate) / rate) * 8000).astype("<i2").tobytes()
    higher = np.frombuffer(resample(tone, rate * 1.2), dtype="<i2")
    # Played as if recorded at 1.2x the rate: 1/1.2 as long, 1.2x the pitch (Piper speaks 1.2x
    # slower to make up for it, see PiperTts._synthesize_sentence).
    assert abs(higher.size - 16000 / 1.2) <= 2
    crossings = np.count_nonzero(np.diff(np.signbit(higher[100:-100].astype(int))))
    assert crossings == pytest.approx(2 * 200 * (higher.size - 200) / 16000 * 1.2, rel=0.03)


def test_previews_never_unload_the_languages_voices(tmp_path, monkeypatch):
    import sys
    import types

    loaded = []

    class FakePiperVoice:
        @staticmethod
        def load(path):
            loaded.append(path)
            return object()

    monkeypatch.setitem(sys.modules, "piper", types.SimpleNamespace(PiperVoice=FakePiperVoice))
    for v in CATALOGUE:
        (tmp_path / f"{v.id}.onnx").write_bytes(b"x")
    tts = PiperTts(tmp_path, VoiceSettings())
    for v in (
        "en_US-lessac-medium",
        "de_DE-thorsten-medium",
        "en_US-ryan-medium",
        "en_US-joe-medium",
        "en_US-john-medium",
        "de_DE-kerstin-low",
        "en_US-amy-medium",
    ):
        tts._voice(v)
    kept = list(tts._voices)
    assert len(kept) == PiperTts.MAX_LOADED
    assert {"en_US-lessac-medium", "de_DE-thorsten-medium"} <= set(kept)
    assert kept[-1] == "en_US-amy-medium"


def test_every_look_names_real_voices():
    """The panel's looks (static/app.js) give each look a voice per language."""
    import re
    from pathlib import Path

    from companion.audio.voices import find

    js = (Path(__file__).parents[1] / "src/companion/web/static/app.js").read_text()
    named = re.findall(r'(en|de): \["([a-z_]+)", (\d+), (-?\d+), (\d+)\]', js)
    assert len(named) >= 26
    for lang, name, speaker, pitch, speed in named:
        voice = find(lang, name)
        assert voice is not None, f"{lang} {name}"
        assert int(speaker) < voice.speakers and -25 <= int(pitch) <= 25 and 70 <= int(speed) <= 140


def test_frame_level_follows_loudness():
    pytest.importorskip("numpy")
    from companion.audio.lipsync import frame_level

    def tone(amp):
        return struct.pack("<320h", *(int(amp * math.sin(i / 3)) for i in range(320)))

    assert frame_level(b"\x00\x00" * 320) == 0.0
    assert frame_level(tone(200)) == 0.0  # -47 dB: closed
    assert 0.2 < frame_level(tone(2000)) < 0.6  # -27 dB: part open
    assert frame_level(tone(20000)) == 1.0  # loud: wide open
    assert frame_level(b"") == 0.0


async def test_mouth_track_sends_on_time_and_closes():
    pytest.importorskip("numpy")
    from companion.audio.lipsync import MouthTrack

    sent: list[tuple[float, float]] = []
    t0 = time.monotonic()

    async def send(level):
        sent.append((time.monotonic() - t0, level))

    track = MouthTrack(send)
    loud = struct.pack("<320h", *(int(20000 * math.sin(i / 3)) for i in range(320)))
    for i in range(10):  # 200 ms of loud speech, played from 100 ms on
        track.add(loud, t0 + 0.1 + i * 0.02)
    await track.finish()
    assert sent[0][1] == 1.0 and sent[0][0] >= 0.09  # not before the body plays it
    assert sent[-1][1] == 0.0  # closed at the end
    assert len(sent) == 2  # the level does not change in between: sent once


async def test_speech_cues_come_at_each_phrase_and_stop():
    """Slice E: the head hears `speech` start / phrase / stop as the body plays each sentence."""
    pytest.importorskip("numpy")
    from companion.audio.lipsync import MouthTrack

    cues: list[tuple[float, str]] = []
    t0 = time.monotonic()

    async def send(level):
        pass

    async def cue(state):
        cues.append((time.monotonic() - t0, state))

    track = MouthTrack(send, cue)
    frame = struct.pack("<320h", *(int(9000 * math.sin(i / 3)) for i in range(320)))
    track.phrase()
    for i in range(5):  # the first sentence from 100 ms on
        track.add(frame, t0 + 0.1 + i * 0.02)
    track.phrase()
    for i in range(5):  # the second from 300 ms on
        track.add(frame, t0 + 0.3 + i * 0.02)
    await track.finish()
    assert [c[1] for c in cues] == ["start", "phrase", "stop"]
    assert cues[0][0] >= 0.09 and cues[1][0] >= 0.29  # not before the body plays them

    stopped = MouthTrack(send, cue)  # a tap stops it mid-sentence: stop at once
    cues.clear()
    stopped.phrase()
    stopped.add(frame, time.monotonic())
    await asyncio.sleep(0.05)
    await stopped.stop()
    assert [c[1] for c in cues] == ["start", "stop"]


async def test_say_moves_the_heads_mouth(server, fake, body_audio):
    pytest.importorskip("numpy")
    tts = FakeTts()

    async def loud_then_quiet(text, lang, choice=None):
        yield struct.pack("<8000h", *(int(15000 * math.sin(i / 3)) for i in range(8000)))
        yield b"\x00\x00" * 8000

    tts.speak = loud_then_quiet
    runner = CommandRunner(server, server.latency, tts=tts)
    await runner.run(parse_command("say Hello"))
    await asyncio.sleep(1.6)
    levels = [m["open"] for m in fake.fake.received if m.get("type") == "mouth"]
    assert levels and max(levels) > 0.8
    assert levels[-1] == 0.0


async def test_mic_messages_with_several_frames_are_split(server):
    """The body sends 60 ms of microphone at once (2026-12-04); listeners get 20 ms frames."""
    server.audio = AudioHub(lead_s=0.2)
    got: list[bytes] = []
    server.audio.on_mic = got.append
    async with connect(f"ws://127.0.0.1:{server.port}/audio") as ws:
        await ws.send(encode(Kind.HELLO, 0, b"body-test"))
        await ws.send(encode(Kind.MIC_PCM, 1, bytes(range(256)) * 7 + bytes(128)))  # 1920 bytes
        await ws.send(encode(Kind.MIC_PCM, 2, b"\x01\x00" * (FRAME_BYTES // 2)))  # an old body's 20 ms
        for _ in range(50):
            if len(got) >= 4:
                break
            await asyncio.sleep(0.02)
    assert [len(g) for g in got] == [FRAME_BYTES] * 4


async def test_a_barge_in_is_reported_and_its_first_words_kept(server):
    """Slice F: the body says someone talks over the robot, then sends the cleaned pre-roll; the hub
    reports it, a recorder started afterwards still gets those first words, and the body learns the
    barge-in setting as it connects."""
    from companion.audio.listen import MicRecorder

    hub = server.audio = AudioHub(lead_s=0.2)
    hub.barge_mode = (True, 12)
    barged: list[float] = []
    hub.on_barge = lambda: barged.append(hub.barge_at)
    rec = MicRecorder(hub)
    async with connect(f"ws://127.0.0.1:{server.port}/audio") as ws:
        await ws.send(encode(Kind.HELLO, 0, b"body-test"))
        mode = decode(await asyncio.wait_for(ws.recv(), 2))
        assert mode.kind is Kind.BARGE_MODE and mode.payload == bytes([1, 12])
        await ws.send(encode(Kind.MIC_PCM, 1, b"\x00\x00" * (FRAME_BYTES // 2)))  # before: not wanted
        await asyncio.sleep(0.05)
        await ws.send(encode(Kind.BARGE_IN, 2))
        await ws.send(encode(Kind.MIC_PCM, 5, b"\x10\x00" * (FRAME_BYTES // 2)))  # pre-roll: quiet, then...
        loud = (b"\x00\x40\x00\xc0" * (FRAME_BYTES // 4)) * 3  # 60 ms of a loud voice
        await ws.send(encode(Kind.MIC_PCM, 3, loud))
        await ws.send(encode(Kind.MIC_PCM, 4, loud))
        for _ in range(50):
            if barged and len(rec._recent) >= 8:
                break
            await asyncio.sleep(0.02)
        assert len(barged) == 1
        listening = asyncio.create_task(rec.utterance(wait_s=0.3, since=barged[0]))
        await asyncio.sleep(0.1)
        ep = rec._endpointer
        assert ep is not None and ep.started and len(ep._speech) == 7  # the pre-roll counted
        assert ep.floor_db < -60  # the room's level: the quiet start, not the voice
        listening.cancel()
        with contextlib.suppress(asyncio.CancelledError, Exception):
            await listening
        await hub.set_barge_mode(False, 10)
        for _ in range(10):
            f = decode(await asyncio.wait_for(ws.recv(), 2))
            if f.kind is Kind.BARGE_MODE:
                break
        assert f.payload == bytes([0, 10])


def test_mute_and_privacy_commands_parse() -> None:
    """The panel's menu: mute on/off; privacy only on (the red key on the body switches it off)."""
    from companion.cli import CommandError, parse_command

    assert parse_command("mute on").args == (True,) and parse_command("mute off").args == (False,)
    assert parse_command("privacy on").name == "privacy"
    with pytest.raises(CommandError):
        parse_command("privacy off")
    assert decode(encode(Kind.MUTE, 1, b"\1")).kind is Kind.MUTE
