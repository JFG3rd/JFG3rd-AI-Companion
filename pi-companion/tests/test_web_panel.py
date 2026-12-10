"""Control panel (companion/web): HTTP auth, static files, live channel, commands."""

from __future__ import annotations

import asyncio
import json
from collections.abc import AsyncIterator

import pytest
from websockets.asyncio.client import connect
from websockets.exceptions import InvalidStatus

from companion.cli import CommandRunner
from companion.config import WebConfig
from companion.web.server import WebPanel

PASSWORD = "test-password"


@pytest.fixture
async def panel(server) -> AsyncIterator[WebPanel]:
    p = WebPanel(
        WebConfig(listen_host="127.0.0.1", listen_port=0, password=PASSWORD, state_interval_s=0.1),
        server,
        CommandRunner(server),
    )
    await p.start()
    _PANELS.append(p)
    yield p
    _PANELS.remove(p)
    await p.stop()


async def http_get(port: int, path: str, cookie: str | None = "", headers: str = "") -> tuple[int, bytes]:
    """GET with the login cookie ("" = a fresh valid one from the panel fixture; None = no cookie)."""
    status, _, body = await http_full(port, path, cookie, headers)
    return status, body


async def http_full(
    port: int, path: str, cookie: str | None = "", headers: str = ""
) -> tuple[int, dict[str, str], bytes]:
    if cookie == "":
        cookie = _current_cookie()
    reader, writer = await asyncio.open_connection("127.0.0.1", port)
    extra = f"Cookie: jfg_session={cookie}\r\n" if cookie else ""
    writer.write(f"GET {path} HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\n{extra}{headers}\r\n".encode())
    await writer.drain()
    head = await reader.readuntil(b"\r\n\r\n")
    status = int(head.split()[1])
    fields: dict[str, str] = {}
    for line in head.decode().split("\r\n")[1:]:
        name, _, value = line.partition(":")
        if name:
            fields[name.strip().lower()] = value.strip()
    length = int(fields.get("content-length", "0"))
    body = await reader.readexactly(length) if length else b""
    writer.close()
    return status, fields, body


_PANELS: list[WebPanel] = []


def _current_cookie() -> str | None:
    return _PANELS[-1].auth.session() if _PANELS else None


def ws_headers(panel: WebPanel) -> dict[str, str]:
    return {"Cookie": f"jfg_session={panel.auth.session()}"}


async def recv_type(ws, msg_type: str) -> dict:
    while True:
        msg = json.loads(await asyncio.wait_for(ws.recv(), timeout=3))
        if msg["type"] == msg_type:
            return msg


async def test_page_needs_a_login(panel):
    status, fields, _ = await http_full(panel.port, "/", cookie=None)
    assert status == 302 and fields["location"].startswith("/login")
    assert (await http_get(panel.port, "/app.js", cookie=None))[0] == 401
    assert (await http_get(panel.port, "/", cookie="s1.1.9999999999.00.forged"))[0] == 302
    status, page = await http_get(panel.port, "/")
    assert status == 200 and b"Companion Control" in page
    status, login = await http_get(panel.port, "/login", cookie=None)
    assert status == 200 and b"sso/check" in login


async def test_login_over_the_websocket_then_the_ticket(panel):
    async with connect(f"ws://127.0.0.1:{panel.port}/auth") as ws:
        await ws.send(json.dumps({"password": "wrong"}))
        assert json.loads(await ws.recv()) == {"ok": False, "why": "wrong"}
    async with connect(f"ws://127.0.0.1:{panel.port}/auth") as ws:
        await ws.send(json.dumps({"password": f" {PASSWORD} \n"}))  # surrounding whitespace is ignored
        reply = json.loads(await ws.recv())
    assert reply["ok"]
    path = f"/sso/accept?t={reply['ticket']}&next=/workspace"
    status, fields, _ = await http_full(panel.port, path, cookie=None)
    assert status == 302 and fields["location"] == "/workspace"
    cookie = fields["set-cookie"].split(";")[0].split("=", 1)[1]
    assert "HttpOnly" in fields["set-cookie"] and "SameSite=Lax" in fields["set-cookie"]
    assert (await http_get(panel.port, "/", cookie=cookie))[0] == 200
    # a ticket works once
    status, fields, _ = await http_full(panel.port, path, cookie=None)
    assert fields["location"].startswith("/login")


