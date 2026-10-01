"""Radar mounting calibration: the maths, without I/O.

The head turns every LD2450 target from sensor into body coordinates
(+x = the robot's right, +y = ahead, origin under the head's yaw axis):

    body = R(aim) * (x_sign * x, y) + (offset_x, offset_y)

``aim_deg`` > 0 means the radar is turned toward the robot's left. The guided
routine (``cal_routine``) captures where the radar sees one person standing at
known spots and ``solve`` works the values out:

* front: straight in front of the robot's face at a measured distance D,
* right and left: stepped sideways at the same distance D.

Right minus left (or right minus front) must point along the robot's +x, which
gives the sign and the aim; the front spot must end up at (0, D), which gives the
offset. Height can't be measured this way and is typed in.
"""

from __future__ import annotations

import math
import statistics
from dataclasses import dataclass
from typing import Any

AIM_MAX_DEG = 30.0  # a larger aim means the spots were wrong (the protocol allows 45)
OFFSET_MAX_MM = 500  # the radar sits on the body, close to the head
MIN_STEP_MM = 400  # the sideways step must be clearly visible
MAX_SPREAD_MM = 200  # a person sways and the LD2450 jitters ~10 cm; more = walking
MIN_SAMPLES = 5
MIN_SINGLE_SHARE = 0.6  # the person must be seen in at least this share of the samples
CLUSTER_RADIUS_MM = 300  # targets this close belong to the same spot
AMBIGUOUS_MM = 300  # a second spot this much less plausible is not a contender
MAX_DEPTH_ERROR_MM = 250  # left/right spots must come out near the front distance


class CalibrationError(ValueError):
    """A capture or a solve that can't be trusted; the text says what to do."""


@dataclass(frozen=True)
class RadarCal:
    x_sign: int = 1
    aim_deg: float = 0.0
    offset_x_mm: int = 0
    offset_y_mm: int = 0
    height_mm: int = 0

    def apply(self, x_mm: float, y_mm: float) -> tuple[float, float]:
        """Sensor -> body, the same as the head does."""
        a = math.radians(self.aim_deg)
        sx = self.x_sign * x_mm
        return (
            sx * math.cos(a) - y_mm * math.sin(a) + self.offset_x_mm,
            sx * math.sin(a) + y_mm * math.cos(a) + self.offset_y_mm,
        )

    def sensor_of(self, bx_mm: float, by_mm: float) -> tuple[float, float]:
        """Body -> sensor: where a radar mounted like this sees a body point (the simulator, tests)."""
        px, py = bx_mm - self.offset_x_mm, by_mm - self.offset_y_mm
        a = math.radians(self.aim_deg)
        sx = px * math.cos(a) + py * math.sin(a)
        return self.x_sign * sx, -px * math.sin(a) + py * math.cos(a)

    def fields(self) -> dict[str, Any]:
        """The radar_cal message fields."""
        return {
            "x_sign": self.x_sign,
            "aim_deg": round(self.aim_deg, 1),
            "offset_x_mm": int(self.offset_x_mm),
            "offset_y_mm": int(self.offset_y_mm),
            "height_mm": int(self.height_mm),
        }

    def describe(self) -> str:
        side = "right" if self.offset_x_mm >= 0 else "left"
        depth = "in front of" if self.offset_y_mm >= 0 else "behind"
        turned = "left" if self.aim_deg >= 0 else "right"
        return (
            f"left/right {'normal' if self.x_sign == 1 else 'flipped'}, "
            f"turned {abs(self.aim_deg):.1f}° to the robot's {turned}, "
            f"{abs(self.offset_x_mm) / 10:.0f} cm to the {side} and "
            f"{abs(self.offset_y_mm) / 10:.0f} cm {depth} the head, "
            f"{self.height_mm / 10:.0f} cm below the eyes"
        )

    @classmethod
    def from_state(cls, rc: dict[str, Any] | None) -> RadarCal | None:
        """The head's current values from its state message, or None if it doesn't report them."""
        if not isinstance(rc, dict):
            return None
        try:
            return cls(
                x_sign=-1 if int(rc.get("x_sign", 1)) < 0 else 1,
                aim_deg=float(rc.get("aim_deg", 0.0)),
                offset_x_mm=int(rc.get("offset_x_mm", 0)),
                offset_y_mm=int(rc.get("offset_y_mm", 0)),
                height_mm=int(rc.get("height_mm", 0)),
            )
        except (TypeError, ValueError):
            return None


@dataclass(frozen=True)
class Point:
    """Where the radar saw the person at one spot (raw sensor coordinates, median)."""

    x_mm: float
    y_mm: float
    spread_mm: float
    samples: int


@dataclass
class _Cluster:
    points: list[tuple[float, float]]
    samples: set[int]

    @property
    def centre(self) -> tuple[float, float]:
        return statistics.median(p[0] for p in self.points), statistics.median(p[1] for p in self.points)

    @property
    def range_mm(self) -> float:
        return math.hypot(*self.centre)


def _clusters(samples: list[list[tuple[float, float]]]) -> list[_Cluster]:
    """Group every target of every sample into spots (a person, a ghost, a piece of furniture)."""
    clusters: list[_Cluster] = []
    for i, targets in enumerate(samples):
        for x, y in targets:
            for c in clusters:
                cx, cy = c.centre
                if math.hypot(x - cx, y - cy) <= CLUSTER_RADIUS_MM:
                    c.points.append((x, y))
                    c.samples.add(i)
                    break
            else:
                clusters.append(_Cluster([(x, y)], {i}))
    return clusters


