"""The echo test's analysis (slice F, stage 0) on made-up audio."""

from __future__ import annotations

import numpy as np

from companion.audio.echo import analyze, split, wav_stereo
from companion.audio.frames import Kind, decode, encode
from companion.cli import parse_command


def _stereo(mic: np.ndarray, ref: np.ndarray) -> bytes:
    out = np.empty(2 * len(mic), dtype="<i2")
    out[0::2] = np.clip(mic, -32768, 32767)
    out[1::2] = np.clip(ref, -32768, 32767)
    return out.tobytes()


def _speech_like(rng: np.random.Generator, n: int) -> np.ndarray:
    """Noise in bursts, like syllables, with silence before and after."""
    x = rng.normal(0, 3000, n)
    env = (np.sin(np.arange(n) / 16000 * 2 * np.pi * 3) > 0).astype(float)
    x *= env
    x[:16000] = 0  # a second of quiet first
    x[-12800:] = 0
    return x


def test_a_delayed_filtered_echo_is_found_and_mostly_removable() -> None:
    rng = np.random.default_rng(1)
    n = 16000 * 6
    ref = _speech_like(rng, n)
    delay = 48  # 3 ms
    path = np.array([0.0] * delay + [0.5, 0.3, -0.2, 0.1])  # speaker -> mic: delayed, coloured
    echo = np.convolve(ref, path)[:n]
    mic = echo + rng.normal(0, 30, n)  # a quiet room
    r = analyze(_stereo(mic, ref), volume=65)
    assert r.ref_ok
    assert abs(r.delay_ms - 3.0) < 0.2 and r.delay_clarity > 0.3
    assert r.linear_db > 25  # nearly all of a linear echo can go
    assert r.echo_dbfs > r.room_dbfs + 20 and r.clipped_pct == 0
    text = r.describe()
    assert "volume 65 %" in text and "3.0 ms" in text


def test_a_silent_reference_says_the_loopback_does_not_work() -> None:
    rng = np.random.default_rng(2)
    mic = rng.normal(0, 3000, 16000 * 3)
    r = analyze(_stereo(mic, np.zeros_like(mic)))
    assert not r.ref_ok and "does not work" in r.describe()


def test_clipping_is_counted() -> None:
    rng = np.random.default_rng(3)
    ref = _speech_like(rng, 16000 * 4)
    mic = np.clip(ref * 20, -32768, 32767)
    r = analyze(_stereo(mic, ref))
    assert r.clipped_pct > 1 and "CLIPS" in r.describe()


def test_frames_wav_and_parsing() -> None:
    mic, ref = split(_stereo(np.array([1.0, 2.0]), np.array([3.0, 4.0])))
    assert list(mic) == [1, 2] and list(ref) == [3, 4]
    assert wav_stereo(b"\0" * 8)[22] == 2  # two channels
    assert decode(encode(Kind.MIC_REF, 1, b"\0" * 1280)).kind is Kind.MIC_REF
    assert decode(encode(Kind.REF_TEST, 2, b"\1")).payload == b"\1"
    assert parse_command("listen echotest").args == ("echotest", "en")
    assert parse_command("listen echotest de").args == ("echotest", "de")
