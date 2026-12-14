"""Control panel: a web page for trying and debugging the robot.

    https://<pi>:8443/       the page (M1.4: a login, one for all three robot pages; web/auth.py)
    wss://<pi>:8443/ws       the page's live channel (the login cookie)
    wss://<pi>:8443/auth     the login form's password (this server takes GET only), a ticket back
    https://<pi>:8443/sso/…  passing the login to and from the head's and the body's pages
    http://<pi>:8080/ca      the robot CA to install; everything else on 8080 redirects to HTTPS

The page sends console command lines ({"id": n, "cmd": "head 15 0 0.3"}), which
run through the same parser and CommandRunner as the terminal console, so the
two can never disagree about what a command means. The server pushes the live
state of both devices every `state_interval_s`.

Built on the `websockets` library the device server already uses (its
process_request hook answers plain HTTP), so no web framework is needed. LAN
only and password protected, as ARCHITECTURE.md requires for the Pi website.
"""

from __future__ import annotations

import asyncio
import contextlib
import json
import logging
import mimetypes
import re
from http import HTTPStatus
from pathlib import Path
from typing import Any
from urllib.parse import parse_qs, quote, urlsplit

from websockets.asyncio.server import Server, ServerConnection, serve
from websockets.datastructures import Headers
from websockets.exceptions import ConnectionClosed
from websockets.http11 import Request, Response

from companion import logview
from companion.audio.tts import VOICES
from companion.audio.voices import CATALOGUE
from companion.camera_live import LiveRelay, Viewer
from companion.cli import CommandError, CommandRunner, help_text, parse_command, redact_secret
from companion.config import WebConfig
from companion.llm.claude import ClaudeError
from companion.secret_store import SecretStore
from companion.stackchan import device_web
from companion.stackchan.protocol import Role
from companion.stackchan.websocket import DeviceServer
from companion.web.auth import WebAuth, cookie_value, host_of, safe_next, set_cookie, ticket_url
from companion.workspace import MAX_TEXT, check_attachments, guess_lang

log = logging.getLogger(__name__)

STATIC_DIR = Path(__file__).parent / "static"
MAX_COMMAND_BYTES = 600  # a body card is at most ~480 bytes of text
MAX_MESSAGE_BYTES = 48_000_000  # a workspace message with pictures and documents (base64)
PAGES = {"/", "/index.html", "/workspace"}  # the panel (the workspace is one of its pages)
_BLOCKED = {"quit"}  # quit would stop nothing useful
OPEN_FILES = {"/login", "/login.html", "/style.css"}  # served before a login


