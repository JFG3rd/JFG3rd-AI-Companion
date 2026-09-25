"""Common part of the simulated devices: connect, hello, ping/pong, acks, receive loop."""

from __future__ import annotations

import asyncio
import contextlib
import logging
from typing import Any

from websockets.asyncio.client import ClientConnection, connect
from websockets.exceptions import ConnectionClosed

from companion.stackchan.protocol import PROTOCOL_MAX, PROTOCOL_MIN, Encoder, MsgType, ProtocolError, decode

log = logging.getLogger("fake_device")


class FakeDevice:
    """Subclasses provide `hello_fields()`, `_telemetry_loop()` and `_handle_command()`."""

    def __init__(
        self,
        url: str,
        device_id: str,
        ping_interval_s: float = 2.0,
        proto_range: tuple[int, int] = (PROTOCOL_MIN, PROTOCOL_MAX),
    ) -> None:
        self.url = url
        self.device_id = device_id
        self.ping_interval_s = ping_interval_s
        self.proto_range = proto_range

        self.session = asyncio.Event()
        self.hello_ack: dict[str, Any] | None = None
        self.received: list[dict[str, Any]] = []
        self.sent_counts: dict[str, int] = {}
        self.rtt_ms: float | None = None
        self._enc = Encoder()
        self._ws: ClientConnection | None = None

    # ------------------------------------------------------------------ public
    async def run(self, duration: float | None = None) -> None:
        async with connect(self.url) as ws:
            self._ws = ws
            await self._send(
                MsgType.HELLO,
                fw="0.1.0-sim",
                proto_min=self.proto_range[0],
                proto_max=self.proto_range[1],
                **self.hello_fields(),
            )
            receiver = asyncio.create_task(self._receive_loop(ws))
            telemetry = asyncio.create_task(self._telemetry_loop())
            try:
                if duration is None:
                    await receiver
                else:
                    await asyncio.wait({receiver}, timeout=duration)
            finally:
                for task in (receiver, telemetry):
                    task.cancel()
                    with contextlib.suppress(asyncio.CancelledError, ConnectionClosed):
                        await task

    # ------------------------------------------------------------------ subclass hooks
    def hello_fields(self) -> dict[str, Any]:
        return {"device_id": self.device_id}

    async def _telemetry_loop(self) -> None:
        await asyncio.Event().wait()

    async def _on_session(self) -> None:
        """Called once hello_ack(accepted) arrives: send the first telemetry."""

    async def _handle_command(self, msg: dict[str, Any]) -> None:
        log.info("ignoring unsupported message type %r", msg["type"])
        await self._ack(msg, False, "unsupported")

    # ------------------------------------------------------------------ internals
    async def _send(self, msg_type: str, **fields: Any) -> None:
        assert self._ws is not None
        await self._ws.send(self._enc.encode(msg_type, **fields))
        self.sent_counts[str(msg_type)] = self.sent_counts.get(str(msg_type), 0) + 1

    async def _ack(self, msg: dict[str, Any], ok: bool, error: str | None = None) -> None:
        if isinstance(msg.get("request_id"), str):
            await self._send(
                MsgType.ACK,
                request_id=msg["request_id"],
                ok=ok,
                error=None if ok else error,
                **{"for": msg["type"]},
            )

    async def _receive_loop(self, ws: ClientConnection) -> None:
        try:
            async for raw in ws:
                try:
                    msg = decode(raw)
                except ProtocolError as exc:
                    log.warning("ignoring malformed message: %s", exc)
                    continue
                self.received.append(msg)
                await self._handle(msg)
        except ConnectionClosed as exc:
            # Like the firmware: any close (clean or not) is just "disconnected".
            log.info("connection closed: %s", exc)

    async def _handle(self, msg: dict[str, Any]) -> None:
        match msg["type"]:
            case MsgType.HELLO_ACK:
                self.hello_ack = msg
                if msg.get("accepted"):
                    self.session.set()
                    await self._on_session()
                log.info("hello_ack accepted=%s proto=%s", msg.get("accepted"), msg.get("proto"))
            case MsgType.PING:
                await self._send(MsgType.PONG, request_id=msg.get("request_id"), echo_t_ms=msg.get("t_ms", 0))
            case MsgType.PONG:
                self.rtt_ms = self._enc.now_ms() - int(msg.get("echo_t_ms", 0))
            case _:
                await self._handle_command(msg)
