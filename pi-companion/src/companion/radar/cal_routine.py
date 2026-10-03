"""The guided radar calibration: prompts, captures, solve, save.

One person follows the prompts (on the body's touchscreen, the control panel or
the console): stand straight in front of the robot's face at a measured
distance, then step sideways to the robot's right and to its left at the same
distance. Each spot is measured for ~2.5 s from the head's `presence` messages
(raw sensor coordinates), then ``calibration.solve`` works out the mounting and
the result is saved on the head with `radar_cal`.

Every entry point ends in ``action()``: "next" (measure this spot / continue),
"skip" (the left spot), "retry", "cancel", "save". Measuring runs as a task, so
a tap on the body never blocks the device server.
"""

from __future__ import annotations

import asyncio
import contextlib
import logging
import math
import time
from dataclasses import dataclass, field
from typing import Any

from companion.radar.calibration import (
    CalibrationError,
    Point,
    RadarCal,
    capture_point,
    describe_samples,
    solve,
)
from companion.stackchan.protocol import MsgType, Role, prompt_card_fields, radar_cal_fields
from companion.stackchan.websocket import DeviceServer, NotConnectedError

log = logging.getLogger(__name__)

CARD_ID = "radar-cal"
MENU_CARD_ID = "body-menu"  # the body's own menu (a local prompt)
START_ACTION = "radar_cal_start"
DEFAULT_DISTANCE_MM = 1000  # fits a small room; the body's menu also offers 1.5 m
CAPTURE_S = 2.5
SETTLE_S = 5  # after Ready: time to walk from the body's screen (or the phone) to the spot
POLL_S = 0.05

_STEPS = ("front", "right", "left")
_STEP_TEXT = {
    "front": "Stand straight in front of the robot's face, {d} away (measure from the face to your chest). "
    "Only you in front of the robot. Then tap Ready and hold still.",
    "right": "Step about {s} to the robot's right (your left when you face it). Keep the same distance, "
    "{d}. Then tap Ready and hold still.",
    "left": "Now step to the robot's left (your right), about {s} from the middle, still {d} away. "
    "Tap Ready, or Skip if there is no room.",
}


def _metres(mm: float) -> str:
    return f"{mm / 1000:.1f} m"


def side_step_mm(distance_mm: float) -> float:
    """How far to step sideways: ~35° off the centre line, well inside the LD2450's ±60°, up to 1 m."""
    return min(1000.0, round(0.7 * distance_mm / 100) * 100)


def _cm(mm: float) -> str:
    return f"{mm / 1000:.1f} m" if mm >= 1000 else f"{mm / 10:.0f} cm"


@dataclass
class _Run:
    distance_mm: float
    height_mm: int
    step: str = "front"  # front right left review done failed cancelled
    busy: bool = False  # measuring
    text: str = ""
    actions: list[tuple[str, str]] = field(default_factory=list)
    points: dict[str, Point] = field(default_factory=dict)
    result: RadarCal | None = None
    error: str | None = None
    started: float = field(default_factory=time.monotonic)


