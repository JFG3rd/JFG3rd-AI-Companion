"""The head follows the body's privacy (2026-12-06, with the head camera).

The body owns the privacy switch (its red key, the panel, the voice command). The head has a camera
now, so it must know too: the Pi sends it ``privacy {on}`` (acked) whenever the body's state changes and
on every head session. The head closes its camera and shows a mark on its face while it is on; it keeps
the camera closed until it has heard the state on a session (fail closed), so while the body's state is
not known (the body is away) the head is told privacy is ON.

The body's state comes from its ``body_state`` (about once a second, ``privacy``); a ``privacy``
message from the body (``body.privacy``) switches it on at once.
"""

from __future__ import annotations

import asyncio
import logging
from typing import Any

from .protocol import MsgType, Role

log = logging.getLogger(__name__)

POLL_S = 1.0


class PrivacyMirror:
    def __init__(self, server: Any) -> None:
        self._server = server
        self.told: bool | None = None  # what the head was last told (None: nothing on this head session)
        self._head_session: Any = None

    def body_privacy(self) -> bool | None:
        """The body's privacy as it last reported it; None if the body is not connected."""
        if self._server.session(Role.BODY) is None:
            return None
        body = self._server.body
        on = (getattr(body, "last_body_state", None) or {}).get("privacy")
        if not isinstance(on, bool):
            return None  # no body_state yet on this session
        # A `privacy` message from the body (body.privacy) is quicker than the next body_state.
        return on or bool(getattr(body, "privacy", False))

    def wanted(self) -> bool:
        on = self.body_privacy()
        return True if on is None else on  # not known: on (fail closed)

    async def tell(self) -> None:
        """Send the head the state (on a new head session, or a change)."""
        head = self._server.session(Role.HEAD)
        if head is None:
            return
        on = self.wanted()
        try:
            await self._server.request(MsgType.PRIVACY, to=Role.HEAD, on=on)
        except Exception as exc:  # an older head refuses it ("unsupported"): no camera there anyway
            log.warning("privacy: the head did not take it (%s)", exc)
            return
        self.told, self._head_session = on, head
        log.info("privacy %s: the head knows", "on" if on else "off")

    async def run(self) -> None:
        while True:
            await asyncio.sleep(POLL_S)
            head = self._server.session(Role.HEAD)
            if head is None:
                self.told, self._head_session = None, None
                continue
            if head is not self._head_session or self.told != self.wanted():
                await self.tell()
