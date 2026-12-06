"""A poke wakes a sleepy robot (the user, 2026-12-05).

The robot is sleepy when the Pi last sent the `sleepy` emotion, or when the head's own idle rhythm is
drowsy or asleep (its `state`). Sleepy, both devices hold still. A poke on either screen (the body's
`touch`, or the head's `touch` with region `face`) wakes it: the device poked looks surprised at once by
itself; here both get `surprised`, then `neutral` a moment later (unless another emotion came meanwhile).
"""

from __future__ import annotations

import asyncio
import logging
from typing import Any, Protocol

from .protocol import MsgType, Role, emotion_fields

log = logging.getLogger(__name__)

WAKE_INTENSITY = 0.8
WAKE_HOLD_S = 2.0
CALM_INTENSITY = 0.7
SLEEPY_IDLE = ("drowsy", "asleep")


class _Server(Protocol):
    mood: tuple[str, float]
    mood_seq: int
    state: Any

    async def broadcast(
        self, msg_type: str, roles: tuple[Role, ...] | None = None, **fields: Any
    ) -> list[Role]: ...


class WakeOnPoke:
    def __init__(self, server: _Server, hold_s: float = WAKE_HOLD_S) -> None:
        self._server = server
        self._hold_s = hold_s
        self._task: asyncio.Task[None] | None = None

    def sleepy(self) -> bool:
        if self._server.mood[0] == "sleepy":
            return True
        head_state = getattr(self._server.state, "last_state", None) or {}
        return head_state.get("idle") in SLEEPY_IDLE

    def on_touch(self, role: Role, msg: dict[str, Any]) -> None:
        """Any touch on a screen (the server calls this for the body's and the head's `touch`)."""
        if self._task is not None and not self._task.done():
            return  # already waking
        if not self.sleepy():
            return
        self._task = asyncio.get_running_loop().create_task(self._wake(role))

    async def _wake(self, role: Role) -> None:
        log.info("poke on the %s: the sleepy robot wakes up", role.value)
        try:
            await self._server.broadcast(MsgType.EMOTION, **emotion_fields("surprised", WAKE_INTENSITY))
            seq = self._server.mood_seq
            await asyncio.sleep(self._hold_s)
            if self._server.mood_seq == seq:  # nothing else said meanwhile
                await self._server.broadcast(MsgType.EMOTION, **emotion_fields("neutral", CALM_INTENSITY))
        except Exception:  # never take the server down for this
            log.exception("waking up failed")
