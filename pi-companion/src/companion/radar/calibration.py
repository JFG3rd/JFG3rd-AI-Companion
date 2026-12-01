"""Radar mounting calibration: the maths, without I/O.

The head turns every LD2450 target from sensor into body coordinates
(+x = the robot's right, +y = ahead, origin under the head's yaw axis):

    body = R(aim) * (x_sign * x, y) + (offset_x, offset_y)

``aim_deg`` > 0 means the radar is turned toward the robot's left. The offsets
and the height are measured with a ruler and typed in: the LD2450's range error
(~15 cm) and the way its reflection point wanders over a body are larger than
they are. The guided routine (``cal_routine``) finds the other two from a
person walking slowly along a straight line on the floor, parallel to the
robot's face, first toward the robot's left, then back:

* ``Follower`` keeps to that one person, frame by frame, and ignores ghosts
  that never move (a real person always jitters a little),
* ``fit_line`` fits a straight line to the path, ignoring outliers,
* ``solve_walk``: the line's direction gives the sign and the aim; both walks
  must agree.

The radar tracks someone walking much better than someone standing still,
which is why it walks.
"""

from __future__ import annotations

import math
from collections.abc import Iterable, Sequence
from dataclasses import dataclass
from typing import Any

AIM_MAX_DEG = 30.0  # a larger aim means the walk went wrong (the protocol allows 45)
WALK_GATE_MM = 500  # the person moves less than this between two frames (5 a second); more = another target
STUCK_FRAMES = (
    10  # a target at exactly the same spot this many frames in a row: a ghost, unless it is the person
)
STILL_NEAR_MM = 150  # ... and it is the person if it sits where they were last seen
MIN_WALK_MM = 800  # the walk must cover this much of the line
MIN_WALK_POINTS = 10  # frames on the line
INLIER_MM = 150  # a frame this close to the line is on it (the LD2450 jitters ~10 cm)
MIN_INLIER_SHARE = 0.6  # of the frames: the rest are jumps to reflections
MAX_RMS_MM = 120  # a straight walk fits the line this well
AIM_AGREE_DEG = 15.0  # the walks must agree this well (a 10 cm drift over 80 cm is already 7°)
AIM_NOTE_DEG = 5.0  # more apart than this: the result says so
LINE_DEPTH_NOTE_MM = 250  # the line's distance from the head this far from the one typed in: say so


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


XY = tuple[float, float]


class Follower:
    """Keeps to one person through presence frames (raw targets), starting where they stand.

    Each frame, the target nearest the last position within ``WALK_GATE_MM`` (more
    after missed frames) is the person. Targets that sit at exactly the same
    coordinates for ``STUCK_FRAMES`` frames are ghosts and never chosen, unless
    they are where the person was last seen: LD2450 firmware 2.14 reports a person
    standing still with frozen coordinates too (older firmware jittered).
    """

    def __init__(self, start: XY) -> None:
        self.position: XY = start
        self.path: list[XY] = [start]
        self.missed = 0
        self._repeats: dict[XY, int] = {}

    def push(self, targets: Iterable[XY]) -> XY | None:
        """One frame; returns the person's position, or None if they were not seen in it."""
        targets = list(targets)
        repeats = {t: self._repeats.get(t, 0) + 1 for t in targets}
        self._repeats = repeats
        live = [
            t for t in targets if repeats[t] < STUCK_FRAMES or math.dist(t, self.position) <= STILL_NEAR_MM
        ]
        gate = WALK_GATE_MM * (1 + min(self.missed, 4))
        best = min(live, key=lambda t: math.dist(t, self.position), default=None)
        if best is None or math.dist(best, self.position) > gate:
            self.missed += 1
            return None
        self.missed = 0
        self.position = best
        self.path.append(best)
        return best

    def moved_mm(self) -> float:
        """How far the person is from where the walk started."""
        return math.dist(self.path[0], self.position)