class RadarCalRoutine:
    def __init__(
        self,
        server: DeviceServer,
        capture_s: float = CAPTURE_S,
        poll_s: float = POLL_S,
        settle_s: int = SETTLE_S,
    ) -> None:
        self._server = server
        self._capture_s = capture_s
        self._settle_s = settle_s
        self._poll_s = poll_s
        self._run: _Run | None = None
        self._task: asyncio.Task[None] | None = None
        self._lock = asyncio.Lock()

    # ------------------------------------------------------------------ status
    @property
    def active(self) -> bool:
        return self._run is not None and self._run.step not in ("done", "cancelled")

    def current(self) -> RadarCal | None:
        """The head's calibration as it last reported it (state message)."""
        return RadarCal.from_state(self._server.state.last_state.get("radar_cal"))

    def head_calibrated(self) -> bool:
        rc = self._server.state.last_state.get("radar_cal")
        return bool(isinstance(rc, dict) and rc.get("calibrated"))

    def status(self) -> dict[str, Any]:
        """JSON-ready, for the control panel."""
        run = self._run
        current = self.current()
        return {
            "active": self.active,
            "step": run.step if run else "idle",
            "step_no": _STEPS.index(run.step) + 1 if run and run.step in _STEPS else None,
            "busy": bool(run and run.busy),
            "text": run.text if run else "",
            "actions": [{"id": a, "label": label} for a, label in run.actions] if run else [],
            "distance_mm": run.distance_mm if run else DEFAULT_DISTANCE_MM,
            "points": {k: [round(p.x_mm), round(p.y_mm)] for k, p in run.points.items()} if run else {},
            "result": run.result.fields() if run and run.result else None,
            "result_text": run.result.describe() if run and run.result else None,
            "error": run.error if run else None,
            "current": current.fields() if current else None,
            "current_text": current.describe() if current else None,
            "calibrated": self.head_calibrated(),
        }

    def describe(self) -> str:
        """For the console."""
        s = self.status()
        lines = []
        if s["current"]:
            state = "calibrated" if s["calibrated"] else "not calibrated (defaults)"
            lines.append(f"head: {state}; {s['current_text']}")
        else:
            lines.append("head: no calibration reported (not connected, or older firmware)")
        if s["active"] or s["step"] in ("done", "cancelled"):
            lines.append(f"routine: {s['step']}{' (measuring)' if s['busy'] else ''}")
            if s["text"]:
                lines.append(s["text"])
            if s["actions"]:
                lines.append("next: " + ", ".join(f"radar cal {a['id']}" for a in s["actions"]))
        return "\n".join(lines)

    # ------------------------------------------------------------------ entry points
    async def start(self, distance_mm: float | None = None, height_mm: int | None = None) -> str:
        async with self._lock:
            if self._server.session(Role.HEAD) is None:
                return "the head is not connected"
            device = self._server.device(Role.HEAD)
            if device is not None and "radar_cal" not in device.caps:
                return "the head's firmware can't store a radar calibration yet; update the head"
            await self._stop_task()
            d = float(distance_mm) if distance_mm else DEFAULT_DISTANCE_MM
            if not 500 <= d <= 3000:
                return "the distance must be between 0.5 and 3 m"
            current = self.current()
            h = int(height_mm) if height_mm is not None else (current.height_mm if current else 0)
            self._run = _Run(distance_mm=d, height_mm=h)
            log.info("radar calibration started: distance %.0f mm, height %d mm", d, h)
            await self._prompt_step()
            return self._run.text

    async def action(self, name: str) -> str:
        async with self._lock:
            run = self._run
            if run is None or not self.active:
                return "no radar calibration running (radar cal start [DISTANCE_CM])"
            if run.busy and name != "cancel":
                return "measuring, hold still"
            allowed = {a for a, _ in run.actions}
            if name not in allowed:
                return f"'{name}' isn't possible now; try: {', '.join(sorted(allowed)) or 'cancel'}"
            match name:
                case "cancel":
                    await self._stop_task()
                    run.step = "cancelled"
                    run.actions = []
                    run.text = "Radar calibration cancelled; nothing changed."
                    await self._clear_card()
                    return run.text
                case "retry":
                    run.error = None
                    if run.step == "review":
                        run.points.clear()
                        run.result = None
                        run.step = "front"
                    await self._prompt_step()
                    return run.text
                case "skip":
                    return await self._solve()
                case "next":
                    if run.step in _STEPS:
                        run.busy = True
                        run.error = None
                        await self._prompt(
                            self._countdown_text(run.step, self._settle_s), [("cancel", "Cancel")]
                        )
                        self._task = asyncio.create_task(self._measure(run.step))
                        return run.text
                case "save":
                    return await self._save()
            return run.text

    def on_card_action(self, card_id: str, action: str) -> None:
        """Called by the device server when the body sends card_action."""
        if card_id == MENU_CARD_ID and action.startswith(START_ACTION):
            # "radar_cal_start" or "radar_cal_start_100": the distance in cm chosen on the body
            suffix = action.removeprefix(START_ACTION).lstrip("_")
            distance = float(suffix) * 10 if suffix.isdigit() else None
            asyncio.get_running_loop().create_task(self.start(distance))
        elif card_id == CARD_ID:
            asyncio.get_running_loop().create_task(self.action(action))

    async def reset(self) -> str:
        reply = await self._server.request(MsgType.RADAR_CAL, **radar_cal_fields(reset=True))
        return (
            "radar calibration reset to the defaults" if reply.get("ok") else f"refused: {reply.get('error')}"
        )

    async def set_values(self, **changes: Any) -> str:
        reply = await self._server.request(MsgType.RADAR_CAL, **radar_cal_fields(**changes))
        return "radar calibration saved on the head" if reply.get("ok") else f"refused: {reply.get('error')}"

    # ------------------------------------------------------------------ steps
    @staticmethod
    def _countdown_text(step: str, seconds: int) -> str:
        return f"Go to the {step} spot now. Measuring in {seconds} s; then hold still."

    async def _measure(self, step: str) -> None:
        run = self._run
        assert run is not None
        # Count down so the person can walk from the screen to the spot, then measure.
        for left in range(self._settle_s - 1, -1, -1):
            await asyncio.sleep(1.0)
            async with self._lock:
                text = (
                    self._countdown_text(step, left) if left else f"Measuring the {step} spot... hold still."
                )
                await self._prompt(text, [("cancel", "Cancel")])
        samples = await self._collect()
        log.info("radar calibration: %s spot, radar saw: %s", step, describe_samples(samples))
        # Where the person should be: about the chosen distance away (further for the
        # side spots), and for the side spots clearly away from the front spot.
        side = side_step_mm(run.distance_mm)
        expect = run.distance_mm if step == "front" else math.hypot(run.distance_mm, side)
        away = run.points.get("front") if step != "front" else None
        try:
            point = capture_point(samples, expect_range_mm=expect, away_from=away)
        except CalibrationError as exc:
            log.info("radar calibration: %s spot not measured: %s", step, exc)
            async with self._lock:
                run.busy = False
                run.error = str(exc)
                await self._prompt(f"{exc}.", [("retry", "Retry"), ("cancel", "Cancel")])
            return
        async with self._lock:
            run.busy = False
            run.points[step] = point
            log.info(
                "radar calibration: %s spot at x=%.0f y=%.0f (spread %.0f mm, %d frames)",
                step,
                point.x_mm,
                point.y_mm,
                point.spread_mm,
                point.samples,
            )
            if step == "left":
                await self._solve()
            else:
                run.step = _STEPS[_STEPS.index(step) + 1]
                await self._prompt_step()

    async def _collect(self) -> list[list[tuple[float, float]]]:
        """Raw targets of every presence update during the capture window."""
        radar = self._server.state.radar
        seen = radar.updates
        samples: list[list[tuple[float, float]]] = []
        deadline = time.monotonic() + self._capture_s
        while time.monotonic() < deadline:
            await asyncio.sleep(self._poll_s)
            if radar.updates != seen and radar.latest is not None:
                seen = radar.updates
                samples.append([tuple(map(float, t.raw)) for t in radar.latest.list])
        return samples

    async def _solve(self) -> str:
        run = self._run
        assert run is not None
        try:
            run.result = solve(
                run.points["front"],
                run.points["right"],
                run.points.get("left"),
                run.distance_mm,
                run.height_mm,
            )
        except (CalibrationError, KeyError) as exc:
            log.info("radar calibration: no result: %s", exc)
            run.step = "review"
            run.result = None
            run.error = str(exc)
            await self._prompt(
                f"That didn't work out: {exc}. Start again?", [("retry", "Again"), ("cancel", "Cancel")]
            )
            return run.text
        run.step = "review"
        run.error = None
        await self._prompt(
            f"Measured: {run.result.describe()}. Save it on the head?",
            [("save", "Save"), ("retry", "Again"), ("cancel", "Cancel")],
        )
        return run.text

    async def _save(self) -> str:
        run = self._run
        assert run is not None and run.result is not None
        try:
            reply = await self._server.request(MsgType.RADAR_CAL, **radar_cal_fields(**run.result.fields()))
        except (NotConnectedError, TimeoutError) as exc:
            run.error = f"not saved: {exc or 'no reply'}"
            await self._prompt(
                f"Could not save ({run.error}).", [("save", "Try again"), ("cancel", "Cancel")]
            )
            return run.text
        if not reply.get("ok"):
            run.error = f"the head refused it: {reply.get('error')}"
            await self._prompt(f"{run.error}.", [("retry", "Again"), ("cancel", "Cancel")])
            return run.text
        run.step = "done"
        run.actions = []
        run.text = f"Radar calibrated and saved: {run.result.describe()}."
        log.info("radar calibration saved: %s", run.result.fields())
        await self._show_done(run.text)
        return run.text

    # ------------------------------------------------------------------ prompts
    async def _prompt_step(self) -> None:
        run = self._run
        assert run is not None
        actions = [("next", "Ready"), ("cancel", "Cancel")]
        if run.step == "left":
            actions.insert(1, ("skip", "Skip"))
        text = _STEP_TEXT[run.step].format(d=_metres(run.distance_mm), s=_cm(side_step_mm(run.distance_mm)))
        await self._prompt(text, actions)

    async def _prompt(self, text: str, actions: list[tuple[str, str]]) -> None:
        run = self._run
        assert run is not None
        run.text = text
        run.actions = actions
        if self._server.session(Role.BODY) is None:
            return
        n = f" {_STEPS.index(run.step) + 1}/3" if run.step in _STEPS else ""
        fields = prompt_card_fields(CARD_ID, text[:480], actions, title=f"Radar calibration{n}")
        with contextlib.suppress(NotConnectedError, TimeoutError, ValueError):
            await self._server.send(MsgType.DISPLAY_SHOW, to=Role.BODY, **fields)

    async def _show_done(self, text: str) -> None:
        if self._server.session(Role.BODY) is None:
            return
        with contextlib.suppress(NotConnectedError, TimeoutError, ValueError):
            await self._server.send(
                MsgType.DISPLAY_SHOW,
                to=Role.BODY,
                card="text",
                id=CARD_ID,
                title="Radar calibrated",
                text=text[:480],
                ttl_s=10,
            )

    async def _clear_card(self) -> None:
        if self._server.session(Role.BODY) is None:
            return
        with contextlib.suppress(NotConnectedError, TimeoutError):
            await self._server.send(MsgType.DISPLAY_CLEAR, to=Role.BODY, id=CARD_ID)

    async def _stop_task(self) -> None:
        task, self._task = self._task, None
        if task and not task.done():
            task.cancel()
            with contextlib.suppress(asyncio.CancelledError):
                await task
        if self._run:
            self._run.busy = False
