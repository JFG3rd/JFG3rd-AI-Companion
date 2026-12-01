"""Radar calibration maths: following one person, fitting their walk, solving the mounting."""

from __future__ import annotations

import math
import random

import pytest

from companion.radar.calibration import (
    STUCK_FRAMES,
    CalibrationError,
    Follower,
    RadarCal,
    fit_line,
    solve_walk,
)

MOUNTING = RadarCal(x_sign=-1, aim_deg=8.0, offset_x_mm=40, offset_y_mm=-30, height_mm=250)


def walk(cal: RadarCal, distance_mm: float, toward_right: bool, noise_mm: float = 40, seed: int = 1):
    """What the radar reports while someone walks the line from one end to the other (5 frames a second)."""
    rng = random.Random(seed)
    xs = [800 - 1600 * i / 30 for i in range(31)]  # from the robot's right to its left
    if toward_right:
        xs.reverse()
    return [cal.sensor_of(x + rng.gauss(0, noise_mm), distance_mm + rng.gauss(0, noise_mm)) for x in xs]


def test_follower_keeps_to_the_person_and_ignores_a_stuck_ghost() -> None:
    ghost = (300.0, 900.0)  # a reflection that never moves
    person = [(-600.0 + 40 * i, 1000.0 + (i % 3)) for i in range(30)]
    f = Follower(person[0])
    for i, p in enumerate(person[1:], 1):
        targets = [ghost, p] if i % 2 else [p, ghost]
        assert f.push(targets) == p
    assert f.moved_mm() == pytest.approx(40 * 29, abs=3)
    # The ghost is never chosen, even when the person is gone and it is the only target.
    for _ in range(STUCK_FRAMES):
        f.push([ghost])
    assert f.push([ghost]) is None


def test_follower_keeps_a_person_standing_still_with_frozen_coordinates() -> None:
    # LD2450 firmware 2.14 repeats a still person's coordinates exactly, frame after frame.
    f = Follower((-220.0, 867.0))
    for _ in range(3 * STUCK_FRAMES):
        assert f.push([(-220.0, 867.0)]) == (-220.0, 867.0)
    assert f.push([(-180.0, 880.0)]) == (-180.0, 880.0)  # and walks off again


def test_follower_skips_a_target_too_far_away() -> None:
    f = Follower((0.0, 1000.0))
    assert f.push([(1200.0, 1000.0)]) is None  # someone else, across the room
    assert f.missed == 1
    assert f.push([(80.0, 1010.0)]) == (80.0, 1010.0)


def test_fit_line_ignores_outliers() -> None:
    path = [(-700 + 50 * i, 1000 + 0.2 * (-700 + 50 * i)) for i in range(29)]
    path[7] = (path[7][0], path[7][1] + 600)  # a jump to a reflection
    path[19] = (path[19][0] + 400, 300.0)
    line = fit_line(path)
    angle = math.degrees(math.atan2(line.direction[1], line.direction[0]))
    assert angle == pytest.approx(math.degrees(math.atan(0.2)), abs=0.5)
    assert len(line.inliers) == 27
    start, end = line.ends()
    assert start[0] < end[0]  # it points the way the person walked


@pytest.mark.parametrize(
    ("path", "why"),
    [
        ([(float(i), 1000.0) for i in range(5)], "too little"),
        ([(-200 + 20 * i, 1000.0) for i in range(20)], "only 38 cm"),
        ([(-700 + 50 * i, 1000.0 + (250 if i % 2 else -250)) for i in range(29)], "straight"),
    ],
)
def test_fit_line_refuses_a_bad_walk(path, why) -> None:
    with pytest.raises(CalibrationError, match=why):
        fit_line(path)


def test_solve_walk_recovers_sign_and_aim_and_keeps_the_typed_values() -> None:
    walks = [
        (fit_line(walk(MOUNTING, 1000, False)), False),
        (fit_line(walk(MOUNTING, 1000, True, seed=2)), True),
    ]
    base = RadarCal(offset_x_mm=40, offset_y_mm=-30, height_mm=250)
    result = solve_walk(walks, 1000, base)
    assert result.cal.x_sign == -1
    assert result.cal.aim_deg == pytest.approx(8.0, abs=1.5)
    assert (result.cal.offset_x_mm, result.cal.offset_y_mm, result.cal.height_mm) == (40, -30, 250)
    assert result.line_distance_mm == pytest.approx(1000, abs=60)
    assert result.seen_from_mm < -600 and result.seen_to_mm > 600
    assert not result.notes
    assert "walks agree" in result.describe()


def test_solve_walk_accepts_a_drifting_walk_and_says_so() -> None:
    # The second walk drifts 10 cm nearer over its length (as on the unit, 2026-12-01: 12° apart).
    drifting = RadarCal(x_sign=-1, aim_deg=8.0 - 11.0)
    walks = [
        (fit_line(walk(MOUNTING, 1000, False)), False),
        (fit_line(walk(drifting, 1000, True, seed=3)), True),
    ]
    result = solve_walk(walks, 1000, RadarCal())
    assert result.cal.x_sign == -1
    assert 8.0 - 11.0 < result.cal.aim_deg < 8.0  # one line through both: between the two
    assert any("differed by" in n for n in result.notes)


def test_solve_walk_notes_a_wrong_offset() -> None:
    walks = [(fit_line(walk(MOUNTING, 1000, False)), False)]
    result = solve_walk(walks, 1000, RadarCal(offset_y_mm=-500))  # the radar typed in 47 cm too far back
    assert result.notes and "came out" in result.notes[0]


def test_solve_walk_refuses_disagreeing_walks() -> None:
    other = RadarCal(x_sign=-1, aim_deg=-12.0)  # 20° from the first: too far apart
    walks = [(fit_line(walk(MOUNTING, 1000, False)), False), (fit_line(walk(other, 1000, True)), True)]
    with pytest.raises(CalibrationError, match="apart"):
        solve_walk(walks, 1000, RadarCal())
    # The same walk read the wrong way round: left and right disagree.
    same = fit_line(walk(MOUNTING, 1000, False))
    with pytest.raises(CalibrationError, match="left and right"):
        solve_walk([(same, False), (same, True)], 1000, RadarCal())


def test_sensor_of_inverts_apply() -> None:
    cal = RadarCal(-1, 11.0, 90, -40)
    for bx, by in ((0, 1500), (800, 2200), (-1200, 900)):
        assert cal.apply(*cal.sensor_of(bx, by)) == (pytest.approx(bx), pytest.approx(by))


def test_fields_and_state_round_trip() -> None:
    cal = RadarCal(-1, 7.26, -120, 30, 90)
    f = cal.fields()
    assert f == {"x_sign": -1, "aim_deg": 7.3, "offset_x_mm": -120, "offset_y_mm": 30, "height_mm": 90}
    back = RadarCal.from_state({**f, "calibrated": True})
    assert back is not None and back.x_sign == -1 and back.offset_x_mm == -120
    assert RadarCal.from_state(None) is None
    assert "flipped" in cal.describe()