@dataclass(frozen=True)
class Line:
    """A straight line through a walk (raw sensor coordinates)."""

    centre: XY
    direction: XY  # unit vector, in the walking direction
    inliers: tuple[XY, ...]
    rms_mm: float
    span_mm: float  # how much of the line the inliers cover

    def ends(self) -> tuple[XY, XY]:
        """Where the walk started and ended on the line."""
        cx, cy = self.centre
        ux, uy = self.direction
        ts = [(x - cx) * ux + (y - cy) * uy for x, y in self.inliers]
        lo, hi = min(ts), max(ts)
        return (cx + lo * ux, cy + lo * uy), (cx + hi * ux, cy + hi * uy)


def _principal(points: Sequence[XY]) -> tuple[XY, XY]:
    """Centre and unit direction of the best line through the points (least squares)."""
    n = len(points)
    cx = sum(p[0] for p in points) / n
    cy = sum(p[1] for p in points) / n
    sxx = sum((p[0] - cx) ** 2 for p in points)
    syy = sum((p[1] - cy) ** 2 for p in points)
    sxy = sum((p[0] - cx) * (p[1] - cy) for p in points)
    angle = 0.5 * math.atan2(2 * sxy, sxx - syy)
    return (cx, cy), (math.cos(angle), math.sin(angle))


def _distance_to_line(p: XY, centre: XY, direction: XY) -> float:
    return abs((p[0] - centre[0]) * direction[1] - (p[1] - centre[1]) * direction[0])


