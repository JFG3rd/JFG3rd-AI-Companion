"""Measure the head camera's field of view, and check the head's pitch degrees (2026-12-07).

Someone sits still in front of the head, face in the picture. The head turns by known steps (yaw left and
right, pitch up and down, each from where it is) and holds; at each pose the face's place in the picture is
read from a few frames stamped with that pose (`X-Head`). The face stays where it is in the room, so

    face yaw   = head yaw   + x_sign * atan(x * tan(hfov / 2))      (x: -1..1, image right +)
    face pitch = head pitch - atan(y * tan(vfov / 2))               (y: -1..1, image down +)

must come out the same at every pose: the field of view that makes it so is the camera's (the same pinhole
model as the head's EyeContact). Yaw degrees are known to be real (checked 2026-09-25), so the yaw steps
give the horizontal field of view; the sensor's 4:3 picture gives the vertical one from that, and the pitch
steps then show whether a commanded pitch degree is a real one: the scale that puts the face at one pitch
at every pose (`pitch_scale` 1.0: yes; 0.5: the head moves half as far as it is told).

The head first centres the face in the picture, then steps around that; it is taken over (`head`) for
the ~60 s and given back (`auto`) at the end.
"""

from __future__ import annotations

import asyncio
import contextlib
import logging
import math
import statistics
import time
from collections.abc import Awaitable, Callable
from dataclasses import dataclass, field
from typing import Any

from companion.stackchan.protocol import MsgType, Role, head_fields
from companion.vision.faces import parse_stamp, pick

log = logging.getLogger(__name__)

YAW_STEP = 12.0  # the outer yaw poses; the inner ones half of it
PITCH_STEP = 8.0
APPROACH_DEG = 4.0  # every pose is reached from this far below and to the left (the servos' play)
APPROACH_S = 1.0
GUESS_HFOV, GUESS_VFOV = 50.0, 38.0  # only to centre the face first
MIN_MID_PITCH = PITCH_STEP + 4.0 + 1.0  # room below the middle for the lowest pose and its approach
SETTLE_S = 2.0  # after a move: the head arrives and stops shaking
SAMPLE_S = 2.5  # then frames are read this long
MIN_SAMPLES = 2
ASPECT = 0.75  # the picture's height / width (640x480 sensor, 320x240 view)
STAMP_TOL_DEG = 0.6  # a frame counts for a pose when its stamp is this close to it


@dataclass
class Sample:
    yaw: float  # the commanded pose
    pitch: float
    x: float  # the face's centre, -1..1, median of the frames
    y: float
    n: int


@dataclass
class FovResult:
    hfov: float
    x_sign: int
    vfov_expected: float  # from the hfov and the picture's 4:3
    pitch_scale: float  # real degrees per commanded degree (1.0: right)
    yaw_spread: float  # how well the face's yaw agrees across the yaw poses (deg, std)
    pitch_spread: float
    samples: list[Sample] = field(default_factory=list)
    moved: float = 0.0  # how far the face moved in the picture between visits of the same pose (-1..1 units)

    def text(self) -> str:
        poses = "; ".join(
            f"({s.yaw:+.0f},{s.pitch:.0f}) x {s.x:+.3f} y {s.y:+.3f} n{s.n}" for s in self.samples
        )
        verdict = (
            "pitch degrees are real"
            if abs(self.pitch_scale - 1) <= 0.15
            else f"the head moves {self.pitch_scale:.2f} real degrees per commanded pitch degree"
        )
        still = " (too much: sit stiller and run it again)" if self.moved > 0.05 else ""
        return "\n".join(
            [
                f"field of view {self.hfov:.1f} x {self.vfov_expected:.1f} deg (x sign {self.x_sign:+d})",
                f"pitch: {verdict} (scale {self.pitch_scale:.2f})",
                f"agreement: yaw +/-{self.yaw_spread:.1f} deg, pitch +/-{self.pitch_spread:.1f} deg; "
                f"the face moved {self.moved:.3f} between visits of one pose{still}",
                f"poses: {poses}",
            ]
        )


def _angle(v: float, fov: float) -> float:
    return math.degrees(math.atan(v * math.tan(math.radians(fov / 2))))


def _spread(values: list[float]) -> float:
    return statistics.pstdev(values) if len(values) > 1 else 0.0


