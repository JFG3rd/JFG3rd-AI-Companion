"""WebSocket server the devices connect to (Pi = server, every device = client).

Devices announce a ``role`` in ``hello`` (head = StackChan, body = ESP32-P4 body
display); a hello without a role is the head, so StackChan firmware written
before roles existed keeps working. All devices use the same path.

One session per role. An accepted hello replaces any session with the same role
or the same device_id: devices reconnect with backoff after Wi-Fi drops, and the
stale socket may not have timed out yet. Different roles coexist. Nothing here
is on the real-time path: every device keeps animating on its own while its
link is down.

M1.4 (2026-12-05): with ``security`` the devices connect to a TLS port (``tls_port``) and show a
client certificate from the robot's CA. Only such *trusted* sessions get secrets (the camera key,
the login settings). A device without a certificate sends a signing request in ``hello`` and waits
for *Accept* on the panel (pairing.py). The plain port stays for the simulators on this Pi and,
while ``allow_plain`` is on, for devices with older firmware.
"""

from __future__ import annotations

import asyncio
import base64
import contextlib
import contextlib as _ctx
import ipaddress
import itertools
import logging
from collections.abc import Awaitable, Callable, Mapping
from typing import Any
from urllib.parse import parse_qs, urlsplit

from websockets.asyncio.server import Server, ServerConnection, serve
from websockets.datastructures import Headers
from websockets.exceptions import ConnectionClosed
from websockets.http11 import Request, Response

from companion import __version__
from companion.audio.hub import AudioHub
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
    Role,
    decode,
    negotiate,
    role_from_hello,
)
from companion.stackchan.restarts import log_head_start
from companion.stackchan.session import REPLY_TYPES, DeviceSession, NotConnectedError, role_label
from companion.stackchan.state import BodyState, DeviceInfo, DeviceState, StackChanState

log = logging.getLogger(__name__)

AUDIO_PATH = "/audio"

__all__ = ["DeviceServer", "NotConnectedError", "StackChanServer"]

_CONNECTED_EVENT = {Role.HEAD: lat.STACKCHAN_CONNECTED, Role.BODY: lat.BODY_CONNECTED}
_RTT_EVENT = {Role.HEAD: lat.STACKCHAN_RTT, Role.BODY: lat.BODY_RTT}


