"""A short chime before a timer, an alarm or a reminder speaks (2026-12-08): three soft bell tones made on
the Pi (16 kHz mono, like speech), no sound files."""

from __future__ import annotations

import math
from array import array
from functools import cache

from companion.audio.frames import SAMPLE_RATE

NOTES = ((880.0, 0.0), (1108.7, 0.22), (1318.5, 0.44))  # A5, C#6, E6: a major chord, one after another
LENGTH_S = 1.4
LEVEL = 0.32  # of full scale: clear, not startling (the body's volume still applies)


@cache
def chime(rate: int = SAMPLE_RATE) -> bytes:
    """The chime as 16-bit little-endian PCM."""
    n = int(LENGTH_S * rate)
    out = array("h", bytes(2 * n))
    for freq, start in NOTES:
        first = int(start * rate)
        for i in range(first, n):
            t = (i - first) / rate
            env = math.exp(-t * 4.0) * min(1.0, t / 0.004)  # a quick strike, a bell's decay
            # the tone and a quieter octave: rounder, like a bell
            v = math.sin(2 * math.pi * freq * t) + 0.3 * math.sin(4 * math.pi * freq * t) * math.exp(-t * 6)
            out[i] = max(-32767, min(32767, out[i] + int(v / 1.3 * env * LEVEL * 32767)))
    tail = int(0.15 * rate)  # fade the last bit to silence: no click
    for i in range(n - tail, n):
        out[i] = int(out[i] * (n - i) / tail)
    return out.tobytes()