class WebPanel:
    def __init__(
        self,
        cfg: WebConfig,
        devices: DeviceServer,
        runner: CommandRunner,
        security: Any = None,
        log_dir: Path | None = None,
    ) -> None:
        self._cfg = cfg
        self._log_dir = log_dir or Path("logs")  # the Logs page (logview.py)
        self._devices = devices
        self._runner = runner
        # M1.4: the login (web/auth.py); with security (security.py) also HTTPS, pairing, the CA.
        # Without it (tests): plain HTTP and a login kept in memory.
        self._security = security
        self._auth: WebAuth = (
            security.auth if security is not None else WebAuth(SecretStore(None), cfg.password)
        )
        self._conns: set[ServerConnection] = set()
        self._plain: Server | None = None  # with TLS: port 8080, the CA page and redirects
        # The cameras' live views, relayed (camera_live.py): one stream per device for every viewer.
        self._live = LiveRelay(
            lambda: cam.live_target() if (cam := self._runner.camera) is not None else None
        )
        # The head camera (2026-12-06): the relay the face finder shares (assistant.py), else our own.
        self._live_head = getattr(runner, "head_relay", None) or LiveRelay(
            self._head_live_target, name="head"
        )
        self._viewers: dict[ServerConnection, tuple[Viewer, LiveRelay]] = {}
        self._server: Server | None = None
        self._chat_task: asyncio.Task[None] | None = None  # the workspace's question being answered

    async def announce(self, text: str, ok: bool = True, cmd: str = "") -> None:
        """A line on the Console of every open panel, unasked (e.g. a measurement that has finished)."""
        for conn in list(self._conns):
            await _send(conn, {"type": "result", "ok": ok, "cmd": cmd, "text": text})

    @property
    def auth(self) -> WebAuth:
        return self._auth

    @property
    def port(self) -> int:
        """The bound port of the page (useful with port 0 in tests)."""
        assert self._server is not None
        return self._server.sockets[0].getsockname()[1]

    @property
    def plain_port(self) -> int:
        assert self._plain is not None
        return self._plain.sockets[0].getsockname()[1]

    async def start(self) -> None:
        tls = self._security is not None
        self._server = await serve(
            self._handle,
            self._cfg.listen_host,
            self._cfg.tls_port if tls else self._cfg.listen_port,
            process_request=self._process_request,
            max_size=MAX_MESSAGE_BYTES,
            ssl=self._security.panel_ssl() if tls else None,
        )
        if tls:
            self._plain = await serve(
                self._handle,
                self._cfg.listen_host,
                self._cfg.listen_port,
                process_request=self._plain_request,
            )
        where = (
            f"https://{self._cfg.listen_host}:{self._cfg.tls_port}/ (the CA: http://<pi>:{self._cfg.listen_port}/ca)"
            if tls
            else f"http://{self._cfg.listen_host}:{self._cfg.listen_port}/"
        )
        if self._auth.generated:
            # Letters and digits only: easy to type, nothing a copy-paste can mangle. Kept (as a hash)
            # until changed on the panel.
            log.warning("control panel on %s (a password was made: %s)", where, self._auth.generated)
        else:
            log.info("control panel on %s", where)

    async def stop(self) -> None:
        await self._live.stop()
        await self._live_head.stop()
        for srv in (self._server, self._plain):
            if srv:
                srv.close()
                await srv.wait_closed()

    # ------------------------------------------------------------------ HTTP
    def _peers(self) -> dict[str, str]:
        return self._security.peers() if self._security is not None else {}

    async def _plain_request(self, connection: ServerConnection, request: Request) -> Response:
        """Port 8080 with TLS on: the robot CA to install, everything else to HTTPS."""
        assert self._security is not None
        path = urlsplit(request.path).path
        ca = self._security.ca
        if path == "/ca.crt":
            return _response(
                HTTPStatus.OK,
                ca.pem,
                "application/x-x509-ca-cert",
                {"Content-Disposition": 'attachment; filename="JFG3rd-Robot-CA.crt"'},
            )
        if path == "/ca.mobileconfig":
            return _response(
                HTTPStatus.OK,
                ca.mobileconfig(),
                "application/x-apple-aspen-config",
                {"Content-Disposition": 'attachment; filename="JFG3rd-Robot.mobileconfig"'},
            )
        if path == "/ca":
            page = (STATIC_DIR / "ca.html").read_text().replace("__FINGERPRINT__", ca.fingerprint)
            return _response(HTTPStatus.OK, page.encode(), "text/html; charset=utf-8")
        host = request.headers.get("Host", "").rsplit(":", 1)[0] or "localhost"
        port = self._cfg.tls_port
        return _redirect(f"https://{host}{'' if port == 443 else f':{port}'}{safe_next(request.path)}", 301)

    async def _process_request(self, connection: ServerConnection, request: Request) -> Response | None:
        url = urlsplit(request.path)
        path = url.path
        query = {k: v[0] for k, v in parse_qs(url.query).items()}
        host = request.headers.get("Host", "")
        logged_in = self._auth.valid_session(cookie_value(request.headers.get("Cookie")))
        nxt = safe_next(query.get("next"))

        if path == "/auth":
            return None  # the login form's WebSocket (_login_ws)
        if path == "/ws":
            if not logged_in or not _same_origin(request):
                return _response(HTTPStatus.FORBIDDEN, b"log in again", "text/plain")
            return None  # continue with the WebSocket handshake
        if path in OPEN_FILES:
            return self._static("login.html" if path.startswith("/login") else path.lstrip("/"))
        if path == "/sso/ping":
            return _response(HTTPStatus.NO_CONTENT, b"", "text/plain", {"Access-Control-Allow-Origin": "*"})
        if path == "/sso/peers":
            info = {"self": "panel", "peers": self._peers(), "login": "ws", "shared": True}
            return _response(HTTPStatus.OK, json.dumps(info).encode(), "application/json")
        if path == "/sso/accept":
            if self._auth.accept_ticket(query.get("t"), host):
                return _redirect(nxt, extra={"Set-Cookie": set_cookie(self._auth.session())})
            return _redirect(f"/login?failed=1&next={quote(nxt)}")
        if path in ("/sso/go", "/sso/check"):
            peer = self._peers().get(query.get("to") if path == "/sso/go" else query.get("back", ""), "")
            if not peer:
                return _response(HTTPStatus.NOT_FOUND, b"that page is not connected", "text/plain")
            if logged_in:
                return _redirect(ticket_url(peer, self._auth.ticket(host_of(peer)), nxt))
            if path == "/sso/go":
                return _redirect(f"/login?next={quote(nxt)}")
            tried = ",".join(filter(None, [query.get("tried", ""), "panel"]))
            return _redirect(f"{peer}/login?tried={quote(tried)}&next={quote(nxt)}")
        if path == "/logout":
            return _redirect("/login?out=1", extra={"Set-Cookie": set_cookie(None)})
        if not logged_in:
            if path in PAGES:
                return _redirect(f"/login?next={quote(path)}")
            return _response(HTTPStatus.UNAUTHORIZED, b"log in first", "text/plain")
        if m := re.fullmatch(r"/archive-file/(\d+)/(\d+)", path):
            return self._archive_file(int(m.group(1)), int(m.group(2)))
        if path == "/screenshot.png":
            return await self._screenshot()
        return self._static("index.html" if path in PAGES else path.lstrip("/"))

    @staticmethod
    def _static(name: str) -> Response:
        path = (STATIC_DIR / name).resolve()
        if STATIC_DIR.resolve() not in path.parents or not path.is_file():
            return _response(HTTPStatus.NOT_FOUND, b"not found", "text/plain")
        content_type = mimetypes.guess_type(name)[0] or "application/octet-stream"
        return _response(HTTPStatus.OK, path.read_bytes(), content_type)

    def _archive_file(self, entry_id: int, n: int) -> Response:
        """A picture or document kept with an archive entry (behind the panel's password)."""
        found = self._runner.archive.attachment(entry_id, n) if self._runner.archive else None
        if found is None:
            return _response(HTTPStatus.NOT_FOUND, b"not found", "text/plain")
        name, kind, data = found
        how = "inline" if kind.startswith("image/") or kind == "application/pdf" else "attachment"
        safe = re.sub(r"[^\w.\- ]", "_", name) or "file"
        extra = {"Content-Disposition": f'{how}; filename="{safe}"', "X-Content-Type-Options": "nosniff"}
        return _response(HTTPStatus.OK, data, kind, extra)

    async def _screenshot(self) -> Response:
        """Both screens, the head above the body's neck, as a download (behind the panel's password)."""
        from companion.screenshot import capture

        png, when = await capture(
            getattr(self._runner, "head_camera", None), getattr(self._runner, "camera", None)
        )
        name = when.strftime("robot-screens-%Y%m%d-%H%M%S.png")
        extra = {"Content-Disposition": f'attachment; filename="{name}"', "Cache-Control": "no-store"}
        return _response(HTTPStatus.OK, png, "image/png", extra)

    # ------------------------------------------------------------------ WebSocket

    async def _login_ws(self, conn: ServerConnection) -> None:
        """The login form: one message {"password"}; {"ok", "ticket"} or {"ok": false, "why"} back."""
        try:
            raw = await asyncio.wait_for(conn.recv(), 30)
            msg = json.loads(raw)
            password = str(msg.get("password", ""))[:200] if isinstance(msg, dict) else ""
        except (TimeoutError, ConnectionClosed, ValueError):
            return
        result = await asyncio.to_thread(self._auth.check_password, password)
        if result == "ok":
            host = conn.request.headers.get("Host", "") if conn.request else ""
            log.info(
                "control panel: logged in from %s", conn.remote_address[0] if conn.remote_address else "?"
            )
            await _send(conn, {"ok": True, "ticket": self._auth.ticket(host)})
        else:
            await asyncio.sleep(0.5)
            await _send(conn, {"ok": False, "why": result})
        with contextlib.suppress(ConnectionClosed):
            await conn.close()

    async def _handle(self, conn: ServerConnection) -> None:
        if conn.request is not None and urlsplit(conn.request.path).path == "/auth":
            await self._login_ws(conn)
            return
        self._conns.add(conn)
        log.info("control panel opened from %s", conn.remote_address[0] if conn.remote_address else "?")
        pusher = asyncio.create_task(self._push_state(conn))
        # The conversation (workspace): everything so far, then each change, in order.
        events: asyncio.Queue[dict[str, Any]] = asyncio.Queue()
        log_ = self._runner.workspace
        unlisten = log_.listen(events.put_nowait) if log_ is not None else None
        if log_ is not None:
            events.put_nowait(log_.snapshot())
        chat = asyncio.create_task(self._push_chat(conn, events))
        try:
            async for raw in conn:
                await self._on_message(conn, raw)
        except ConnectionClosed:
            pass
        finally:
            self._conns.discard(conn)
            if unlisten:
                unlisten()
            if (watching := self._viewers.pop(conn, None)) is not None:
                await watching[1].leave(watching[0])
            for task in (pusher, chat):
                task.cancel()
                with contextlib.suppress(asyncio.CancelledError):
                    await task

    @staticmethod
    async def _push_chat(conn: ServerConnection, events: asyncio.Queue[dict[str, Any]]) -> None:
        while True:
            await _send(conn, {"type": "chat", **await events.get()})

    async def _on_message(self, conn: ServerConnection, raw: str | bytes) -> None:
        try:
            msg = json.loads(raw)
            req_id = msg.get("id")
            line = str(msg.get("cmd", ""))
        except (ValueError, AttributeError):
            return
        if msg.get("type") in ("chat", "chat_stop"):
            await self._on_chat(conn, msg)
            return
        if msg.get("type") == "camera_live":  # the Camera card's live view, through the Pi
            await self._on_camera_live(conn, bool(msg.get("on")), msg.get("camera") == "head")
            return
        if msg.get("type") == "camera_snap":  # the workspace page's "Take a picture", the card's photo
            await self._on_camera_snap(conn, req_id, msg.get("camera") == "head")
            return
        if msg.get("type") == "logs":  # the Logs page: all the logs, on the Pi's clock
            await self._on_logs(conn, msg, req_id)
            return
        if msg.get("type") in ("login_password", "logout_all", "pair", "forget_device"):
            await self._on_security(conn, msg, req_id)
            return
        if len(line.encode()) > MAX_COMMAND_BYTES:
            await _send(conn, {"type": "result", "id": req_id, "ok": False, "text": "command too long"})
            return
        try:
            cmd = parse_command(line)
            if cmd is None or cmd.name in _BLOCKED:
                raise CommandError(f"not available here: {line.strip()!r}")
        except CommandError as exc:
            await _send(conn, {"type": "result", "id": req_id, "ok": False, "text": str(exc)})
            return
        shown = redact_secret(line)  # the API key never reaches the log or the page's console
        if cmd.name == "help":  # the list without quit, which cannot run here
            await _send(
                conn,
                {
                    "type": "result",
                    "id": req_id,
                    "ok": True,
                    "cmd": shown,
                    "text": help_text(*cmd.args, panel=True),
                },
            )
            return
        log.info("panel: %s", shown)
        text = await self._runner.run(cmd)
        ok = not text.startswith(("refused", "no ")) and "not connected" not in text and "timeout" not in text
        await _send(conn, {"type": "result", "id": req_id, "ok": ok, "cmd": shown, "text": text})

    async def _on_chat(self, conn: ServerConnection, msg: dict[str, Any]) -> None:
        """The workspace page: a typed message (text, pictures) into the conversation, or Stop."""
        req_id = msg.get("id")

        async def result(ok: bool, text: str) -> None:
            await _send(conn, {"type": "result", "id": req_id, "ok": ok, "text": text})

        if msg["type"] == "chat_stop":
            if self._chat_task and not self._chat_task.done():
                self._chat_task.cancel()
            await self._runner.stop_speaking()
            await result(True, "stopped")
            return
        listen = self._runner.listen
        text = str(msg.get("text") or "").strip()
        try:
            if listen is None:
                raise ValueError("Claude is not set up")
            if len(text) > MAX_TEXT:
                raise ValueError(f"the text is too long (at most {MAX_TEXT} characters)")
            attachments = check_attachments(msg.get("images"), msg.get("files"))
            if not text and not attachments:
                raise ValueError("write something or add a picture or a document")
            if self._chat_task and not self._chat_task.done():
                raise ValueError("still answering the last message")
        except ValueError as exc:
            await result(False, str(exc))
            return
        lang = msg.get("lang") if msg.get("lang") in ("en", "de") else guess_lang(text)
        speak = bool(msg.get("speak", True))
        if not text:
            only_pictures = all(a.is_image for a in attachments)
            text = (
                ("Was siehst du?" if lang == "de" else "What do you see?")
                if only_pictures
                else ("Fass das bitte kurz zusammen." if lang == "de" else "Please summarise this briefly.")
            )
        # Never the text itself in the log (privacy): only its size.
        log.info("panel: workspace message (%d characters, %d attachments, %s)", len(text), len(attachments),
                 "spoken" if speak else "on screen")  # fmt: skip

        async def ask() -> None:
            try:
                await listen.ask_typed(text, lang, attachments, speak)
            except ClaudeError as exc:
                await result(False, str(exc))
            except Exception:
                log.exception("workspace message failed")
                await result(False, "something went wrong (see the log)")
            else:
                await result(True, "sent")

        self._chat_task = asyncio.create_task(ask())

    async def _on_security(self, conn: ServerConnection, msg: dict[str, Any], req_id: Any) -> None:
        """The Login & security card: the password, log out everywhere, pairing requests, paired devices."""

        async def result(ok: bool, text: str) -> None:
            await _send(conn, {"type": "result", "id": req_id, "ok": ok, "text": text})

        kind = msg["type"]
        if kind == "login_password":
            why = await asyncio.to_thread(
                self._auth.change_password, str(msg.get("current", ""))[:200], str(msg.get("new", ""))[:200]
            )
            await result(why is None, why or "password changed (on all three pages)")
            return
        if kind == "logout_all":
            self._auth.rotate()
            await result(True, "logged out everywhere")
            for other in list(self._conns):
                with contextlib.suppress(ConnectionClosed):
                    await other.close(4001, "logged out")
            return
        if self._security is None:
            await result(False, "no pairing without HTTPS")
            return
        device_id = str(msg.get("device_id", ""))
        if kind == "pair":
            accept = bool(msg.get("accept"))
            ok = self._security.pairing.decide(device_id, accept)
            await result(ok, ("paired " if accept else "refused ") + device_id if ok else "no such request")
            return
        ok = self._security.pairing.forget(device_id)
        if ok:
            for session in self._devices.sessions():
                if session.info.device_id == device_id:
                    with contextlib.suppress(ConnectionClosed):
                        await session.conn.close(1008, "forgotten")
        await result(ok, f"forgot {device_id}" if ok else "no such device")

    async def _on_logs(self, conn: ServerConnection, msg: dict[str, Any], req_id: Any) -> None:
        sources = msg.get("sources")
        if not isinstance(sources, list):
            sources = list(logview.SOURCES)
        try:
            limit = int(msg.get("limit", 1000))
        except (TypeError, ValueError):
            limit = 1000
        bases = {
            "head": device_web.base(self._devices.session(Role.HEAD)),
            "body": device_web.base(self._devices.session(Role.BODY)),
        }
        got = await logview.collect([str(s) for s in sources], self._log_dir, bases, limit)
        await _send(conn, {"type": "result", "id": req_id, "ok": True, "text": "logs", "logs": got})

    def _head_live_target(self) -> tuple[str, int, str, Any] | None:
        cam = getattr(self._runner, "head_camera", None)
        return cam.live_target() if cam is not None else None

    def _live_target(self) -> tuple[str, int, str, Any] | None:
        cam = self._runner.camera
        return cam.live_target() if cam is not None else None

    async def _on_camera_live(self, conn: ServerConnection, on: bool, head: bool = False) -> None:
        """Start or stop this page's live view (the body's or the head's camera): JPEGs as binary messages,
        then camera_live off + why."""
        watching = self._viewers.pop(conn, None)
        if watching is not None:
            await watching[1].leave(watching[0])
        if not on:
            return
        relay = self._live_head if head else self._live

        async def send(frame: bytes) -> None:
            with contextlib.suppress(ConnectionClosed):
                await conn.send(frame)

        async def ended(why: str) -> None:
            self._viewers.pop(conn, None)
            await _send(conn, {"type": "camera_live", "on": False, "why": why})

        self._viewers[conn] = (relay.watch(send, ended), relay)
        log.info("panel: %s camera live view on (%d viewer(s))", "head" if head else "body", relay.viewers)

    async def _on_camera_snap(self, conn: ServerConnection, req_id: Any, head: bool = False) -> None:
        """A picture from the body camera (or the head's) for the page: the message being written, or the
        Camera card."""
        from companion.camera import CameraError

        camera = getattr(self._runner, "head_camera", None) if head else self._runner.camera
        if camera is None:
            await _send(conn, {"type": "result", "id": req_id, "ok": False, "text": "no camera"})
            return
        try:
            # The viewfinder on the body first; the head has none.
            pic = await camera.snapshot(aim_s=0 if head else camera.countdown)
        except CameraError as exc:
            await _send(conn, {"type": "result", "id": req_id, "ok": False, "text": str(exc)})
            return
        log.info("panel: a camera picture for the workspace")
        data = "data:image/jpeg;base64," + pic.block["source"]["data"]
        await _send(conn, {"type": "result", "id": req_id, "ok": True, "text": "picture", "data": data})

    async def _push_state(self, conn: ServerConnection) -> None:
        while True:
            await _send(conn, {"type": "state", **self.state()})
            await asyncio.sleep(self._cfg.state_interval_s)

    def state(self) -> dict[str, Any]:
        """Everything the page shows, JSON-ready."""
        head = self._devices.state
        body = self._devices.body
        presence = head.radar.latest if not head.radar.is_stale else None
        return {
            "head": {
                **head.snapshot(),
                "pose": head.last_state.get("head"),
                "target_list": [
                    {
                        "id": t.id,
                        "x_mm": t.x_mm,
                        "y_mm": t.y_mm,
                        "raw": list(t.raw),
                        "speed_cm_s": t.speed_cm_s,
                    }
                    for t in (presence.list if presence else ())
                ],
                "active_id": presence.active_target if presence else -1,
                "radar_calibrated": bool(presence and presence.calibrated),
                "attention": head.last_state.get("attention"),
                "still": head.last_state.get("still"),  # hold still (2026-12-07)
            },
            "radar_cal": self._runner.radar_cal.status(),
            "listen": self._runner.listen.status() if self._runner.listen else None,
            "claude": self._runner.claude.status() if self._runner.claude else None,
            "profile": self._runner.profile.status() if self._runner.profile else None,
            "costs": self._runner.costs.status() if self._runner.costs else None,
            "weather_keep_min": self._runner.weather.keep_min if self._runner.weather else None,
            "warnings": self._runner.alerts.status() if self._runner.alerts else None,
            "quiet": list(self._runner.announcer.quiet) if self._runner.announcer else None,
            "schedule": self._runner.schedule.status() if self._runner.schedule else None,
            "archive": self._runner.archive.status() if self._runner.archive else None,
            "camera": (
                {
                    "available": cam.available,
                    "sensor": cam.sensor,
                    "pictures": cam.pictures,
                    "live": self._live.viewers,  # viewers of the relayed live view
                    "sizes": cam.sizes,
                    "size": cam.size,
                    "countdown": cam.countdown,
                }
                if (cam := self._runner.camera) is not None
                else None
            ),
            "head_camera": (
                {
                    "available": hcam.available,
                    "sensor": hcam.sensor,
                    "pictures": hcam.pictures,
                    "live": self._live_head.viewers,
                    # Eye contact (M9 slice 2): the Pi's face finder, and what the head makes of it.
                    "eye_contact": (
                        {**faces.status(), "head": (self._devices.state.last_state or {}).get("eye_contact")}
                        if (faces := getattr(self._runner, "faces", None)) is not None
                        else None
                    ),
                }
                if (hcam := getattr(self._runner, "head_camera", None)) is not None
                else None
            ),
            "captions": bool(self._runner.captions and self._runner.captions.on),
            "caption_style": self._runner.captions.style if self._runner.captions else None,
            "voice": self._voice(),
            "body": {**body.snapshot(), "detail": body.last_body_state},
            "connected": {role.value: self._devices.session(role) is not None for role in Role},
            # Each device's own web page: through /sso/go, so the login comes along (M1.4); a device on
            # the old plain link (older firmware): its plain address.
            "pages": {
                role.value: (
                    f"/sso/go?to={role.value}"
                    if session.trusted and self._security is not None
                    else f"http://{session.peer[0]}/"
                )
                for role in Role
                if (session := self._devices.session(role)) is not None and session.peer
            },
            "security": self._security.view() if self._security is not None else None,
        }

    def _voice(self) -> dict[str, Any]:
        hub, tts = self._devices.audio, self._runner.tts
        return {
            "connected": bool(hub and hub.connected),
            "playing": bool(hub and hub.playing),
            "voices": {lang: tts.available(lang) for lang in VOICES} if tts else {},
            "choice": tts.settings.as_dict() if tts else {},
            "catalogue": [
                {
                    "id": v.id,
                    "lang": v.lang,
                    "name": v.name,
                    "label": v.label,
                    "kind": v.kind,
                    "speakers": v.speakers,
                    "installed": tts.installed(v.id),
                }
                for v in CATALOGUE
            ]
            if tts
            else [],
        }


def _redirect(location: str, status: int = 302, extra: dict[str, str] | None = None) -> Response:
    headers = Headers(
        {"Location": location, "Content-Length": "0", "Cache-Control": "no-store", **(extra or {})}
    )
    phrase = "Moved Permanently" if status == 301 else "Found"
    return Response(status, phrase, headers, b"")


def _same_origin(request: Request) -> bool:
    """A browser's WebSocket from another site carries that site's Origin: refused."""
    origin = request.headers.get("Origin")
    return origin is None or host_of(origin) == request.headers.get("Host", "")


def _response(
    status: HTTPStatus, body: bytes, content_type: str, extra: dict[str, str] | None = None
) -> Response:
    headers = Headers(
        {
            "Content-Type": content_type,
            "Content-Length": str(len(body)),
            "Cache-Control": "no-store",
            **(extra or {}),
        }
    )
    return Response(status.value, status.phrase, headers, body)


async def _send(conn: ServerConnection, payload: dict[str, Any]) -> None:
    with contextlib.suppress(ConnectionClosed):
        await conn.send(json.dumps(payload, default=str))
