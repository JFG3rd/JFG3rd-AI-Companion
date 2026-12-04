"""The "where am I?" check: what the radar sees, said aloud (finishing M2 on the unit, 2026-12-04).

For checking the radar calibration without a screen: stand on a measured spot, ask, and compare. Each
person is given as the head sees them (calibrated: the distance from the head, the side) and as the radar
itself measures them (its raw distance), so a wrong ruler offset shows up as a difference between the two.
"""

from __future__ import annotations

import math

from companion.radar.target_state import TargetState
from companion.stackchan.protocol import Target

CENTRE_MM = 100  # this close to the centre line: straight ahead
SLIGHT_MM = 300  # up to this far to one side: "slightly"


def _length(mm: float, lang: str) -> str:
    if mm < 1000:
        cm = round(mm / 10)
        return f"{cm} Zentimeter" if lang == "de" else f"{cm} centimetres"
    m = f"{mm / 1000:.2f}".rstrip("0").rstrip(".")
    return f"{m.replace('.', ',')} Meter" if lang == "de" else f"{m} metres"


def _side(x_mm: float, lang: str) -> str:
    de = lang == "de"
    if abs(x_mm) < CENTRE_MM:
        return "direkt vor mir" if de else "straight in front of me"
    right = x_mm > 0
    if de:
        side = "rechts" if right else "links"
        how_far = "etwas" if abs(x_mm) <= SLIGHT_MM else _length(abs(x_mm), lang)
        return f"{how_far} {side} von mir"
    side = "right" if right else "left"
    if abs(x_mm) <= SLIGHT_MM:
        return f"slightly to my {side}"
    return f"{_length(abs(x_mm), lang)} to my {side}"


def _one(t: Target, calibrated: bool, lang: str) -> str:
    rx, ry = t.raw
    radar = math.hypot(rx, ry)
    if not calibrated:
        return (
            f"{_length(radar, lang)} vom Radar" if lang == "de" else f"{_length(radar, lang)} from the radar"
        )
    head = _length(t.distance_mm, lang)
    side = _side(t.x_mm, lang)
    if lang == "de":
        return f"{head} entfernt, {side}; das Radar selbst misst {_length(radar, lang)}"
    return f"{head} away, {side}; the radar itself measures {_length(radar, lang)}"


def describe(radar: TargetState, lang: str = "en") -> str:
    """What to say: the people the radar sees now, nearest first."""
    de = lang == "de"
    latest = radar.latest
    if radar.is_stale or latest is None:
        return "Ich bekomme keine Radardaten." if de else "I'm not getting any radar data."
    people = sorted(latest.list, key=lambda t: t.distance_mm)
    if not people:
        return "Ich sehe niemanden." if de else "I don't see anyone."
    parts = [_one(t, latest.calibrated, lang) for t in people]
    note = ""
    if not latest.calibrated:
        note = " Das Radar ist nicht kalibriert." if de else " The radar is not calibrated."
    if len(parts) == 1:
        return (f"Ich sehe dich {parts[0]}." if de else f"I see you {parts[0]}.") + note
    count = {2: ("zwei", "two"), 3: ("drei", "three")}.get(len(parts), (str(len(parts)),) * 2)
    if de:
        words = ("Erstens", "Zweitens", "Drittens")
        listed = " ".join(f"{word}: {p}." for word, p in zip(words, parts, strict=False))
        return f"Ich sehe {count[0]} Personen. {listed}{note}"
    listed = " ".join(f"{word}, {p}." for word, p in zip(("First", "Second", "Third"), parts, strict=False))
    return f"I see {count[1]} people. {listed}{note}"
