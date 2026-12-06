"""One connected device: its socket, sequence numbers and in-flight requests."""

from __future__ import annotations

import asyncio
import itertools
from typing import Any

from websockets.asyncio.server import ServerConnection
from websockets.exceptions import ConnectionClosed

from companion.stackchan.protocol import Encoder, MsgType, Role
from companion.stackchan.state import DeviceInfo, DeviceState

# Replies correlated by request_id.
REPLY_TYPES = {MsgType.ACK, MsgType.PONG, MsgType.DIAG}


class NotConnectedError(ConnectionError):
    pass


def role_label(role: Role) -> str:
    """Name used in messages to the user. The head is the StackChan everyone knows."""
    return "StackChan" if role is Role.HEAD else str(role)


class DeviceSession:
    def __init__(
        self,
        conn: ServerConnection,
        role: Role,
        info: DeviceInfo,
        state: DeviceState,
        request_ids: itertools.count[int],
        request_timeout_s: float,
        encoder: Encoder | None = None,
    ) -> None:
        self.conn = conn
        self.role = role
        self.info = info
        self.state = state
        self.peer = conn.remote_address
        self.trusted = False  # a paired device on the TLS link (M1.4): it may be sent secrets
        self.cert_der: bytes | None = None  # its client certificate
        self.encoder = encoder or Encoder()
        self.ignored_types: set[str] = set()
        self._request_ids = request_ids  # shared across sessions so ids never collide
        self._timeout_s = request_timeout_s
        self._pending: dict[str, asyncio.Future[dict[str, Any]]] = {}
        self._closed = False

    @property
    def label(self) -> str:
        return role_label(self.role)

    async def send(self, msg_type: str, **fields: Any) -> None:
        await self._send_text(self.encoder.encode(msg_type, **fields))

    async def request(self, msg_type: str, timeout: float | None = None, **fields: Any) -> dict[str, Any]:
        """Send with a request_id and wait for the correlated reply (ack / pong / diag)."""
        request_id = f"pi-{next(self._request_ids)}"
        future: asyncio.Future[dict[str, Any]] = asyncio.get_running_loop().create_future()
        self._pending[request_id] = future
        try:
            await self._send_text(self.encoder.encode(msg_type, request_id=request_id, **fields))
            return await asyncio.wait_for(future, timeout or self._timeout_s)
        finally:
            self._pending.pop(request_id, None)
            # A drop during the send fails the future via fail_pending() before
            # anyone awaits it; the send raises its own error. Mark the future's
            # exception retrieved so asyncio does not log it as lost.
            if future.done() and not future.cancelled():
                future.exception()

    async def ping(self) -> float:
        """Round trip Pi -> device -> Pi in ms (includes the device's loop latency)."""
        reply = await self.request(MsgType.PING)
        rtt = self.encoder.now_ms() - int(reply.get("echo_t_ms", 0))
        self.state.rtt_ms = rtt
        return rtt

    def resolve(self, msg: dict[str, Any]) -> None:
        """Hand a reply to the request waiting for it, if any."""
        request_id = msg.get("request_id")
        future = self._pending.get(request_id) if isinstance(request_id, str) else None
        if future is not None and not future.done():
            future.set_result(msg)

    def fail_pending(self, exc: Exception) -> None:
        for future in self._pending.values():
            if not future.done():
                future.set_exception(exc)
        self._pending.clear()

    def mark_closed(self) -> None:
        self._closed = True

    async def _send_text(self, text: str) -> None:
        if self._closed:
            raise NotConnectedError(f"{self.label} is not connected")
        try:
            await self.conn.send(text)
        except ConnectionClosed as exc:
            raise NotConnectedError(f"{self.label} connection closed") from exc
