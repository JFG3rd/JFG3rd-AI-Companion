"""Logins, HTTPS and paired devices, wired together (M1.4, 2026-12-05).

- ``ca``: the robot's certificate authority (web/certs.py)
- ``pairing``: which head and body may have secrets (pairing.py)
- ``auth``: the one login of the three web pages (web/auth.py)

On every session of a paired device (TLS with its certificate) the device gets, in this order: a
new certificate if its address changed or it nears its end, the login settings (``auth_config``),
then whatever else is hooked in (the body's camera key). A device on the plain link gets none of it.
"""

from __future__ import annotations

import asyncio
import base64
import logging
import ssl
from collections.abc import Awaitable, Callable
from pathlib import Path
from typing import Any

from companion.config import StackChanConfig, WebConfig
from companion.pairing import Pairing
from companion.secret_store import SecretStore
from companion.stackchan import device_web
from companion.stackchan.protocol import MsgType, Role
from companion.web.auth import WebAuth
from companion.web.certs import RobotCA, own_addresses

log = logging.getLogger(__name__)

Hook = Callable[[Any], Awaitable[None]]  # (DeviceSession) -> None


class Security:
    def __init__(
        self,
        state_dir: Path,
        store: SecretStore,
        password: str | None,
        web: WebConfig | None = None,
        devices: StackChanConfig | None = None,
    ) -> None:
        self.ca = RobotCA(state_dir / "ca")
        self.pairing = Pairing(state_dir / "paired_devices.json", self.ca)
        self.auth = WebAuth(store, password)
        self.auth.on_change = self.push_login
        self._web = web or WebConfig()
        self._devices_cfg = devices or StackChanConfig()
        self.server: Any = None  # the DeviceServer, set when it is made
        self.hooks: dict[Role, list[Hook]] = {Role.HEAD: [], Role.BODY: []}
        self._tasks: set[asyncio.Task[None]] = set()
        self._leaf = self.ca.pi_leaf()
        device_web.configure(self.client_ssl(), self.auth.device_cookie)

    # ------------------------------------------------------------------ TLS contexts
    def panel_ssl(self) -> ssl.SSLContext:
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.minimum_version = ssl.TLSVersion.TLSv1_2
        ctx.load_cert_chain(self._leaf.cert_path, self._leaf.key_path)
        return ctx

    def device_ssl(self) -> ssl.SSLContext:
        """The device port: the Pi's certificate; a client certificate from the CA if the device has one."""
        ctx = self.panel_ssl()
        ctx.load_verify_locations(cadata=self.ca.pem.decode())
        ctx.verify_mode = ssl.CERT_OPTIONAL
        return ctx

    def client_ssl(self) -> ssl.SSLContext:
        """The Pi calling a device's page: its certificate must come from the CA and fit its address."""
        ctx = ssl.create_default_context(cadata=self.ca.pem.decode())
        ctx.minimum_version = ssl.TLSVersion.TLSv1_2
        return ctx

    # ------------------------------------------------------------------ addresses
    def panel_url(self) -> str:
        """The panel as the devices reach the Pi (else the Pi's first private address)."""
        host = None
        for session in self._sessions():
            local = getattr(session.conn, "local_address", None)
            if local:
                host = local[0]
                break
        if host is None:
            mine = own_addresses()
            host = str(mine[0]) if mine else "127.0.0.1"
        port = self._web.tls_port
        return f"https://{host}" + ("" if port == 443 else f":{port}")

    def peers(self) -> dict[str, str]:
        """The three pages, for the links between them and the login's tickets."""
        out = {"panel": self.panel_url()}
        for session in self._sessions():
            if getattr(session, "trusted", False) and session.peer:
                out[session.role.value] = f"https://{session.peer[0]}"
        return out

    def _sessions(self) -> list[Any]:
        return list(self.server.sessions()) if self.server is not None else []

    # ------------------------------------------------------------------ device sessions
    async def on_session(self, session: Any) -> None:
        """A device session started (DeviceServer calls this as a task)."""
        if not getattr(session, "trusted", False):
            return
        paired = self.pairing.match(getattr(session, "cert_der", None))
        if paired is None:
            return
        try:
            new = self.pairing.certificate_for(
                paired, session.peer[0] if session.peer else "", session.cert_der
            )
            if new is not None:
                await session.request(MsgType.CERT, 5.0, kind="device", der=base64.b64encode(new).decode())
                log.info(
                    "%s: a new certificate for %s", session.label, session.peer[0] if session.peer else "?"
                )
            await self._send_login(session)
        except Exception as exc:  # the device keeps running; it gets them again next session
            log.warning("%s: certificate or login settings not taken (%s)", session.label, exc)
        for hook in self.hooks.get(session.role, []):
            try:
                await hook(session)
            except Exception:
                log.exception("session hook for %s failed", session.label)

    async def _send_login(self, session: Any) -> None:
        # 5 s: over TLS a device's first answers can take longer than the usual 2 s (the head).
        reply = await session.request(MsgType.AUTH_CONFIG, 5.0, **self.auth.config_message(self.peers()))
        if reply.get("ok") is False:
            log.warning("%s refused the login settings: %s", session.label, reply.get("error"))

    def push_login(self) -> None:
        """The password or the key changed: every paired device gets the new login settings now."""
        for session in self._sessions():
            if getattr(session, "trusted", False):
                task = asyncio.create_task(self._push_one(session))
                self._tasks.add(task)
                task.add_done_callback(self._tasks.discard)

    async def _push_one(self, session: Any) -> None:
        try:
            await self._send_login(session)
        except Exception as exc:
            log.warning("%s: new login settings not taken (%s)", session.label, exc)

    # ------------------------------------------------------------------ the panel's view
    def view(self) -> dict[str, Any]:
        return {
            "ca_fingerprint": self.ca.fingerprint,
            "generation": self.auth.gen,
            "pending": [r.view() for r in self.pairing.pending()],
            "paired": [
                {"device_id": p.device_id, "role": p.role, "name": p.name} for p in self.pairing.paired()
            ],
        }
