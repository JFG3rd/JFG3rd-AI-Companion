"""The body's microphone on the Pi: recordings, levels, the console command."""

from __future__ import annotations

import io
import math
import wave
from array import array

import pytest

from companion.audio.listen import describe_recording, levels_dbfs, save_recording, wav_bytes
from companion.audio.stt import FRAME_S, EndpointConfig, Endpointer, frame_dbfs
from companion.cli import parse_command


def tone(amplitude: int, samples: int = 1600) -> bytes:
    return array("h", (round(amplitude * math.sin(i / 5)) for i in range(samples))).tobytes()


def test_wav_and_levels(tmp_path) -> None:
    pcm = tone(16384)
    with wave.open(io.BytesIO(wav_bytes(pcm))) as w:
        assert (w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()) == (1, 2, 16000, 1600)
    peak, rms = levels_dbfs(pcm)
    assert peak == pytest.approx(-6.0, abs=0.1)  # half of full scale
    assert rms == pytest.approx(-9.0, abs=0.3)  # a sine: 3 dB below its peak
    assert levels_dbfs(b"") == (-math.inf, -math.inf)
    path = save_recording(tmp_path / "rec", pcm)
    assert path.exists() and path.suffix == ".wav"
    text = describe_recording(0.1, pcm, 5, path)
    assert "peak -6 dBFS" in text and "0 missing" in text
    assert "privacy" in describe_recording(5, b"", 0, path)
    assert "very quiet" in describe_recording(0.1, tone(300), 5, path)


def frames(amplitude: int, seconds: float) -> list[bytes]:
    pcm = tone(amplitude, round(seconds / FRAME_S) * 320)
    return [pcm[i : i + 640] for i in range(0, len(pcm), 640)]


def test_frame_level() -> None:
    assert frame_dbfs(tone(16384, 320)) == pytest.approx(-9.0, abs=0.3)
    assert frame_dbfs(bytes(640)) == -120.0


def test_endpointer_finds_one_sentence() -> None:
    ep = Endpointer()
    room, voice = 30, 3000  # about -63 and -23 dBFS: 40 dB apart, like the unit
    for f in frames(room, 1.0) + frames(voice, 2.0) + frames(room, 1.5) + frames(voice, 1.0):
        ep.feed(f)
    assert ep.started and ep.done and not ep.cut
    # The sentence, a bit of the room before it (the first syllable) and 0.2 s of the pause after it;
    # the second burst came after the end and is not part of it.
    assert 2.2 <= ep.seconds <= 2.7
    assert ep.floor_db == pytest.approx(frame_dbfs(frames(room, 0.02)[0]), abs=1.0)


def test_endpointer_ignores_the_room_and_cuts_long_speech() -> None:
    quiet = Endpointer()
    for f in frames(30, 3.0) + frames(60, 1.0):  # the room gets a little louder: not speech
        quiet.feed(f)
    assert not quiet.started
    long = Endpointer(EndpointConfig(max_s=2.0))
    for f in frames(30, 0.5) + frames(3000, 5.0):
        long.feed(f)
    assert long.done and long.cut and long.seconds == pytest.approx(2.0, abs=0.05)


def test_listen_parsing() -> None:
    assert parse_command("listen").args == ("once",)
    assert parse_command("listen model small").args == ("model", "small")
    assert parse_command("listen record").args == ("record", 5.0)
    assert parse_command("listen record 12").args == ("record", 12.0)
    for bad in ("listen model huge", "listen record 0", "listen record 60", "listen now"):
        with pytest.raises(ValueError):
            parse_command(bad)