def fit_fov(pairs: list[tuple[float, float]], sign: int) -> tuple[float, float]:
    """The field of view (deg) that makes head angle + sign * atan(v * tan(fov/2)) the same for every
    (head angle, image offset) pair, and how far apart they stay (std, deg)."""
    best = (float("inf"), 60.0)
    fov = 20.0
    while fov <= 120.0:
        spread = _spread([a + sign * _angle(v, fov) for a, v in pairs])
        if spread < best[0]:
            best = (spread, fov)
        fov += 0.1
    return round(best[1], 1), best[0]


def solve(samples: list[Sample]) -> FovResult:
    """The field of view and the pitch scale from the samples (at least two yaws and two pitches)."""
    base_pitch = statistics.median(s.pitch for s in samples)
    base_yaw = statistics.median(s.yaw for s in samples)
    yaw_pairs = [(s.yaw, s.x) for s in samples if abs(s.pitch - base_pitch) < 0.5]
    pitch_pairs = [(s.pitch, s.y) for s in samples if abs(s.yaw - base_yaw) < 0.5]
    if len({a for a, _ in yaw_pairs}) < 2 or len({a for a, _ in pitch_pairs}) < 2:
        raise ValueError("not enough poses with a face")
    fits = [(*fit_fov(yaw_pairs, sign), sign) for sign in (1, -1)]
    hfov, yaw_spread, x_sign = min(fits, key=lambda f: f[1])
    vfov_expected = 2 * math.degrees(math.atan(ASPECT * math.tan(math.radians(hfov / 2))))
    # The pitch scale k (real degrees per commanded one) that puts the face at one pitch at every pose.
    base = statistics.median(a for a, _ in pitch_pairs)
    best = (float("inf"), 1.0)
    for i in range(20, 201):
        k = i / 100
        spread = _spread([base + k * (a - base) - _angle(v, vfov_expected) for a, v in pitch_pairs])
        if spread < best[0]:
            best = (spread, k)
    pitch_spread, scale = best
    moved = 0.0
    for i, a in enumerate(samples):
        for b in samples[i + 1 :]:
            if abs(a.yaw - b.yaw) < 0.1 and abs(a.pitch - b.pitch) < 0.1:
                moved = max(moved, abs(a.x - b.x), abs(a.y - b.y))
    return FovResult(
        hfov,
        x_sign,
        round(vfov_expected, 1),
        round(scale, 2),
        yaw_spread,
        pitch_spread,
        samples,
        round(moved, 3),
    )


