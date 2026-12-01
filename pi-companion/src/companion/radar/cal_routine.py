"""The guided radar calibration: walk a line, fit it, save.

One person walks slowly along a straight line on the floor, parallel to the
robot's face at a measured distance: first from their left end to their right
(toward the robot's left), then back. The robot follows them in the head's
`presence` messages (raw sensor coordinates), fits a line to each walk and
works out the radar's left/right sign and how it is turned
(``calibration.solve_walk``); the offsets and the height are typed in (a ruler
beats the radar there). The result is saved on the head with `radar_cal`.

Nothing has to be tapped away from the robot: after Start it waits until it sees
the person standing still at the start of the line, says "walk", and notices by
itself when they stop at the other end. The prompts appear on the body's
touchscreen beside a live radar plot (with the path and the fitted line, sent as
`radar_view`), in the control panel and in the console, and are spoken.

Every entry point ends in ``action()``: "go" (start walking), "retry", "save",
"cancel". The walks run as a task, so a tap on the body never blocks the device
server.
"""

from __future__ import annotations

import asyncio
import contextlib
import logging
import math
import time
from collections.abc import Awaitable, Callable
from dataclasses import dataclass, field
from typing import Any

from companion.radar.calibration import (
    MIN_WALK_MM,
    XY,
    CalibrationError,
    Follower,
    Line,
    RadarCal,
    WalkResult,
    fit_line,
    solve_walk,
)
from companion.stackchan.protocol import MsgType, Role, prompt_card_fields, radar_cal_fields
from companion.stackchan.websocket import DeviceServer, NotConnectedError

log = logging.getLogger(__name__)

CARD_ID = "radar-cal"
MENU_CARD_ID = "body-menu"  # the body's own menu
START_ACTION = "radar_cal_start"
DEFAULT_DISTANCE_MM = 1000  # fits a small room; the body's menu also offers 1.5 m
POLL_S = 0.05
START_DELAY_S = 3.0  # after Start: time to leave the screen before the robot looks for you
STILL_S = 1.5  # standing still this long: at the start, and at the end of a walk
STILL_MM = 150  # "still": every position of the last STILL_S within this of the latest
START_OFF_CENTRE_MM = 250  # the start of the first walk is at least this far to the side (raw x)
FIND_TIMEOUT_S = 60.0  # waiting for the person at the start of the line
WALK_TIMEOUT_S = 30.0  # one walk
LOST_S = 3.0  # not seen this long during a walk: the walk ends there
VIEW_S = 0.5  # radar_view to the body this often while walking
VIEW_PATH_MAX = 24  # points in radar_view (the protocol's limit)

_TITLE = "Radar calibration"


def _said(mm: float) -> str:
    """A distance as it is spoken: "70 centimeters", "1 meter", "1.5 meters"."""
    if mm < 1000:
        return f"{mm / 10:.0f} centimeters"
    m = f"{mm / 1000:.1f}".removesuffix(".0")
    return f"{m} meter" + ("" if m == "1" else "s")


def _cm(mm: float) -> str:
    return f"{mm / 1000:.1f} m" if mm >= 1000 else f"{mm / 10:.0f} cm"


def side_mm(distance_mm: float) -> float:
    """How far the line reaches to each side: as far as it is away (45°, inside the ±60° view), max 1 m."""
    return min(1000.0, max(500.0, round(distance_mm / 100) * 100))


def _thin(points: list[XY], n: int) -> list[XY]:
    """At most n points, evenly spread, the last one included."""
    if len(points) <= n:
        return points
    step = (len(points) - 1) / (n - 1)
    return [points[round(i * step)] for i in range(n)]


def _ints(p: XY) -> list[int]:
    return [round(p[0]), max(0, round(p[1]))]


@dataclass
class _Run:
    distance_mm: float
    base: RadarCal  # the typed-in offsets and height
    step: str = "ready"  # ready find walk1 walk2 review done cancelled
    busy: bool = False  # finding or walking
    text: str = ""
    actions: list[tuple[str, str]] = field(default_factory=list)
    walks: list[tuple[Line, bool]] = field(default_factory=list)
    path: list[XY] = field(default_factory=list)  # the walk being recorded
    you: XY | None = None
    line: Line | None = None  # the last walk's fitted line
    result: WalkResult | None = None
    error: str | None = None
    started: float = field(default_factory=time.monotonic)


