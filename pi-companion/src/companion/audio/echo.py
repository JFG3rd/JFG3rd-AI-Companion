"""The echo test (slice F, stage 0): how the robot hears its own voice.

The body's codec can put what its DAC plays on the second ADC slot (ES8311 REG44), sample-aligned with the
microphone: the reference for echo cancellation on the body. `listen echotest` plays a sentence while the
body sends both slots (`mic_ref` frames), and this module measures what decides the canceller's settings:
whether the reference carries the speech at all, the delay from reference to mic, how loud the echo is
against the room, whether the mic clips, and how much of the echo a linear filter can remove.
"""

from __future__ import annotations

import io
import math
import wave
from dataclasses import dataclass

import numpy as np

from companion.audio.frames import FRAME_SAMPLES, SAMPLE_RATE

ACTIVE_DBFS = -50.0  # a reference frame louder than this: the speaker plays
CLIP = 32000  # a mic sample at or beyond this counts as clipped
TAPS = 512  # the test filter: 32 ms of echo path after the delay
MAX_LAG_S = 0.25  # the echo is looked for this far after the reference (and 20 ms before)


def _db(x: float) -> float:
    return 20 * math.log10(x) if x > 0 else -math.inf


def split(stereo: bytes) -> tuple[np.ndarray, np.ndarray]:
    """Interleaved mic/ref 16-bit frames -> the mic and the reference as float arrays."""
    s = np.frombuffer(stereo[: len(stereo) // 4 * 4], dtype="<i2").astype(np.float64)
    return s[0::2], s[1::2]


def wav_channels(pcm: bytes, channels: int) -> bytes:
    """Interleaved 16-bit frames as a WAV with that many channels."""
    out = io.BytesIO()
    step = 2 * channels
    with wave.open(out, "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(2)
        w.setframerate(SAMPLE_RATE)
        w.writeframes(pcm[: len(pcm) // step * step])
    return out.getvalue()


def wav_stereo(stereo: bytes) -> bytes:
    """The test as a 2-channel WAV (left: mic, right: reference), to listen to."""
    return wav_channels(stereo, 2)


def _frame_rms(x: np.ndarray) -> np.ndarray:
    n = len(x) // FRAME_SAMPLES
    if n == 0:
        return np.zeros(0)
    f = x[: n * FRAME_SAMPLES].reshape(n, FRAME_SAMPLES)
    return np.sqrt(np.mean(f * f, axis=1))


def _delay(mic: np.ndarray, ref: np.ndarray) -> tuple[int, float]:
    """The lag (samples, mic after ref) with the strongest correlation, and how clear it is (0..1)."""
    n = len(mic) + len(ref)
    size = 1 << (n - 1).bit_length()
    corr = np.fft.irfft(np.fft.rfft(mic, size) * np.conj(np.fft.rfft(ref, size)), size)
    lo, hi = -int(0.02 * SAMPLE_RATE), int(MAX_LAG_S * SAMPLE_RATE)
    lags = np.r_[np.arange(0, hi + 1), np.arange(lo, 0)]
    vals = np.r_[corr[: hi + 1], corr[lo:]]
    i = int(np.argmax(np.abs(vals)))
    norm = math.sqrt(float(np.sum(mic * mic)) * float(np.sum(ref * ref)))
    return int(lags[i]), (abs(float(vals[i])) / norm if norm > 0 else 0.0)


def _linear_reduction(mic: np.ndarray, ref: np.ndarray, start: int, active: np.ndarray) -> float:
    """How far a linear filter (TAPS long, from `start` after the reference) brings the echo down (dB),
    fitted on the frames where the speaker plays: about what the canceller can reach at best."""
    rows = []
    for k, on in enumerate(active):
        if on:
            rows.extend(range(k * FRAME_SAMPLES, (k + 1) * FRAME_SAMPLES, 4))  # every 4th sample
    idx = np.array([i for i in rows if i - start - TAPS >= 0 and i - start < len(ref)], dtype=np.int64)
    if len(idx) < 4 * TAPS:
        return 0.0
    design = np.stack([ref[idx - start - t] for t in range(TAPS)], axis=1)
    target = mic[idx]
    coef, *_ = np.linalg.lstsq(design, target, rcond=None)
    rest = target - design @ coef
    e_in, e_out = float(np.sum(target * target)), float(np.sum(rest * rest))
    return 10 * math.log10(e_in / e_out) if e_out > 0 else 60.0


@dataclass
class EchoReport:
    seconds: float
    ref_ok: bool
    ref_dbfs: float  # the reference while the speaker plays (RMS)
    echo_dbfs: float  # the mic while the speaker plays (RMS)
    room_dbfs: float  # the mic while it is quiet (RMS)
    clipped_pct: float
    delay_ms: float
    delay_clarity: float
    linear_db: float  # what a linear canceller could take off (in-sample, an upper bound)
    volume: int | None = None

    def describe(self) -> str:
        if not self.ref_ok:
            return (
                f"echo test ({self.seconds:.1f} s): the reference slot stayed silent "
                f"({self.ref_dbfs:.0f} dBFS): the codec's dac2adc loopback does not work on this board"
            )
        vol = f" at volume {self.volume} %" if self.volume is not None else ""
        clip = f", the mic CLIPS {self.clipped_pct:.1f} % of the time" if self.clipped_pct >= 0.05 else ""
        return (
            f"echo test ({self.seconds:.1f} s{vol}): reference {self.ref_dbfs:.0f} dBFS; "
            f"the robot's own voice at the mic {self.echo_dbfs:.0f} dBFS, the room {self.room_dbfs:.0f} dBFS "
            f"({self.echo_dbfs - self.room_dbfs:.0f} dB above it){clip}; echo {self.delay_ms:.1f} ms after "
            f"the reference (clarity {self.delay_clarity:.2f}); a linear canceller could take off about "
            f"{self.linear_db:.0f} dB"
        )


def analyze(stereo: bytes, volume: int | None = None) -> EchoReport:
    mic, ref = split(stereo)
    seconds = len(mic) / SAMPLE_RATE
    ref_rms, mic_rms = _frame_rms(ref), _frame_rms(mic)
    active = np.array([_db(r / 32768) > ACTIVE_DBFS for r in ref_rms], dtype=bool)
    quiet = ~active
    ref_db = _db(float(np.sqrt(np.mean(ref_rms[active] ** 2))) / 32768) if active.any() else -math.inf
    echo_db = _db(float(np.sqrt(np.mean(mic_rms[active] ** 2))) / 32768) if active.any() else -math.inf
    room_db = _db(float(np.sqrt(np.mean(mic_rms[quiet] ** 2))) / 32768) if quiet.any() else -math.inf
    ref_ok = bool(active.sum() >= 10 and np.max(np.abs(ref)) > 1000)
    clipped = float(np.mean(np.abs(mic) >= CLIP) * 100) if len(mic) else 0.0
    delay, clarity, linear = 0, 0.0, 0.0
    if ref_ok:
        delay, clarity = _delay(mic, ref)
        linear = _linear_reduction(mic, ref, max(0, delay - 32), active)
    return EchoReport(
        seconds=seconds,
        ref_ok=ref_ok,
        ref_dbfs=ref_db,
        echo_dbfs=echo_db,
        room_dbfs=room_db,
        clipped_pct=clipped,
        delay_ms=delay * 1000 / SAMPLE_RATE,
        delay_clarity=clarity,
        linear_db=linear,
        volume=volume,
    )


def trace_levels(payload: bytes) -> list[tuple[float, float, float]]:
    """The barge-in trace: per 20 ms frame (raw mic, cleaned mic, reference) in dBFS."""
    v = np.frombuffer(payload[: len(payload) // 6 * 6], dtype="<i2").astype(np.float64) / 10
    return [(float(v[i]), float(v[i + 1]), float(v[i + 2])) for i in range(0, len(v), 3)]


def describe_trace(levels: list[tuple[float, float, float]]) -> str:
    """What the detector needs: how loud the robot's own voice stays after the canceller (the loudest
    300 ms stretch), against the raw echo."""
    a = np.array(levels)
    playing = a[:, 2] > ACTIVE_DBFS
    if playing.sum() < 20:
        return f"trace: {len(a) * 0.02:.1f} s, but the speaker hardly played"
    raw, clean = a[playing, 0], a[playing, 1]
    run = 15
    worst = (
        max(float(np.min(a[k : k + run, 1])) for k in range(0, len(a) - run + 1)) if len(a) >= run else -120.0
    )
    return (
        f"trace: {len(a) * 0.02:.1f} s; the robot's voice at the mic {np.percentile(raw, 50):.0f} dBFS "
        f"(loud parts {np.percentile(raw, 90):.0f}), after the canceller {np.percentile(clean, 50):.0f} "
        f"(loud parts {np.percentile(clean, 90):.0f}); the loudest 300 ms stretch stays above "
        f"{worst:.0f} dBFS"
    )
