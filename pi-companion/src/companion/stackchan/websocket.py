"""WebSocket server the StackChan connects to (Pi = server, StackChan = client).

One StackChan session at a time; a newer connection replaces an older one (the
firmware reconnects with backoff after Wi-Fi drops, and the stale socket may
not have timed out yet). Nothing here is on the real-time path: the StackChan
keeps animating and tracking on its own while this link is down.
"""

from __future__ import annotations

import asyncio
import contextlib
import itertools
import logging
from typing import Any

from websockets.asyncio.server import Server, ServerConnection, serve
from websockets.exceptions import ConnectionClosed

from companion import __version__
from companion.config import StackChanConfig
from companion.services import latency as lat
from companion.services.latency import LatencyTracker
from companion.stackchan.protocol import (
    PROTOCOL_MAX,
    PROTOCOL_MIN,
    Encoder,
    MsgType,
    Presence,
    ProtocolError,
    decode,
    negotiate,
)
from companion.stackchan.state import DeviceInfo, StackChanState

log = logging.getLogger(__name__)

# Replies correlated by request_id.
_REPLY_TYPES = {MsgType.ACK, MsgType.PONG, MsgType.DIAG}


class NotConnectedError(ConnectionError):
    pass


class StackChanServer:
    def __init__(
        self,
        cfg: StackChanConfig,
        state: StackChanState,
        latency: LatencyTracker | None = None,
    ) -> None:
        self._cfg = cfg
        self.state = state
        self._latency = latency or LatencyTracker(enabled=False)
        self._server: Server | None = None
        self._conn: ServerConnection | None = None
        self._encoder = Encoder()
        self._pending: dict[str, asyncio.Future[dict[str, Any]]] = {}
        self._request_ids = itertools.count(1)
        self._session_ready = asyncio.Event()
        self._ping_task: asyncio.Task[None] | None = None
        self._ignored_types: set[str] = set()
        self._background: set[asyncio.Task[None]] = set()

    # ------------------------------------------------------------------ lifecycle
    async def start(self) -> None:
        self._server = await serve(self._handle, self._cfg.listen_host, self._cfg.listen_port)
        log.info("waiting for StackChan on ws://%s:%d%s", self._cfg.listen_host, self.port, self._cfg.path)
        self._ping_task = asyncio.create_task(self._ping_loop(), name="stackchan-ping")

    async def stop(self) -> None:
        if self._ping_task:
            self._ping_task.cancel()
            with contextlib.suppress(asyncio.CancelledError):
                await self._ping_task
        self._fail_pending(NotConnectedError("server stopping"))
        if self._server:
            self._server.close()
            await self._server.wait_closed()

    @property
    def port(self) -> int:
        assert self._server is not None
        return next(iter(self._server.sockets)).getsockname()[1]

    @property
    def latency(self) -> LatencyTracker:
        return self._latency

    @property
    def connected(self) -> bool:
        return self._conn is not None

    async def wait_for_session(self, timeout: float | None = None) -> None:
        await asyncio.wait_for(self._session_ready.wait(), timeout)

    # ------------------------------------------------------------------ sending
    async def send(self, msg_type: str, **fields: Any) -> None:
        """Fire-and-forget message to the StackChan."""
        await self._send_text(self._encoder.encode(msg_type, **fields))

    async def request(self, msg_type: str, timeout: float | None = None, **fields: Any) -> dict[str, Any]:
        """Send with a request_id and wait for the correlated reply (ack / pong / diag)."""
        request_id = f"pi-{next(self._request_ids)}"
        future: asyncio.Future[dict[str, Any]] = asyncio.get_running_loop().create_future()
        self._pending[request_id] = future
        try:
            await self._send_text(self._encoder.encode(msg_type, request_id=request_id, **fields))
            return await asyncio.wait_for(future, timeout or self._cfg.request_timeout_s)
        finally:
            self._pending.pop(request_id, None)

    async def ping(self) -> float:
        """Round trip Pi -> StackChan -> Pi in ms (includes the StackChan loop latency)."""
        reply = await self.request(MsgType.PING)
        rtt = self._encoder.now_ms() - int(reply.get("echo_t_ms", 0))
        self.state.rtt_ms = rtt
        self._latency.record(lat.STACKCHAN_RTT, rtt)
        return rtt

    async def _send_text(self, text: str) -> None:
        conn = self._conn
        if conn is None:
            raise NotConnectedError("StackChan is not connected")
        try:
            await conn.send(text)
        except ConnectionClosed as exc:
            raise NotConnectedError("StackChan connection closed") from exc

    # ------------------------------------------------------------------ receiving
    async def _handle(self, conn: ServerConnection) -> None:
        path = conn.request.path if conn.request else ""
        peer = conn.remote_address
        if path != self._cfg.path:
            log.warning("rejecting connection from %s on unknown path %r", peer, path)
            await conn.close(1008, "unknown path")
            return

        previous = self._conn
        if previous is not None:
            log.warning("new StackChan connection from %s replaces the existing one", peer)
            self._fail_pending(NotConnectedError("connection replaced"))
            task = asyncio.create_task(previous.close(1000, "replaced by a newer connection"))
            self._background.add(task)
            task.add_done_callback(self._background.discard)

        self._conn = conn
        self._encoder = Encoder()
        self._session_ready.clear()
        self.state.on_connect()
        self._latency.mark(lat.STACKCHAN_CONNECTED, peer=str(peer))
        log.info("StackChan connected from %s", peer)
        try:
            async for raw in conn:
                await self._dispatch(conn, raw)
        except ConnectionClosed:
            pass
        finally:
            if self._conn is conn:
                self._conn = None
                self._session_ready.clear()
                self.state.on_disconnect()
                self._fail_pending(NotConnectedError("StackChan disconnected"))
                log.warning("StackChan disconnected (%s)", peer)

    async def _dispatch(self, conn: ServerConnection, raw: str | bytes) -> None:
        try:
            msg = decode(raw)
        except ProtocolError as exc:
            log.warning("ignoring malformed message from StackChan: %s", exc)
            return
        self.state.touch()
        msg_type = msg["type"]

        if msg_type in _REPLY_TYPES:
            request_id = msg.get("request_id")
            future = self._pending.get(request_id) if isinstance(request_id, str) else None
            if future is not None and not future.done():
                future.set_result(msg)

        match msg_type:
            case MsgType.HELLO:
                await self._on_hello(conn, msg)
            case MsgType.PRESENCE:
                try:
                    self.state.radar.update(Presence.from_msg(msg))
                except (TypeError, ValueError) as exc:
                    log.warning("bad presence message: %s", exc)
            case MsgType.STATE:
                self.state.last_state = msg
            case MsgType.DIAG:
                self.state.last_diag = msg
            case MsgType.ACK:
                if not msg.get("ok", False):
                    log.warning("StackChan refused %s: %s", msg.get("for"), msg.get("error"))
            case MsgType.PING:
                await self.send(MsgType.PONG, request_id=msg.get("request_id"), echo_t_ms=msg.get("t_ms", 0))
            case MsgType.PONG:
                pass
            case _:
                if msg_type not in self._ignored_types:
                    self._ignored_types.add(msg_type)
                    log.info("ignoring unsupported message type %r from StackChan", msg_type)

    async def _on_hello(self, conn: ServerConnection, msg: dict[str, Any]) -> None:
        peer_min = int(msg.get("proto_min", 1))
        peer_max = int(msg.get("proto_max", peer_min))
        version = negotiate(peer_min, peer_max)
        if version is None:
            log.error(
                "protocol mismatch: StackChan speaks v%d..v%d, Pi speaks v%d..v%d",
                peer_min,
                peer_max,
                PROTOCOL_MIN,
                PROTOCOL_MAX,
            )
            await self.send(
                MsgType.HELLO_ACK,
                accepted=False,
                error="protocol_mismatch",
                proto_min=PROTOCOL_MIN,
                proto_max=PROTOCOL_MAX,
            )
            await conn.close(1002, "protocol mismatch")
            return

        caps = msg.get("caps", [])
        self.state.device = DeviceInfo(
            device_id=str(msg.get("device_id", "unknown")),
            firmware=str(msg.get("fw", "unknown")),
            protocol=version,
            caps=tuple(str(c) for c in caps) if isinstance(caps, list) else (),
        )
        await self.send(
            MsgType.HELLO_ACK, accepted=True, proto=version, server="pi-companion", server_version=__version__
        )
        self.state.session = True
        self._session_ready.set()
        log.info(
            "session with %s (firmware %s, protocol v%d, caps %s)",
            self.state.device.device_id,
            self.state.device.firmware,
            version,
            ",".join(self.state.device.caps),
        )

    # ------------------------------------------------------------------ housekeeping
    async def _ping_loop(self) -> None:
        while True:
            await asyncio.sleep(self._cfg.ping_interval_s)
            if not self.state.session:
                continue
            try:
                await self.ping()
            except (TimeoutError, NotConnectedError) as exc:
                log.debug("ping failed: %r", exc)

    def _fail_pending(self, exc: Exception) -> None:
        for future in self._pending.values():
            if not future.done():
                future.set_exception(exc)
        self._pending.clear()