def describe_samples(samples: list[list[tuple[float, float]]]) -> str:
    """What the radar saw during a capture, for the log: each spot, how often, how far."""
    parts = []
    for c in sorted(_clusters(samples), key=lambda c: -len(c.samples)):
        x, y = c.centre
        parts.append(f"x={x:.0f} y={y:.0f} ({c.range_mm / 1000:.2f} m) in {len(c.samples)}/{len(samples)}")
    return "; ".join(parts) or "nothing"


def capture_point(
    samples: list[list[tuple[float, float]]],
    expect_range_mm: float | None = None,
    away_from: Point | None = None,
) -> Point:
    """Reduce ~2.5 s of presence samples (each: the raw targets seen) to where the person stands.

    The LD2450 also reports ghosts (reflections from walls, metal, furniture), so a
    second target does not mean a second person. The person is the spot seen in most
    samples that fits: about `expect_range_mm` from the radar and, for the side spots,
    clearly away from the front spot. Only two equally plausible spots are refused.
    """
    if len(samples) < MIN_SAMPLES:
        raise CalibrationError("the radar sent too few frames; is the head connected and the radar OK?")
    if not any(samples):
        raise CalibrationError("nobody seen; stand in front of the radar")
    steady = [c for c in _clusters(samples) if len(c.samples) >= MIN_SINGLE_SHARE * len(samples)]
    if away_from is not None:
        moved = [
            c
            for c in steady
            if math.hypot(c.centre[0] - away_from.x_mm, c.centre[1] - away_from.y_mm) >= MIN_STEP_MM / 2
        ]
        if steady and not moved:
            raise CalibrationError("you are still close to the front spot; step further to the side")
        steady = moved
    if not steady:
        raise CalibrationError("the radar kept losing you; stand still and face the robot")
    if len(steady) > 1:
        if expect_range_mm is None:
            raise CalibrationError("more than one person seen; only one person in front of the robot, please")
        steady.sort(key=lambda c: abs(c.range_mm - expect_range_mm))
        best, second = steady[0], steady[1]
        if abs(second.range_mm - expect_range_mm) - abs(best.range_mm - expect_range_mm) < AMBIGUOUS_MM:
            raise CalibrationError(
                f"two people (or reflections) at {best.range_mm / 1000:.1f} m and "
                f"{second.range_mm / 1000:.1f} m; only one person in front of the robot, please"
            )
    chosen = steady[0]
    mx, my = chosen.centre
    dists = sorted(math.hypot(x - mx, y - my) for x, y in chosen.points)
    spread = dists[min(len(dists) - 1, int(0.8 * len(dists)))]  # one jumpy frame doesn't count
    if spread > MAX_SPREAD_MM:
        raise CalibrationError(f"you moved ({spread / 10:.0f} cm); stand still while it measures")
    return Point(mx, my, spread, len(chosen.samples))


def solve(
    front: Point,
    right: Point,
    left: Point | None,
    distance_mm: float,
    height_mm: int = 0,
) -> RadarCal:
    """Work out the calibration from the three spots (left is optional)."""
    if not 300 <= distance_mm <= 4000:
        raise CalibrationError("the distance must be between 0.3 and 4 m")
    base = left if left is not None else front
    dx = right.x_mm - base.x_mm
    dy = right.y_mm - base.y_mm
    if math.hypot(dx, dy) < MIN_STEP_MM:
        raise CalibrationError("the sideways step was too small; step about 1 m to the side")
    x_sign = 1 if dx >= 0 else -1
    # Right minus left, after the sign, must point along +x: its angle is -aim.
    aim_deg = -math.degrees(math.atan2(dy, x_sign * dx))
    if abs(aim_deg) > AIM_MAX_DEG:
        raise CalibrationError(
            f"the radar would be turned {abs(aim_deg):.0f}°; step straight sideways at the same distance"
        )
    turned = RadarCal(x_sign=x_sign, aim_deg=aim_deg)
    fx, fy = turned.apply(front.x_mm, front.y_mm)
    offset_x = -fx
    offset_y = distance_mm - fy
    if abs(offset_x) > OFFSET_MAX_MM or abs(offset_y) > OFFSET_MAX_MM:
        raise CalibrationError(
            f"the radar would sit {offset_x / 10:.0f} cm / {offset_y / 10:.0f} cm from the head; "
            "check the distance and that you stood straight in front of the face"
        )
    cal = RadarCal(x_sign, aim_deg, round(offset_x), round(offset_y), int(height_mm))
    for spot, point in (("right", right), ("left", left)):
        if point is None:
            continue
        bx, by = cal.apply(point.x_mm, point.y_mm)
        if (spot == "right" and bx <= 0) or (spot == "left" and bx >= 0):
            raise CalibrationError(f"the {spot} spot came out on the wrong side; retry the steps")
        if abs(by - distance_mm) > MAX_DEPTH_ERROR_MM:
            raise CalibrationError(
                f"the {spot} spot was {abs(by - distance_mm) / 10:.0f} cm nearer or farther; "
                "keep the same distance when stepping sideways"
            )
    return cal
