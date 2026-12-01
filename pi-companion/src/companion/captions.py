"""Captions under the body figure (user, 2026-12-01): what the robot says, and what it heard.

Switched on and off on the panel's *Body display* card (``body captions on|off``), saved
in state/display.json. The body shows each caption for its ``ttl_s`` and hides it under
a full-screen card.
"""

from __future__ import annotations

import contextlib
import json
import logging
from pathlib import Path

from companion.stackchan.protocol import CAPTION_STYLES, MsgType, Role, caption_fields
from companion.stackchan.websocket import DeviceServer, NotConnectedError

log = logging.getLogger(__name__)

YOU_TTL_S = 6


class Captions:
    def __init__(self, server: DeviceServer, path: Path) -> None:
        self._server = server
        self._path = path
        self.on = False
        self.style = "comic"  # comic: a speech bubble / narration box; plain: a dark strip
        with contextlib.suppress(OSError, ValueError, AttributeError):
            data = json.loads(path.read_text())
            self.on = data.get("captions") is True
            if data.get("caption_style") in CAPTION_STYLES:
                self.style = data["caption_style"]

    def _save(self) -> None:
        self._path.parent.mkdir(parents=True, exist_ok=True)
        data: dict = {}
        with contextlib.suppress(OSError, ValueError):
            data = json.loads(self._path.read_text())
        data.update(captions=self.on, caption_style=self.style)
        self._path.write_text(json.dumps(data))

    async def set_style(self, style: str) -> str:
        if style not in CAPTION_STYLES:
            return f"caption style: one of {', '.join(CAPTION_STYLES)}"
        self.style = style
        self._save()
        return f"caption style: {style}" + (
            " (a speech bubble, and a box for what it heard)" if style == "comic" else ""
        )

    async def set(self, on: bool) -> str:
        self.on = on
        self._save()
        if not on:
            await self._send("", "robot", 1)
        return "captions on: what the robot says and hears, under its body" if on else "captions off"

    async def robot(self, text: str, seconds: float | None = None) -> None:
        """What the robot is about to say; shown about as long as it takes to say it."""
        words = len(text.split())
        ttl = seconds if seconds is not None else words / 2.5 + 2.0
        await self._send(text, "robot", round(ttl))

    async def you(self, text: str) -> None:
        await self._send(text, "you", YOU_TTL_S)

    async def clear(self) -> None:
        await self._send("", "robot", 1)

    async def _send(self, text: str, who: str, ttl_s: int) -> None:
        if (not self.on and text) or self._server.session(Role.BODY) is None:
            return
        with contextlib.suppress(NotConnectedError, TimeoutError, ValueError):
            await self._server.send(
                MsgType.CAPTION, to=Role.BODY, **caption_fields(text, who, ttl_s, self.style)
            )
