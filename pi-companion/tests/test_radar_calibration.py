"""Radar mounting calibration: synthetic mountings must be recovered from the three spots."""

from __future__ import annotations

import pytest

from companion.radar.calibration import CalibrationError, Point, RadarCal, capture_point, solve


def sensor_reading(cal: RadarCal, bx: float, by: float) -> tuple[float, float]:
    """Where a radar mounted as `cal` sees a person standing at body point (bx, by)."""
    return cal.sensor_of(bx, by)


def spots(cal: RadarCal, distance: float = 1500.0, step: float = 1000.0) -> tuple[Point, Point, Point]:
    def p(bx: float) -> Point:
        x, y = sensor_reading(cal, bx, distance)
        return Point(x, y, 20.0, 10)

    return p(0.0), p(step), p(-step)


@pytest.mark.parametrize(
    "mounting",
    [
        RadarCal(),
        RadarCal(x_sign=-1),
        RadarCal(aim_deg=10.0),
        RadarCal(offset_x_mm=-150, offset_y_mm=40),
        RadarCal(x_sign=-1, aim_deg=-12.0, offset_x_mm=180, offset_y_mm=-60),
    ],
)
def test_solve_recovers_the_mounting(mounting: RadarCal) -> None:
    front, right, left = spots(mounting)
    for use_left in (left, None):
        cal = solve(front, right, use_left, 1500.0, height_mm=120)
        assert cal.x_sign == mounting.x_sign
        assert cal.aim_deg == pytest.approx(mounting.aim_deg, abs=0.2)
        assert cal.offset_x_mm == pytest.approx(mounting.offset_x_mm, abs=3)
        assert cal.offset_y_mm == pytest.approx(mounting.offset_y_mm, abs=3)
        assert cal.height_mm == 120
        # and the front spot really lands at (0, D)
        bx, by = cal.apply(front.x_mm, front.y_mm)
        assert (bx, by) == (pytest.approx(0, abs=3), pytest.approx(1500, abs=3))


def test_solve_refuses_bad_spots() -> None:
    front, right, left = spots(RadarCal())
    with pytest.raises(CalibrationError, match="too small"):
        solve(front, Point(front.x_mm + 100, front.y_mm, 10, 10), None, 1500)
    with pytest.raises(CalibrationError, match="turned"):
        solve(front, Point(front.x_mm + 500, front.y_mm + 800, 10, 10), None, 1500)  # stepped diagonally
    with pytest.raises(CalibrationError, match="check the distance"):
        solve(front, right, left, 2600)  # distance typed wrong by more than 0.5 m
    with pytest.raises(CalibrationError, match="distance must be"):
        solve(front, right, left, 5000)
    # left spot at a different distance than right
    bad_left = Point(left.x_mm, left.y_mm - 600, 10, 10)
    with pytest.raises(CalibrationError, match=r"same distance|turned"):
        solve(front, right, bad_left, 1500)


def test_capture_point_median_and_refusals() -> None:
    samples = [[(100.0 + i, 1500.0 - i)] for i in range(10)]
    p = capture_point(samples)
    assert p.x_mm == pytest.approx(104.5)
    assert p.samples == 10
    with pytest.raises(CalibrationError, match="too few"):
        capture_point(samples[:3])
    with pytest.raises(CalibrationError, match="nobody"):
        capture_point([[] for _ in range(10)])
    with pytest.raises(CalibrationError, match="more than one"):
        capture_point([[(0.0, 1000.0), (500.0, 2000.0)]] * 8 + [[(0.0, 1000.0)]] * 2)
    with pytest.raises(CalibrationError, match="moved"):
        capture_point([[(i * 100.0, 1500.0)] for i in range(10)])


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
