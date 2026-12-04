"""The "where am I?" check (radar/where.py) and its voice command."""

from __future__ import annotations

import asyncio

from companion.audio.commands import CommandContext, Match, match_command, run_command
from companion.radar.target_state import TargetState
from companion.radar.where import describe
from companion.stackchan.protocol import Presence, Target


def _state(*targets: Target, calibrated: bool = True) -> TargetState:
    state = TargetState(clock=lambda: 0.0)
    state.update(Presence(len(targets), -1, False, targets, 0, calibrated=calibrated))
    return state


def test_one_person_calibrated_gives_head_distance_side_and_raw():
    t = Target(1, 150, 700, 0, 0, rx_mm=-80, ry_mm=1050)
    said = describe(_state(t))
    assert said.startswith("I see you 72 centimetres away, slightly to my right")
    assert "the radar itself measures 1.05 metres" in said


def test_centre_left_and_german():
    assert "straight in front of me" in describe(_state(Target(1, 50, 900, 0, 0, rx_mm=0, ry_mm=900)))
    said = describe(_state(Target(1, -500, 1000, 0, 0, rx_mm=0, ry_mm=1100)), "de")
    assert said.startswith("Ich sehe dich 1,12 Meter entfernt, 50 Zentimeter links von mir")


def test_two_people_nearest_first():
    far = Target(1, 0, 2000, 0, 0, rx_mm=0, ry_mm=2000)
    near = Target(2, 0, 600, 0, 0, rx_mm=0, ry_mm=600)
    said = describe(_state(far, near))
    assert said.startswith("I see two people. First, 60 centimetres away")
    assert said.index("60 centimetres") < said.index("2 metres")


def test_nobody_stale_and_uncalibrated():
    assert describe(_state()) == "I don't see anyone."
    assert describe(TargetState()) == "I'm not getting any radar data."
    said = describe(_state(Target(1, 0, 800, 0, 0), calibrated=False))
    assert said == "I see you 80 centimetres from the radar. The radar is not calibrated."


def test_voice_command():
    assert match_command("Where am I?") == Match("radar_where")
    assert match_command("Wie weit bin ich weg?") == Match("radar_where")
    ctx = CommandContext(radar_where=lambda lang: f"seen ({lang})")
    assert asyncio.run(run_command(Match("radar_where"), "de", ctx)) == "seen (de)"
    assert asyncio.run(run_command(Match("radar_where"), "en", CommandContext())) is None