class FovCalibration:
    """Runs the measurement once in the background; `status()` says how it goes and the last result."""

    def __init__(self, server: Any, relay: Any, detector: Any, privacy_off: Any = lambda: True) -> None:
        self._server = server
        self._privacy_off = privacy_off
        self._relay = relay
        self._detector = detector
        self._task: asyncio.Task[None] | None = None
        # Told the outcome when a run ends: (text, ok); the panel shows it on its Console (assistant.py).
        self.on_done: Callable[[str, bool], Awaitable[None]] | None = None
        self.state = "not run yet"
        self.result: FovResult | None = None

    def running(self) -> bool:
        return self._task is not None and not self._task.done()

    def start(self) -> str:
        if self.running():
            return f"already measuring: {self.state}"
        if self._detector is None:
            return "no face detector (tools/get_vision.sh)"
        if not self._privacy_off():
            return "privacy is on: the camera stays off"
        session = self._server.session(Role.HEAD)
        if session is None or not getattr(session, "trusted", False):
            return "the head is not connected (paired)"
        self.result = None
        self._task = asyncio.create_task(self._run())
        return (
            "measuring the camera's view: sit still, face the head, about 60 s; "
            "the outcome shows here when it is done (`vision fov` meanwhile: how it goes)"
        )

    def status(self) -> str:
        if self.result is not None and not self.running():
            return self.result.text()
        return self.state

    async def _run(self) -> None:
        ok = False
        try:
            self.result = await self._measure()
            self.state = "done"
            ok = True
            log.info("vision fov: %s", self.result.text())
        except Exception as exc:  # reported, never raised into the companion
            self.state = f"failed: {exc}"
            log.warning("vision fov failed: %s", exc)
        finally:
            with contextlib.suppress(Exception):
                await self._server.request(MsgType.AUTO)
        if self.on_done is not None:
            text = f"finished: {self.result.text()}" if ok and self.result else f"vision fov {self.state}"
            with contextlib.suppress(Exception):
                await self.on_done(text, ok)

    async def _measure(self) -> FovResult:
        st = getattr(self._server.state, "last_state", None) or {}
        head = st.get("head") or {}
        yaw0 = float(head.get("yaw_deg", 0.0) or 0.0)
        pitch0 = float(head.get("pitch_deg", 20.0) or 20.0)
        frames: asyncio.Queue[bytes] = asyncio.Queue(maxsize=4)

        async def got(frame: bytes) -> None:
            if frames.full():
                frames.get_nowait()
            frames.put_nowait(frame)

        async def ended(why: str) -> None:
            log.info("vision fov: the head's stream ended (%s)", why)

        async def look(yaw: float, pitch: float) -> list[tuple[float, float]]:
            """Go to the pose (reached from below and from the left: the servos' play then always sits
            on the same side; it had made one 10 deg turn look like 6 and the other like 14), hold, and
            read the face's place from the frames stamped with that pose."""
            approach = head_fields(yaw - APPROACH_DEG, pitch - APPROACH_DEG, 0.3)
            await self._server.request(MsgType.HEAD, **approach)
            await asyncio.sleep(APPROACH_S)
            await self._server.request(MsgType.HEAD, **head_fields(yaw, pitch, 0.15))
            await asyncio.sleep(SETTLE_S)
            while not frames.empty():
                frames.get_nowait()
            seen: list[tuple[float, float]] = []
            end = time.monotonic() + SAMPLE_S
            while (left := end - time.monotonic()) > 0:
                try:
                    frame = await asyncio.wait_for(frames.get(), left)
                except TimeoutError:
                    break
                stamp = _stamp(frame)
                if (
                    stamp is None
                    or abs(stamp[0] - yaw) > STAMP_TOL_DEG
                    or abs(stamp[1] - pitch) > STAMP_TOL_DEG
                ):
                    continue
                face = pick(await asyncio.to_thread(self._detector.detect, bytes(frame)))
                if face is not None:
                    seen.append((face.cx * 2 - 1, face.cy * 2 - 1))
            return seen

        viewer = self._relay.watch(got, ended)
        found: list[Sample] = []
        try:
            # First the face to the middle of the picture (twice: the field of view is still a guess); the
            # steps then keep it near the middle, where the lens bends least and no box is cut off.
            yaw_c, pitch_c = yaw0, max(pitch0, MIN_MID_PITCH)
            for i in range(2):
                self.state = f"finding the face ({i + 1} of 2)"
                seen = await look(yaw_c, pitch_c)
                if len(seen) < MIN_SAMPLES:
                    raise ValueError("no face seen (sit in front of the head, light on the face)")
                x = statistics.median(v for v, _ in seen)
                y = statistics.median(v for _, v in seen)
                yaw_c = round(yaw_c + _angle(x, GUESS_HFOV), 1)
                pitch_c = round(max(MIN_MID_PITCH, pitch_c - _angle(y, GUESS_VFOV)), 1)
            # Yaw at one pitch, then pitch at one yaw (the middle visited in both: a check that nobody moved).
            poses = [(yaw_c + k * YAW_STEP / 2, pitch_c) for k in (-2, -1, 0, 1, 2)]
            poses += [(yaw_c, pitch_c + k * PITCH_STEP) for k in (-1, 0, 1, 2)]
            for i, (yaw, pitch) in enumerate(poses, 1):
                self.state = f"pose {i} of {len(poses)}: yaw {yaw:+.0f}, pitch {pitch:.0f}"
                seen = await look(yaw, pitch)
                if len(seen) >= MIN_SAMPLES:
                    xs, ys = [v for v, _ in seen], [v for _, v in seen]
                    found.append(Sample(yaw, pitch, statistics.median(xs), statistics.median(ys), len(seen)))
        finally:
            await self._relay.leave(viewer)
        if not found:
            raise ValueError("no face seen (sit in front of the head, light on the face)")
        return solve(found)


def _stamp(frame: Any) -> tuple[float, float] | None:
    s = parse_stamp(getattr(frame, "head", None))
    return (s[0], s[1]) if s else None
