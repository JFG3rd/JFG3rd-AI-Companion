"""Control panel: a web page for trying and debugging the robot.

    http://<pi>:8080/        the page (HTTP Basic auth; any user name, the configured password)
    ws://<pi>:8080/ws        the page's live channel (session token from the page)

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
import base64
import contextlib
import hmac
import json
import logging
import mimetypes
import re
import secrets
from http import HTTPStatus
from pathlib import Path
from typing import Any
from urllib.parse import parse_qs, urlsplit

from websockets.asyncio.server import Server, ServerConnection, serve
from websockets.datastructures import Headers
from websockets.exceptions import ConnectionClosed
from websockets.http11 import Request, Response

from companion.audio.tts import VOICES
from companion.audio.voices import CATALOGUE
from companion.cli import CommandError, CommandRunner, parse_command, redact_secret
from companion.config import WebConfig
from companion.llm.claude import ClaudeError
from companion.stackchan.protocol import Role
from companion.stackchan.websocket import DeviceServer
from companion.workspace import MAX_TEXT, check_attachments, guess_lang

log = logging.getLogger(__name__)

STATIC_DIR = Path(__file__).parent / "static"
MAX_COMMAND_BYTES = 600  # a body card is at most ~480 bytes of text
MAX_MESSAGE_BYTES = 48_000_000  # a workspace message with pictures and documents (base64)
PAGES = {"/", "/index.html", "/workspace"}  # the panel (the workspace is one of its pages)
_BLOCKED = {"quit", "help"}  # quit would stop nothing useful; help is the console's
_ALPHABET = "abcdefghjkmnpqrstuvwxyzABCDEFGHJKMNPQRSTUVWXYZ23456789"  # no 0/O, 1/l/I


class WebPanel:
    def __init__(self, cfg: WebConfig, devices: DeviceServer, runner: CommandRunner) -> None:
        self._cfg = cfg
        self._devices = devices
        self._runner = runner
        # Generated passwords are letters and digits only: easy to type, and
        # nothing a copy-paste can mangle (a leading "-", "_" at a line end).
        self._password = cfg.password or "".join(secrets.choice(_ALPHABET) for _ in range(12))
        self._generated = not cfg.password
        self._token = secrets.token_urlsafe(24)  # handed out by the authenticated page
        self._server: Server | None = None
        self._chat_task: asyncio.Task[None] | None = None  # the workspace's question being answered

    @property
    def password(self) -> str:
        return self._password

    @property
    def port(self) -> int:
        """The bound port (useful with listen_port 0 in tests)."""
        assert self._server is not None
        return self._server.sockets[0].getsockname()[1]

    async def start(self) -> None:
        self._server = await serve(
            self._handle,
            self._cfg.listen_host,
            self._cfg.listen_port,
            process_request=self._process_request,
            max_size=MAX_MESSAGE_BYTES,
        )
        where = f"http://{self._cfg.listen_host}:{self._cfg.listen_port}/"
        if self._generated:
            log.warning("control panel on %s (password for this run: %s)", where, self._password)
        else:
            log.info("control panel on %s", where)

    async def stop(self) -> None:
        if self._server:
            self._server.close()
            await self._server.wait_closed()

    # ------------------------------------------------------------------ HTTP

    def _authorized(self, headers: Headers) -> bool:
        value = headers.get("Authorization", "")
        if not value.startswith("Basic "):
            return False
        try:
            _, _, password = base64.b64decode(value[6:]).decode().partition(":")
        except ValueError:
            return False
        # Surrounding whitespace is never intended: it arrives with copy-paste.
        return hmac.compare_digest(password.strip().encode(), self._password.strip().encode())

    async def _process_request(self, connection: ServerConnection, request: Request) -> Response | None:
        url = urlsplit(request.path)
        if url.path == "/ws":
            token = parse_qs(url.query).get("token", [""])[0]
            if not hmac.compare_digest(token.encode(), self._token.encode()):
                return _response(HTTPStatus.FORBIDDEN, b"reload the page", "text/plain")
            return None  # continue with the WebSocket handshake
        if not self._authorized(request.headers):
            return _response(
                HTTPStatus.UNAUTHORIZED,
                b"password required",
                "text/plain",
                {"WWW-Authenticate": 'Basic realm="JFG3rd AI Companion", charset="UTF-8"'},
            )
        if m := re.fullmatch(r"/archive-file/(\d+)/(\d+)", url.path):
            return self._archive_file(int(m.group(1)), int(m.group(2)))
        name = "index.html" if url.path in PAGES else url.path.lstrip("/")
        path = (STATIC_DIR / name).resolve()
        if STATIC_DIR.resolve() not in path.parents or not path.is_file():
            return _response(HTTPStatus.NOT_FOUND, b"not found", "text/plain")
        body = path.read_bytes()
        if name == "index.html":
            body = body.replace(b"__SESSION_TOKEN__", self._token.encode())
        content_type = mimetypes.guess_type(name)[0] or "application/octet-stream"
        return _response(HTTPStatus.OK, body, content_type)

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

    # ------------------------------------------------------------------ WebSocket

    async def _handle(self, conn: ServerConnection) -> None:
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
            if unlisten:
                unlisten()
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
        if msg.get("type") == "camera_snap":  # the workspace page's "Take a picture"
            await self._on_camera_snap(conn, req_id)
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

    async def _on_camera_snap(self, conn: ServerConnection, req_id: Any) -> None:
        """A picture from the body camera for the message being written (the page attaches it)."""
        from companion.camera import CameraError

        camera = self._runner.camera
        if camera is None:
            await _send(conn, {"type": "result", "id": req_id, "ok": False, "text": "no camera"})
            return
        try:
            pic = await camera.snapshot(aim_s=camera.countdown)  # the viewfinder on the body first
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
            },
            "radar_cal": self._runner.radar_cal.status(),
            "listen": self._runner.listen.status() if self._runner.listen else None,
            "claude": self._runner.claude.status() if self._runner.claude else None,
            "profile": self._runner.profile.status() if self._runner.profile else None,
            "costs": self._runner.costs.status() if self._runner.costs else None,
            "weather_keep_min": self._runner.weather.keep_min if self._runner.weather else None,
            "archive": self._runner.archive.status() if self._runner.archive else None,
            "camera": (
                {
                    "available": cam.available,
                    "sensor": cam.sensor,
                    "pictures": cam.pictures,
                    "stream_url": cam.stream_url(),
                    "sizes": cam.sizes,
                    "size": cam.size,
                    "countdown": cam.countdown,
                }
                if (cam := self._runner.camera) is not None
                else None
            ),
            "captions": bool(self._runner.captions and self._runner.captions.on),
            "caption_style": self._runner.captions.style if self._runner.captions else None,
            "voice": self._voice(),
            "body": {**body.snapshot(), "detail": body.last_body_state},
            "connected": {role.value: self._devices.session(role) is not None for role in Role},
            # Each device's own web page (its address as seen by the device server).
            "pages": {
                role.value: f"http://{session.peer[0]}/"
                for role in Role
                if (session := self._devices.session(role)) is not None and session.peer
            },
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