class DeviceServer:
    def __init__(
        self,
        cfg: StackChanConfig,
        state: StackChanState | Mapping[Role, DeviceState],
        latency: LatencyTracker | None = None,
        security: Any = None,
    ) -> None:
        self._cfg = cfg
        self.security = security  # companion.security.Security, or None (tests, no TLS)
        if security is not None:
            security.server = self
        self._tls_server: Server | None = None
        states = dict(state) if isinstance(state, Mapping) else {Role.HEAD: state}
        states.setdefault(Role.HEAD, StackChanState())
        states.setdefault(Role.BODY, BodyState())
        self.states: dict[Role, DeviceState] = states
        self._latency = latency or LatencyTracker(enabled=False)
        self._server: Server | None = None
        self._sessions: dict[Role, DeviceSession] = {}
        self._ready = {role: asyncio.Event() for role in Role}
        self._request_ids = itertools.count(1)
        self._ping_task: asyncio.Task[None] | None = None
        self._background: set[asyncio.Task[None]] = set()
        # The body's audio link (/audio), when the companion has audio enabled.
        self.audio: AudioHub | None = None
        self.cards: Any = None  # CardStore (cards/store.py): GET /card/<token> for the body
        # Called with (card_id, action) when the body reports a tap on a prompt card.
        self.on_card_action: Callable[[str, str], None] | None = None
        # The body's keycaps (key, action) and its privacy switch (on), for the listening service.
        self.on_button: Callable[[str, str, Role], None] | None = None  # (key, action, which device)
        self.on_privacy: Callable[[bool], None] | None = None
        # A touch on either screen (role, the message): wake.py wakes a sleepy robot.
        self.on_touch: Callable[[Role, dict[str, Any]], None] | None = None
        # The head's `state` and its going away (power.py keeps its power readings).
        self.on_head_state: Callable[[dict[str, Any]], None] | None = None
        self.on_head_gone: Callable[[], None] | None = None
        # The emotion last sent to every device, and a counter that moves with each (wake.py).
        self.mood: tuple[str, float] = ("neutral", 0.7)
        self.mood_seq = 0
        # Called (as a task) when any device session starts (security.py: certificates, the login,
        # the camera key; only for trusted sessions).
        self.on_session: Callable[[DeviceSession], Awaitable[None]] | None = (
            security.on_session if security is not None else None
        )

    # ------------------------------------------------------------------ lifecycle
    async def start(self) -> None:
        self._server = await serve(
            self._handle, self._cfg.listen_host, self._cfg.listen_port, process_request=self._process_request
        )
        log.info("waiting for devices on ws://%s:%d%s", self._cfg.listen_host, self.port, self._cfg.path)
        if self.security is not None:
            self._tls_server = await serve(
                self._handle,
                self._cfg.listen_host,
                self._cfg.tls_port,
                process_request=self._process_request,
                ssl=self.security.device_ssl(),
            )
            log.info(
                "paired devices on wss://%s:%d%s (plain port: %s)",
                self._cfg.listen_host,
                self.tls_port,
                self._cfg.path,
                "open for older firmware" if self._cfg.allow_plain else "this Pi only",
            )
        self._ping_task = asyncio.create_task(self._ping_loop(), name="device-ping")

    async def stop(self) -> None:
        if self._ping_task:
            self._ping_task.cancel()
            with contextlib.suppress(asyncio.CancelledError):
                await self._ping_task
        for session in list(self._sessions.values()):
            self._drop(session, NotConnectedError("server stopping"))
        for srv in (self._server, self._tls_server):
            if srv:
                srv.close()
                await srv.wait_closed()

    @property
    def port(self) -> int:
        assert self._server is not None
        return next(iter(self._server.sockets)).getsockname()[1]

    @property
    def tls_port(self) -> int:
        assert self._tls_server is not None
        return next(iter(self._tls_server.sockets)).getsockname()[1]

    @property
    def latency(self) -> LatencyTracker:
        return self._latency

    # ------------------------------------------------------------------ device lookup
    @property
    def state(self) -> StackChanState:
        """The head's state (kept for code written before the body existed)."""
        head = self.states[Role.HEAD]
        assert isinstance(head, StackChanState)
        return head

    @property
    def body(self) -> BodyState:
        body = self.states[Role.BODY]
        assert isinstance(body, BodyState)
        return body

    @property
    def connected(self) -> bool:
        return Role.HEAD in self._sessions

    def session(self, role: Role = Role.HEAD) -> DeviceSession | None:
        return self._sessions.get(role)

    def device(self, role: Role = Role.HEAD) -> DeviceInfo | None:
        session = self._sessions.get(role)
        return session.info if session else None

    def sessions(self) -> list[DeviceSession]:
        return [self._sessions[role] for role in Role if role in self._sessions]

    async def wait_for_session(self, timeout: float | None = None, role: Role = Role.HEAD) -> None:
        await asyncio.wait_for(self._ready[role].wait(), timeout)

    # ------------------------------------------------------------------ sending
    async def send(self, msg_type: str, *, to: Role = Role.HEAD, **fields: Any) -> None:
        """Fire-and-forget message to one device."""
        await self._require(to).send(msg_type, **fields)

    async def request(
        self, msg_type: str, timeout: float | None = None, *, to: Role = Role.HEAD, **fields: Any
    ) -> dict[str, Any]:
        """Send with a request_id and wait for the correlated reply (ack / pong / diag)."""
        return await self._require(to).request(msg_type, timeout, **fields)

    async def ping(self, to: Role = Role.HEAD) -> float:
        rtt = await self._require(to).ping()
        self._latency.record(_RTT_EVENT[to], rtt)
        return rtt

    async def broadcast(
        self, msg_type: str, roles: tuple[Role, ...] | None = None, **fields: Any
    ) -> list[Role]:
        """Send to every connected device (or the given roles). Returns who got it; never raises."""
        delivered: list[Role] = []
        if msg_type == MsgType.EMOTION and roles is None:
            self.mood = (str(fields.get("name", "neutral")), float(fields.get("intensity", 0.7)))
            self.mood_seq += 1
        for session in self.sessions():
            if roles is not None and session.role not in roles:
                continue
            try:
                await session.send(msg_type, **fields)
            except NotConnectedError as exc:
                log.debug("broadcast %s skipped %s: %s", msg_type, session.role, exc)
                continue
            delivered.append(session.role)
        return delivered

    def _require(self, role: Role) -> DeviceSession:
        session = self._sessions.get(role)
        if session is None:
            raise NotConnectedError(f"{role_label(role)} is not connected")
        return session

    # ------------------------------------------------------------------ cards (plain HTTP)
    async def _process_request(self, connection: ServerConnection, request: Request) -> Response | None:
        """GET /card/<token>?w=&h= : a card the Pi drew, as RGB565 for the body (cards/store.py).
        Everything else goes on to the WebSocket handshake."""
        url = urlsplit(request.path)
        # The device path stays open on the plain port: a device without a certificate pairs there
        # (_on_hello); cards and audio need the TLS port (or allow_plain, or this Pi).
        if url.path != self._cfg.path and not self._may_connect(connection):
            log.warning("refused %s over the plain port from %s", url.path, connection.remote_address)
            return Response(403, "Forbidden", Headers([("Content-Length", "0")]), b"")
        if not url.path.startswith("/card/"):
            return None
        query = parse_qs(url.query)
        try:
            width, height = int(query["w"][0]), int(query["h"][0])
        except (KeyError, ValueError, IndexError):
            width = height = 0
        pixels = None
        if self.cards is not None:
            try:
                pixels = await asyncio.to_thread(self.cards.pixels, url.path, width, height)
            except Exception:
                log.exception("drawing card %s failed", url.path)
        if pixels is None:
            return Response(404, "Not Found", Headers([("Content-Length", "0")]), b"")
        headers = Headers(
            [("Content-Type", "application/octet-stream"), ("Content-Length", str(len(pixels)))]
        )
        return Response(200, "OK", headers, pixels)

    def _may_connect(self, conn: ServerConnection) -> bool:
        """Plain links: from this Pi always; from elsewhere only without security or with allow_plain."""
        if self.security is None or self._cfg.allow_plain or _tls_of(conn) is not None:
            return True
        peer = conn.remote_address
        with _ctx.suppress(ValueError, TypeError, IndexError):
            return ipaddress.ip_address(peer[0]).is_loopback
        return False

    # ------------------------------------------------------------------ connections
    async def _handle(self, conn: ServerConnection) -> None:
        path = conn.request.path if conn.request else ""
        peer = conn.remote_address
        tls = _tls_of(conn)
        cert_der = tls.getpeercert(binary_form=True) if tls is not None else None
        if path == AUDIO_PATH and self.audio is not None:
            if tls is not None and (
                self.security is None
                or (p := self.security.pairing.match(cert_der)) is None
                or p.role != "body"
            ):
                await conn.close(1008, "not paired")
                return
            await self.audio.handle(conn)  # the body's voice link (binary frames)
            return
        if path != self._cfg.path:
            log.warning("rejecting connection from %s on unknown path %r", peer, path)
            await conn.close(1008, "unknown path")
            return

        session: DeviceSession | None = None
        try:
            try:
                hello = await self._await_hello(conn)
            except TimeoutError:
                log.warning(
                    "closing connection from %s: no hello within %.1f s", peer, self._cfg.hello_timeout_s
                )
                await conn.close(1008, "no hello")
                return
            if hello is None:
                return
            session = await self._on_hello(conn, hello, tls is not None, cert_der)
            if session is None:
                return
            async for raw in conn:
                await self._dispatch(session, raw)
        except ConnectionClosed:
            pass
        finally:
            if session is not None and self._sessions.get(session.role) is session:
                self._drop(session, NotConnectedError(f"{session.label} disconnected"))
                log.warning("%s disconnected (%s)", session.label, peer)
                if session.role is Role.HEAD and self.on_head_gone is not None:
                    try:
                        self.on_head_gone()
                    except Exception:
                        log.exception("head gone handler failed")

    async def _await_hello(self, conn: ServerConnection) -> dict[str, Any] | None:
        """First hello on a new socket; anything before it is ignored. None if the socket closed."""
        async with asyncio.timeout(self._cfg.hello_timeout_s):
            async for raw in conn:
                try:
                    msg = decode(raw)
                except ProtocolError as exc:
                    log.warning("ignoring malformed message before hello: %s", exc)
                    continue
                if msg["type"] == MsgType.HELLO:
                    return msg
                log.debug("ignoring %r before hello", msg["type"])
        return None

    async def _on_hello(
        self, conn: ServerConnection, msg: dict[str, Any], tls: bool = False, cert_der: bytes | None = None
    ) -> DeviceSession | None:
        peer_min = int(msg.get("proto_min", 1))
        peer_max = int(msg.get("proto_max", peer_min))
        version = negotiate(peer_min, peer_max)
        if version is None:
            log.error(
                "protocol mismatch: device speaks v%d..v%d, Pi speaks v%d..v%d",
                peer_min,
                peer_max,
                PROTOCOL_MIN,
                PROTOCOL_MAX,
            )
            await self._reject(
                conn, "protocol_mismatch", 1002, proto_min=PROTOCOL_MIN, proto_max=PROTOCOL_MAX
            )
            return None
        try:
            role = role_from_hello(msg)
        except ProtocolError as exc:
            log.error("rejecting device %s: %s", msg.get("device_id"), exc)
            await self._reject(conn, "unknown_role", 1008)
            return None

        trusted = False
        if tls and self.security is not None:
            paired = self.security.pairing.match(cert_der)
            if paired is None or paired.role != role.value:
                await self._pair(conn, msg, role)  # waits for Accept on the panel, then closes
                return None
            trusted = True
        elif self.security is not None and isinstance(msg.get("csr"), str):
            # New firmware without a certificate (any plain link, allow_plain or not): pairing.
            await self._pair(conn, msg, role)
            return None
        elif not self._may_connect(conn):
            # The plain port from another machine and no signing request: no session. (Pairing there is fine:
            # everything in it is public, and the code on both screens catches a machine in between.)
            log.warning(
                "%s from %s on the plain port: it has to use the TLS port", role.value, conn.remote_address
            )
            await self._reject(conn, "use_tls", 1008)
            return None

        caps = msg.get("caps", [])
        info = DeviceInfo(
            device_id=str(msg.get("device_id", "unknown")),
            firmware=str(msg.get("fw", "unknown")),
            protocol=version,
            caps=tuple(str(c) for c in caps) if isinstance(caps, list) else (),
            role=role.value,
        )
        for other in list(self._sessions.values()):
            if other.role is role or other.info.device_id == info.device_id:
                log.warning(
                    "%s %s from %s replaces the existing %s session",
                    role_label(role),
                    info.device_id,
                    conn.remote_address,
                    other.role,
                )
                self._evict(other)

        state = self.states[role]
        session = DeviceSession(conn, role, info, state, self._request_ids, self._cfg.request_timeout_s)
        session.trusted = trusted
        session.cert_der = cert_der
        self._sessions[role] = session
        state.on_connect()
        state.device = info
        await session.send(
            MsgType.HELLO_ACK,
            accepted=True,
            proto=version,
            role=role.value,
            server="pi-companion",
            server_version=__version__,
        )
        state.session = True
        self._ready[role].set()
        self._latency.mark(_CONNECTED_EVENT[role], peer=str(conn.remote_address), device=info.device_id)
        log.info(
            "session with %s %s (firmware %s, protocol v%d, caps %s, %s)",
            role.value,
            info.device_id,
            info.firmware,
            version,
            ",".join(info.caps),
            "paired, TLS" if trusted else "plain link",
        )
        if self.on_session is not None:
            self._spawn(self.on_session(session))
        if role is Role.HEAD and conn.remote_address:
            # A fresh start: log why (reset reason, previous run, crash dump; restarts.py).
            self._spawn(log_head_start(session))
        return session

    def _spawn(self, coro: Awaitable[None]) -> None:
        task = asyncio.ensure_future(coro)
        self._background.add(task)
        task.add_done_callback(self._background.discard)

    async def _pair(self, conn: ServerConnection, msg: dict[str, Any], role: Role) -> None:
        """A device without a (known) certificate: show its request on the panel and wait for a decision."""
        assert self.security is not None
        from companion.web.certs import load_csr  # cryptography only where TLS is on

        device_id = str(msg.get("device_id", "unknown"))[:40]
        name = str(msg.get("name") or device_id)[:40]
        address = str(conn.remote_address[0]) if conn.remote_address else "?"
        csr = msg.get("csr")
        if not isinstance(csr, str):
            log.warning(
                "%s %s from %s has no certificate and no signing request", role.value, device_id, address
            )
            await self._reject(conn, "not_paired", 1008)
            return
        try:
            key = load_csr(csr)
            req = self.security.pairing.request(device_id, role.value, name, address, key)
        except ValueError as exc:
            log.warning("pairing request from %s %s refused: %s", role.value, device_id, exc)
            await self._reject(conn, "pairing_refused", 1008)
            return
        ca = base64.b64encode(self.security.ca.der).decode()
        try:
            await conn.send(Encoder().encode(MsgType.HELLO_ACK, accepted=False, error="pairing", ca=ca))
            closed = asyncio.ensure_future(conn.wait_closed())
            done, _ = await asyncio.wait({req.decided, closed}, return_when=asyncio.FIRST_COMPLETED)
            closed.cancel()
            if req.decided not in done:
                return  # the device went away
            if not req.decided.result():
                await conn.close(1008, "pairing refused")
                return
            paired = next(p for p in self.security.pairing.paired() if p.device_id == device_id)
            der = self.security.pairing.certificate_for(paired, address, None)
            await conn.send(Encoder().encode(MsgType.CERT, kind="device", der=base64.b64encode(der).decode()))
            await conn.close(1000, "paired")
        except ConnectionClosed:
            pass
        finally:
            self.security.pairing.withdraw(req)

    async def _reject(self, conn: ServerConnection, error: str, close_code: int, **fields: Any) -> None:
        with contextlib.suppress(ConnectionClosed):
            await conn.send(Encoder().encode(MsgType.HELLO_ACK, accepted=False, error=error, **fields))
            await conn.close(close_code, error.replace("_", " "))

    def _drop(self, session: DeviceSession, exc: Exception) -> None:
        """Forget a session: fail its requests and mark its role disconnected."""
        if self._sessions.get(session.role) is session:
            del self._sessions[session.role]
            self._ready[session.role].clear()
            session.state.on_disconnect()
        session.mark_closed()
        session.fail_pending(exc)

    def _evict(self, session: DeviceSession) -> None:
        self._drop(session, NotConnectedError("connection replaced"))
        task = asyncio.create_task(session.conn.close(1000, "replaced by a newer connection"))
        self._background.add(task)
        task.add_done_callback(self._background.discard)

    # ------------------------------------------------------------------ receiving
    async def _dispatch(self, session: DeviceSession, raw: str | bytes) -> None:
        try:
            msg = decode(raw)
        except ProtocolError as exc:
            log.warning("ignoring malformed message from %s: %s", session.label, exc)
            return
        session.state.touch()
        msg_type = msg["type"]
        if msg_type in REPLY_TYPES:
            session.resolve(msg)

        match msg_type:
            case MsgType.PING:
                await session.send(
                    MsgType.PONG, request_id=msg.get("request_id"), echo_t_ms=msg.get("t_ms", 0)
                )
                return
            case MsgType.PONG:
                return
            case MsgType.ACK:
                if not msg.get("ok", False):
                    log.warning("%s refused %s: %s", session.label, msg.get("for"), msg.get("error"))
                return
            case MsgType.HELLO:
                log.warning("ignoring repeated hello from %s", session.label)
                return
        if session.role is Role.HEAD and self._on_head_message(msg):
            return
        if session.role is Role.BODY and self._on_body_message(msg):
            return
        if msg_type not in session.ignored_types:
            session.ignored_types.add(msg_type)
            log.info("ignoring unsupported message type %r from %s", msg_type, session.label)

    def _on_head_message(self, msg: dict[str, Any]) -> bool:
        head = self.state
        match msg["type"]:
            case MsgType.PRESENCE:
                try:
                    head.radar.update(Presence.from_msg(msg))
                except (TypeError, ValueError) as exc:
                    log.warning("bad presence message: %s", exc)
            case MsgType.STATE:
                head.last_state = msg
                if self.on_head_state is not None:
                    try:
                        self.on_head_state(msg)
                    except Exception:  # a handler bug must not drop the head's session
                        log.exception("head state handler failed")
            case MsgType.DIAG:
                head.last_diag = msg
            case MsgType.TOUCH:
                # A poke on the head's screen (region "face"); sent while the face looks sleepy.
                log.info("head touch: %s on %s", msg.get("gesture"), msg.get("region"))
                self._touched(Role.HEAD, msg)
            case MsgType.BUTTON:
                # The touch sensor on top of the head: a tap is the Talk key, as on the body.
                key, action = msg.get("key"), msg.get("action")
                log.info("head button: %s %s", key, action)
                if self.on_button is not None and isinstance(key, str) and isinstance(action, str):
                    try:
                        self.on_button(key, action, Role.HEAD)
                    except Exception:  # a handler bug must not drop the head's session
                        log.exception("button handler failed")
            case _:
                return False
        return True

    def _touched(self, role: Role, msg: dict[str, Any]) -> None:
        if self.on_touch is None:
            return
        try:
            self.on_touch(role, msg)
        except Exception:  # a handler bug must not drop the session
            log.exception("touch handler failed")

    def _on_body_message(self, msg: dict[str, Any]) -> bool:
        body = self.body
        match msg["type"]:
            case MsgType.BODY_STATE:
                first = not body.last_body_state or body.last_body_state.get("_session") != body.connections
                body.last_body_state = {**msg, "_session": body.connections}
                reason = msg.get("reset_reason")
                if first and isinstance(reason, str):
                    level = (
                        logging.INFO
                        if reason in ("power_on", "software", "usb", "reset_button")
                        else logging.WARNING
                    )
                    log.log(level, "body started after: %s (up %s ms)", reason, msg.get("uptime_ms"))
                if isinstance(msg.get("privacy"), bool):
                    body.privacy = msg["privacy"]
            case MsgType.TOUCH:
                body.last_touch = msg
                body.touches += 1
                log.info("body touch: %s on %s", msg.get("gesture"), msg.get("region"))
                self._touched(Role.BODY, msg)
            case MsgType.BUTTON:
                body.last_button = msg
                body.buttons += 1
                log.info("body button: %s %s", msg.get("key"), msg.get("action"))
                key, action = msg.get("key"), msg.get("action")
                if self.on_button is not None and isinstance(key, str) and isinstance(action, str):
                    try:
                        self.on_button(key, action, Role.BODY)
                    except Exception:  # a handler bug must not drop the body's session
                        log.exception("button handler failed")
            case MsgType.PRIVACY:
                if isinstance(msg.get("on"), bool):
                    body.privacy = msg["on"]
                    log.info("privacy %s", "ON" if body.privacy else "off")
                    if self.on_privacy is not None:
                        try:
                            self.on_privacy(body.privacy)
                        except Exception:
                            log.exception("privacy handler failed")
            case MsgType.CARD_ACTION:
                card_id, action = msg.get("card_id"), msg.get("action")
                if isinstance(card_id, str) and isinstance(action, str):
                    log.info("body card action: %s on %s", action, card_id)
                    if self.on_card_action is not None:
                        try:
                            self.on_card_action(card_id, action)
                        except Exception:  # a handler bug must not drop the body's session
                            log.exception("card action handler failed")
            case _:
                return False
        return True

    # ------------------------------------------------------------------ housekeeping
    async def _ping_loop(self) -> None:
        while True:
            await asyncio.sleep(self._cfg.ping_interval_s)
            roles = [s.role for s in self.sessions() if s.state.session]
            results = await asyncio.gather(*(self.ping(to=role) for role in roles), return_exceptions=True)
            for role, result in zip(roles, results, strict=True):
                if isinstance(result, BaseException):
                    log.debug("ping %s failed: %r", role, result)


def _tls_of(conn: ServerConnection) -> Any:
    """The connection's ssl object (TLS port), or None (plain)."""
    transport = getattr(conn, "transport", None)
    return transport.get_extra_info("ssl_object") if transport is not None else None


StackChanServer = DeviceServer