def fit_line(path: Sequence[XY]) -> Line:
    """The straight line a walk followed, robust to outliers (RANSAC over point pairs, then least squares).

    The direction points the way the person walked (first to last frame)."""
    if len(path) < MIN_WALK_POINTS:
        raise CalibrationError("the radar saw too little of the walk; walk slowly, only you in front of it")
    extent = max(math.dist(path[0], p) for p in path)
    if extent < MIN_WALK_MM:
        raise CalibrationError(
            f"the radar followed only {extent / 10:.0f} cm of the walk; walk the whole line, slowly"
        )
    stride = max(1, len(path) // 40)  # up to ~40 x 40 pairs: plenty, and quick
    candidates = path[::stride]
    best: list[XY] = []
    for i, a in enumerate(candidates):
        for b in candidates[i + 1 :]:
            length = math.dist(a, b)
            if length < MIN_WALK_MM / 2:
                continue
            direction = ((b[0] - a[0]) / length, (b[1] - a[1]) / length)
            inliers = [p for p in path if _distance_to_line(p, a, direction) <= INLIER_MM]
            if len(inliers) > len(best):
                best = inliers
    if len(best) < max(MIN_WALK_POINTS, MIN_INLIER_SHARE * len(path)):
        raise CalibrationError("the walk was not along a straight line; walk slowly and straight along it")
    centre, (ux, uy) = _principal(best)
    walked = (path[-1][0] - path[0][0], path[-1][1] - path[0][1])
    if ux * walked[0] + uy * walked[1] < 0:
        ux, uy = -ux, -uy
    rms = math.sqrt(sum(_distance_to_line(p, centre, (ux, uy)) ** 2 for p in best) / len(best))
    ts = [(p[0] - centre[0]) * ux + (p[1] - centre[1]) * uy for p in best]
    line = Line(centre, (ux, uy), tuple(best), rms, max(ts) - min(ts))
    if line.span_mm < MIN_WALK_MM:
        raise CalibrationError(
            f"the radar followed only {line.span_mm / 10:.0f} cm of the walk; walk the whole line, slowly"
        )
    if rms > MAX_RMS_MM:
        raise CalibrationError("the walk wandered off the line; walk slowly and straight along it")
    return line


def walk_aim(line: Line, toward_robot_right: bool) -> tuple[int, float]:
    """Sign and aim from one walk: its direction must come out along the robot's -x (or +x)."""
    ux, uy = line.direction
    dx, dy = (ux, uy) if toward_robot_right else (-ux, -uy)  # now pointing to the robot's right
    x_sign = 1 if dx >= 0 else -1
    return x_sign, -math.degrees(math.atan2(dy, x_sign * dx))


@dataclass(frozen=True)
class WalkResult:
    cal: RadarCal
    aims: tuple[float, ...]
    line_distance_mm: float  # the line's distance from the head, with the result
    seen_from_mm: float  # body x the walk covered: from (robot's left, negative) ...
    seen_to_mm: float  # ... to (robot's right)
    notes: tuple[str, ...]

    def describe(self) -> str:
        spread = max(self.aims) - min(self.aims)
        agree = f" (the walks agree within {spread:.1f}°)" if len(self.aims) > 1 else ""
        seen = f"Seen from {_side(self.seen_to_mm)} to {_side(self.seen_from_mm)}"
        return f"{self.cal.describe()}{agree}. {seen}" + "".join(f". {n}" for n in self.notes)

    def spoken(self) -> str:
        """The result in a sentence to say (the screen has the details)."""
        aim = self.cal.aim_deg
        turned = (
            "straight ahead"
            if abs(aim) < 1
            else f"turned {abs(aim):.0f} degrees to the robot's " + ("left" if aim >= 0 else "right")
        )
        flipped = " Left and right are flipped." if self.cal.x_sign != 1 else ""
        agree = ""
        if len(self.aims) > 1:
            agree = f" The walks agree within {max(self.aims) - min(self.aims):.0f} degrees."
        return f"The radar is {turned}.{flipped}{agree}"


def _side(x_mm: float) -> str:
    return f"{abs(x_mm) / 10:.0f} cm {'right' if x_mm >= 0 else 'left'}"


def solve_walk(walks: Sequence[tuple[Line, bool]], distance_mm: float, base: RadarCal) -> WalkResult:
    """The calibration from one or more walks (each: its line, and whether it went toward the robot's right).

    The offsets and the height come from ``base`` (typed in); only the sign and the aim are measured."""
    if not walks:
        raise CalibrationError("no walk measured")
    found = [walk_aim(line, right) for line, right in walks]
    signs = {s for s, _ in found}
    if len(signs) > 1:
        raise CalibrationError("the walks disagree about left and right; walk the whole line each time")
    aims = tuple(a for _, a in found)
    if max(aims) - min(aims) > AIM_AGREE_DEG:
        raise CalibrationError(
            f"the walks came out {max(aims) - min(aims):.0f}° apart; walk slowly and straight along the line"
        )
    # One line through every walk's points: a walk that drifted a little counts by its points, not as
    # a whole direction against the other one.
    x_sign = signs.pop()
    _, (ux, uy) = _principal([p for line, _ in walks for p in line.inliers])
    first, toward_right = walks[0]
    rx, ry = first.direction if toward_right else (-first.direction[0], -first.direction[1])
    if ux * rx + uy * ry < 0:  # point it to the robot's right, like the walks
        ux, uy = -ux, -uy
    aim = -math.degrees(math.atan2(uy, x_sign * ux))
    if abs(aim) > AIM_MAX_DEG:
        raise CalibrationError(
            f"the radar would be turned {abs(aim):.0f}°; is the line parallel to the robot's face?"
        )
    cal = RadarCal(x_sign, aim, base.offset_x_mm, base.offset_y_mm, base.height_mm)
    body = [cal.apply(x, y) for line, _ in walks for x, y in line.inliers]
    depth = sum(b[1] for b in body) / len(body)
    xs = [b[0] for b in body]
    notes = []
    if max(aims) - min(aims) > AIM_NOTE_DEG:
        notes.append(f"The walks differed by {max(aims) - min(aims):.0f}°; another run may be more exact")
    if abs(depth - distance_mm) > LINE_DEPTH_NOTE_MM:
        notes.append(
            f"The line came out {depth / 1000:.2f} m away, you said {distance_mm / 1000:.2f} m: "
            "check the radar's offset from the head"
        )
    return WalkResult(cal, aims, depth, min(xs), max(xs), tuple(notes))
