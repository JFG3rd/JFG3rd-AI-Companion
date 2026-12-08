"""Speaking when nobody asked (2026-12-08): weather warnings now, reminders and the morning briefing
later. The robot waits until it is not speaking or listening, until someone is near (the radar; when
asked for) and until the quiet hours are over (default 22:00-07:00, set on the panel).
"""

from __future__ import annotations

import asyncio
import contextlib
import json
import logging
import re
import time
from collections.abc import Awaitable, Callable
from pathlib import Path
from typing import Any

log = logging.getLogger(__name__)

QUIET = ("22:00", "07:00")
_HHMM = re.compile(r"^([01]?\d|2[0-3]):([0-5]\d)$")


def minutes(hhmm: str) -> int:
    m = _HHMM.match(hhmm.strip())
    if m is None:
        raise ValueError(f"not a time: {hhmm!r} (HH:MM)")
    return int(m.group(1)) * 60 + int(m.group(2))


def in_window(now_min: int, start: int, end: int) -> bool:
    """Whether a minute of the day lies in [start, end), the window may pass midnight."""
    if start == end:
        return False
    return start <= now_min < end if start < end else now_min >= start or now_min < end


class Announcer:
    def __init__(
        self,
        say: Callable[[str, str], Awaitable[Any]],
        busy: Callable[[], bool] = lambda: False,
        present: Callable[[], bool] = lambda: True,
        settings_path: Path | None = None,
        clock: Callable[[], time.struct_time] = time.localtime,
        poll_s: float = 2.0,
    ) -> None:
        self._say = say
        self._busy = busy
        self._present = present
        self._path = settings_path
        self._clock = clock
        self._poll_s = poll_s
        self.quiet = QUIET
        with contextlib.suppress(OSError, ValueError, TypeError, AttributeError):
            if settings_path is not None:
                q = json.loads(settings_path.read_text()).get("quiet")
                minutes(q[0]), minutes(q[1])
                self.quiet = (q[0], q[1])

    def quiet_now(self) -> bool:
        now = self._clock()
        return in_window(now.tm_hour * 60 + now.tm_min, minutes(self.quiet[0]), minutes(self.quiet[1]))

    def set_quiet(self, start: str, end: str) -> str:
        try:
            minutes(start), minutes(end)
        except ValueError as exc:
            return f"refused: {exc}"
        self.quiet = (start, end)
        if self._path is not None:
            self._path.parent.mkdir(parents=True, exist_ok=True)
            self._path.write_text(json.dumps({"quiet": list(self.quiet)}))
        return f"quiet hours {start}-{end}" if start != end else "no quiet hours"

    def why_not(self, need_presence: bool = True) -> str | None:
        """Why it would not speak now, or None."""
        if self.quiet_now():
            return "quiet hours"
        if self._busy():
            return "busy"
        if need_presence and not self._present():
            return "nobody near"
        return None

    async def say_when_possible(
        self,
        text: str,
        lang: str = "en",
        need_presence: bool = True,
        until: Callable[[], bool] = lambda: False,
    ) -> bool:
        """Say it as soon as it may; False if `until()` came first (e.g. the warning expired)."""
        while True:
            if until():
                return False
            reason = self.why_not(need_presence)
            if reason is None:
                log.info("announce (%s): %s", lang, text)
                await self._say(text, lang)
                return True
            await asyncio.sleep(self._poll_s)