class RadarCalRoutine:
    def __init__(
        self,
        server: DeviceServer,
        poll_s: float = POLL_S,
        start_delay_s: float = START_DELAY_S,
        still_s: float = STILL_S,
        find_timeout_s: float = FIND_TIMEOUT_S,
        walk_timeout_s: float = WALK_TIMEOUT_S,
    ) -> None:
        self._server = server
        self._poll_s = poll_s
        self._start_delay_s = start_delay_s
        self._still_s = still_s
        self._find_timeout_s = find_timeout_s
        self._walk_timeout_s = walk_timeout_s
        self._run: _Run | None = None
        self._task: asyncio.Task[None] | None = None
        self._lock = asyncio.Lock()
        # Speaks a prompt on the body (set by the assistant); None = silent.
        self.say: Callable[[str], Awaitable[Any]] | None = None
        # Listens for the answer to a question (voice commands, set by the assistant): called with a
        # function that says whether the question is still open.
        self.ask: Callable[[Callable[[], bool]], Any] | None = None
        self._prompt_no = 0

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
        """JSON-ready, for the control panel (path, you and line in raw sensor coordinates)."""
        run = self._run
        current = self.current()
        line = run.line if run else None
        return {
            "active": self.active,
            "step": run.step if run else "idle",
            "busy": bool(run and run.busy),
            "text": run.text if run else "",
            "actions": [{"id": a, "label": label} for a, label in run.actions] if run else [],
            "distance_mm": run.distance_mm if run else DEFAULT_DISTANCE_MM,
            "path": [_ints(p) for p in _thin(run.path, 60)] if run else [],
            "you": _ints(run.you) if run and run.you else None,
            "line": [_ints(p) for p in line.ends()] if line else None,
            "result": run.result.cal.fields() if run and run.result else None,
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
            lines.append(f"routine: {s['step']}{' (running)' if s['busy'] else ''}")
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
            base = self.current() or RadarCal()
            if height_mm is not None:
                base = RadarCal(base.x_sign, base.aim_deg, base.offset_x_mm, base.offset_y_mm, int(height_mm))
            self._run = _Run(distance_mm=d, base=base)
            log.info("radar calibration started: line %.0f mm away; %s", d, base.describe())
            await self._prompt_ready()
            return self._run.text

    async def action(self, name: str) -> str:
        async with self._lock:
            run = self._run
            if run is None or not self.active:
                return "no radar calibration running (radar cal start [DISTANCE_CM])"
            name = "go" if name == "next" else name  # "next": older cards and habits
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
                    await self._stop_task()
                    run.walks.clear()
                    run.path, run.you, run.line, run.result, run.error = [], None, None, None, None
                    await self._prompt_ready()
                    return run.text
                case "go":
                    run.busy = True
                    run.error = None
                    self._task = asyncio.create_task(self._walks())
                    return "started: go to the start of the line"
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

    # ------------------------------------------------------------------ the walks
    async def _walks(self) -> None:
        run = self._run
        assert run is not None
        try:
            async with self._lock:
                run.step = "find"
                await self._prompt(
                    "Go to the end of the line on your left (the robot's right) and stand still there, "
                    "facing the robot.",
                    [("cancel", "Cancel")],
                    speak=True,
                )
            await asyncio.sleep(self._start_delay_s)  # standing at the screen doesn't count
            start = await self._find_still()
            if start is None:
                await self._fail(
                    "I didn't see you standing still at the end of the line. Check on the radar view that "
                    "only you are in front of the robot"
                )
                return
            for walk_no, toward_right in ((1, False), (2, True)):
                async with self._lock:
                    run.step = f"walk{walk_no}"
                    run.path, run.you = [start], start
                    text = (
                        "Now walk slowly along the line to the other end, then stand still."
                        if walk_no == 1
                        else "Good. Now walk slowly back to where you started, then stand still."
                    )
                    await self._prompt(text, [("cancel", "Cancel")], speak=True)
                follower = await self._record(start)
                log.info(
                    "radar calibration: walk %d, %d frames from x=%.0f y=%.0f to x=%.0f y=%.0f",
                    walk_no,
                    len(follower.path),
                    *follower.path[0],
                    *follower.position,
                )
                try:
                    line = fit_line(follower.path)
                except CalibrationError as exc:
                    await self._fail(str(exc))
                    return
                log.info(
                    "radar calibration: walk %d: %.0f mm, direction (%.3f, %.3f), %.0f mm rms, %d frames",
                    walk_no,
                    line.span_mm,
                    *line.direction,
                    line.rms_mm,
                    len(line.inliers),
                )
                async with self._lock:
                    run.walks.append((line, toward_right))
                    run.line = line
                    await self._send_view()
                start = follower.position
            async with self._lock:
                await self._solve()
        except asyncio.CancelledError:
            raise
        except Exception:
            log.exception("radar calibration failed")
            await self._fail("something went wrong; see the companion log")

    async def _frames(self):
        """Raw targets of every new presence update, as (time, targets)."""
        radar = self._server.state.radar
        seen = radar.updates
        while True:
            await asyncio.sleep(self._poll_s)
            if radar.updates != seen and radar.latest is not None:
                seen = radar.updates
                yield time.monotonic(), [tuple(map(float, t.raw)) for t in radar.latest.list]

    def _plausible(self, p: XY) -> bool:
        """Where the start of the line can be: not at the robot's screen, not across the room, and
        clearly to one side. Left and right come from the direction of the first walk, so a pause in
        the middle must not count as its start (it did on the unit, 2026-12-01, and flipped the sign)."""
        run = self._run
        assert run is not None
        reach = math.hypot(run.distance_mm, 1500) + 500
        off_centre = abs(p[0]) >= max(START_OFF_CENTRE_MM, 0.35 * run.distance_mm)
        return 0.6 * run.distance_mm <= math.hypot(*p) <= reach and off_centre

    async def _find_still(self) -> XY | None:
        """Wait until one person stands still where the line can be; their position, or None (timeout)."""
        run = self._run
        assert run is not None
        history: list[tuple[float, list[XY]]] = []
        deadline = time.monotonic() + self._find_timeout_s
        async for now, targets in self._frames():
            if now > deadline:
                return None
            history = [h for h in history if now - h[0] <= 2 * self._still_s] + [(now, targets)]
            run.you = None
            window = [h for h in history if now - h[0] <= self._still_s]
            if now - history[0][0] < self._still_s or len(window) < 3:
                continue  # not watched long enough yet
            for p in targets:
                if not self._plausible(p):
                    continue
                # Frozen coordinates don't make it a ghost: firmware 2.14 freezes a person standing still.
                near = [any(math.dist(p, q) <= STILL_MM for q in ts) for _, ts in window]
                if sum(near) >= 0.8 * len(window):
                    run.you = p
                    log.info("radar calibration: found you at x=%.0f y=%.0f", *p)
                    return p
        return None

    async def _record(self, start: XY) -> Follower:
        """Follow the person along one walk until they stand still at the other end (or are lost)."""
        run = self._run
        assert run is not None
        follower = Follower(start)
        recent: list[tuple[float, XY]] = []
        began = last_seen = last_view = time.monotonic()
        async for now, targets in self._frames():
            p = follower.push(targets)
            if p is not None:
                last_seen = now
                run.path = list(follower.path)
                run.you = p
                recent = [r for r in recent if now - r[0] <= 2 * self._still_s] + [(now, p)]
            walked = follower.moved_mm() >= MIN_WALK_MM
            window = [q for t, q in recent if now - t <= self._still_s]
            still = (
                len(window) >= 3
                and now - recent[0][0] >= self._still_s
                and all(math.dist(q, follower.position) <= STILL_MM for q in window)
            )
            if now - last_view >= VIEW_S:
                last_view = now
                async with self._lock:
                    await self._send_view()
            if (walked and still) or now - last_seen > LOST_S or now - began > self._walk_timeout_s:
                break
        return follower

    async def _solve(self) -> None:
        run = self._run
        assert run is not None
        run.busy = False
        try:
            run.result = solve_walk(run.walks, run.distance_mm, run.base)
        except CalibrationError as exc:
            log.info("radar calibration: no result: %s", exc)
            run.step = "review"
            run.error = str(exc)
            await self._prompt(
                f"That didn't work out: {exc}. Try again? (Say again or cancel.)",
                [("retry", "Again"), ("cancel", "Cancel")],
                spoken=f"That didn't work out: {exc}. Say again, or cancel.",
            )
            return
        log.info("radar calibration: %s", run.result.describe())
        run.step = "review"
        run.error = None
        await self._prompt(
            f"Measured: {run.result.describe()}. Save it on the head? (Say save, again or cancel.)",
            [("save", "Save"), ("retry", "Again"), ("cancel", "Cancel")],
            spoken=f"Done. {run.result.spoken()} Say save to keep it, again to walk once more, or cancel.",
        )

    async def _fail(self, error: str) -> None:
        async with self._lock:
            run = self._run
            assert run is not None
            log.info("radar calibration: %s", error)
            run.busy = False
            run.step = "review"
            run.error = error
            await self._prompt(
                f"{error}. (Say again or cancel.)",
                [("retry", "Again"), ("cancel", "Cancel")],
                spoken=f"{error}. Say again, or cancel.",
            )

    async def _save(self) -> str:
        run = self._run
        assert run is not None and run.result is not None
        try:
            reply = await self._server.request(
                MsgType.RADAR_CAL, **radar_cal_fields(**run.result.cal.fields())
            )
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
        run.text = f"Radar calibrated and saved: {run.result.cal.describe()}."
        log.info("radar calibration saved: %s", run.result.cal.fields())
        await self._show_done(run.text)
        return run.text

    # ------------------------------------------------------------------ prompts
    async def _prompt_ready(self) -> None:
        run = self._run
        assert run is not None
        run.step = "ready"
        run.busy = False
        await self._prompt(
            f"Put a straight line on the floor {_cm(run.distance_mm)} in front of the robot's face, "
            f"parallel to it, about {_cm(side_mm(run.distance_mm))} to each side. Only you in front of the "
            "robot: the plot shows what the radar sees. Tap Start or say start, then go to the end of the "
            "line on your left.",
            [("go", "Start"), ("cancel", "Cancel")],
            spoken=f"Radar calibration. Put a straight line on the floor {_said(run.distance_mm)} in front "
            "of me. "
            "Say start when you are ready, or cancel.",
        )

    async def _prompt(
        self, text: str, actions: list[tuple[str, str]], speak: bool = False, spoken: str | None = None
    ) -> None:
        run = self._run
        assert run is not None
        run.text = text
        run.actions = actions
        self._prompt_no += 1
        if speak or spoken:
            await self._speak(spoken or text)
        if self.ask is not None and any(a != "cancel" for a, _ in actions):
            # A question: listen for the answer (start, save, again, cancel) while it is open.
            no = self._prompt_no
            self.ask(lambda: self._prompt_no == no and self.active and bool(run.actions))
        if self._server.session(Role.BODY) is None:
            return
        step = {"walk1": " - walk 1/2", "walk2": " - walk 2/2"}.get(run.step, "")
        fields = prompt_card_fields(CARD_ID, text[:480], actions, title=f"{_TITLE}{step}")
        with contextlib.suppress(NotConnectedError, TimeoutError, ValueError):
            await self._server.send(MsgType.DISPLAY_SHOW, to=Role.BODY, radar=True, **fields)

    async def _send_view(self) -> None:
        """The path, where the person is and the last fitted line, over the body's live radar plot."""
        run = self._run
        if run is None or self._server.session(Role.BODY) is None:
            return
        fields: dict[str, Any] = {"path": [_ints(p) for p in _thin(run.path, VIEW_PATH_MAX)]}
        if run.you is not None:
            fields["you"] = _ints(run.you)
        if run.line is not None:
            fields["line"] = [_ints(p) for p in run.line.ends()]
        with contextlib.suppress(NotConnectedError, TimeoutError, ValueError):
            await self._server.send(MsgType.RADAR_VIEW, to=Role.BODY, **fields)

    async def _speak(self, text: str) -> None:
        if self.say is None:
            return
        try:
            await self.say(text)
        except Exception as exc:  # speech is a help, never a reason to stop
            log.info("radar calibration: not spoken (%s)", exc)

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
        if task and not task.done() and task is not asyncio.current_task():
            task.cancel()
            with contextlib.suppress(asyncio.CancelledError):
                await task
        if self._run:
            self._run.busy = False