async def test_logout_clears_the_cookie(panel):
    status, fields, _ = await http_full(panel.port, "/logout")
    assert status == 302 and "Max-Age=0" in fields["set-cookie"]


async def test_static_files_and_no_traversal(panel):
    status, js = await http_get(panel.port, "/app.js")
    assert status == 200 and b"WebSocket" in js
    assert (await http_get(panel.port, "/../server.py"))[0] == 404
    assert (await http_get(panel.port, "/nope.txt"))[0] == 404


async def test_ws_needs_the_cookie_and_its_own_origin(panel):
    with pytest.raises(InvalidStatus):
        async with connect(f"ws://127.0.0.1:{panel.port}/ws"):
            pass
    with pytest.raises(InvalidStatus):
        async with connect(
            f"ws://127.0.0.1:{panel.port}/ws",
            additional_headers=ws_headers(panel),
            origin="http://evil.example",
        ):
            pass


async def test_live_state_and_commands(panel, fake_body):
    async with connect(f"ws://127.0.0.1:{panel.port}/ws", additional_headers=ws_headers(panel)) as ws:
        state = await recv_type(ws, "state")
        assert state["connected"] == {"head": False, "body": True}
        assert "target_list" in state["head"] and "detail" in state["body"]

        await ws.send(json.dumps({"id": 1, "cmd": "emotion happy 0.8"}))
        result = await recv_type(ws, "result")
        assert result["ok"] and "body" in result["text"]

        await ws.send(json.dumps({"id": 2, "cmd": "body show Hello from the panel"}))
        assert (await recv_type(ws, "result"))["ok"]

        await ws.send(json.dumps({"id": 3, "cmd": "head 10 0"}))  # no head connected
        assert not (await recv_type(ws, "result"))["ok"]

        for word in ("help", "Hilfe"):  # the command list, without quit (it cannot run here)
            await ws.send(json.dumps({"id": 5, "cmd": word}))
            result = await recv_type(ws, "result")
            assert result["ok"] and "camera what" in result["text"] and "\nquit" not in result["text"]
        await ws.send(json.dumps({"id": 6, "cmd": "help timer"}))
        assert (await recv_type(ws, "result"))["text"].startswith("timer [MIN")

        for bad in ("quit", "fly away", "x" * 700):
            await ws.send(json.dumps({"id": 4, "cmd": bad}))
            assert not (await recv_type(ws, "result"))["ok"]


def test_random_password_when_none_configured(server):
    p = WebPanel(WebConfig(password=None), server, CommandRunner(server))
    assert p.auth.generated is not None and len(p.auth.generated) >= 12
    assert p.auth.generated.isalnum()  # nothing a copy-paste can mangle
    assert p.auth.check_password(p.auth.generated) == "ok"


async def test_change_password_and_log_out_everywhere(panel):
    async with connect(f"ws://127.0.0.1:{panel.port}/ws", additional_headers=ws_headers(panel)) as ws:
        await ws.send(
            json.dumps({"type": "login_password", "id": 1, "current": "nope", "new": "long enough"})
        )
        assert not (await recv_type(ws, "result"))["ok"]
        await ws.send(json.dumps({"type": "login_password", "id": 2, "current": PASSWORD, "new": "short"}))
        assert "8" in (await recv_type(ws, "result"))["text"]
        await ws.send(
            json.dumps({"type": "login_password", "id": 3, "current": PASSWORD, "new": "a new secret"})
        )
        assert (await recv_type(ws, "result"))["ok"]
    assert panel.auth.check_password("a new secret") == "ok"
    old = panel.auth.session()
    async with connect(f"ws://127.0.0.1:{panel.port}/ws", additional_headers=ws_headers(panel)) as ws:
        await ws.send(json.dumps({"type": "logout_all", "id": 4}))
        assert (await recv_type(ws, "result"))["ok"]
    assert not panel.auth.valid_session(old)
