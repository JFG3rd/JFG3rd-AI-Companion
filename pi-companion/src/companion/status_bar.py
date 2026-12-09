"""What the Pi puts on the body's status bar (M6): the Claude cost, and the local time zone (for the
clock layout). Both are sent when the body connects; the cost also on change and every few seconds."""

from __future__ import annotations

import asyncio
import contextlib
import time
from pathlib import Path
from typing import Any

from companion.stackchan.protocol import MsgType, Role, cost_fields, status_bar_fields
from companion.stackchan.websocket import NotConnectedError


def local_tz(path: Path = Path("/etc/localtime")) -> str | None:
    """The Pi's time zone as a POSIX TZ string (the last line of the TZif file), e.g.
    "CET-1CEST,M3.5.0,M10.5.0/3"; None if unknown."""
    with contextlib.suppress(OSError, UnicodeDecodeError, ValueError):
        tail = path.read_bytes()[-200:].decode("ascii", errors="ignore").rstrip("\n").split("\n")[-1]
        status_bar_fields(tz=tail)  # checks it
        return tail
    return None


async def announce_status(
    server: Any,
    costs: Any,
    poll_s: float = 1.0,
    every_s: float = 10.0,
    tz: str | None = None,
    power: Any = None,
    warning: Any = None,
    timer: Any = None,
) -> None:
    """power: HeadPower (stackchan/power.py); while the head runs on battery its text replaces the cost.
    warning: () -> the active weather warning's short text or None (weather_alerts.py, 2026-12-08), shown
    in red instead of the cost (the battery comes first).
    timer: () -> the soonest timer's countdown ("Timer 9:41") or None (schedule.py); after the warning."""
    last: tuple[str, str] | None = None
    sent_at = 0.0
    session: Any = None
    zone = tz or local_tz()
    while True:
        await asyncio.sleep(poll_s)
        now_session = server.session(Role.BODY)
        if now_session is None:
            last, session = None, None
            continue
        if now_session is not session and zone:
            with contextlib.suppress(NotConnectedError, TimeoutError, ValueError):
                await server.send(MsgType.STATUS_BAR, to=Role.BODY, **status_bar_fields(tz=zone))
        session = now_session
        shown = costs.body_text() if costs is not None else None
        on_battery = power.status_text() if power is not None else None
        warned = warning() if warning is not None else None
        counting = timer() if timer is not None else None
        if on_battery:
            shown = (on_battery, "over")
        elif warned:
            shown = (warned, "over")
        elif counting:
            shown = (counting, "over" if counting.endswith("!") else "near")
        now = (shown[0][:15], shown[1]) if shown else ("", "ok")
        if now == last and time.monotonic() - sent_at < every_s:
            continue
        with contextlib.suppress(NotConnectedError, TimeoutError, ValueError):
            await server.send(MsgType.COST, to=Role.BODY, **cost_fields(*now))
            last, sent_at = now, time.monotonic()
