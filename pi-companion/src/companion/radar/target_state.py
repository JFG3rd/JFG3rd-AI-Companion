"""Latest radar presence summary as seen by the Pi.

The StackChan runs the real-time radar -> gaze loop locally; the Pi only keeps
this low-rate summary for higher-level awareness (e.g. "someone is here",
"who is the conversational target"). Milestone 2+ adds target identity and
conversational lock hints on top of this.
"""

from __future__ import annotations

import time
from collections.abc import Callable

from companion.stackchan.protocol import Presence, Target


class TargetState:
    def __init__(self, stale_after_s: float = 3.0, clock: Callable[[], float] = time.monotonic) -> None:
        self._stale_after_s = stale_after_s
        self._clock = clock
        self.latest: Presence | None = None
        self.updated_at: float | None = None
        self.updates = 0

    def update(self, presence: Presence) -> None:
        self.latest = presence
        self.updated_at = self._clock()
        self.updates += 1

    def clear(self) -> None:
        self.latest = None
        self.updated_at = None

    @property
    def is_stale(self) -> bool:
        return self.updated_at is None or self._clock() - self.updated_at > self._stale_after_s

    @property
    def occupied(self) -> bool:
        return not self.is_stale and self.latest is not None and self.latest.targets > 0

    @property
    def active(self) -> Target | None:
        return None if self.is_stale or self.latest is None else self.latest.active
