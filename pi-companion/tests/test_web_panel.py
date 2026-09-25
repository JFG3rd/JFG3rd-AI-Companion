"""Control panel (companion/web): HTTP auth, static files, live channel, commands."""

from __future__ import annotations

import asyncio
import base64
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
    yield p
    await p.stop()


async def http_get(port: int, path: str, password: str | None = PASSWORD) -> tuple[int, bytes]:
    reader, writer = await asyncio.open_connection("127.0.0.1", port)
    auth = ""
    if password is not None:
        auth = "Authorization: Basic " + base64.b64encode(f"me:{password}".encode()).decode() + "\r\n"
    writer.write(f"GET {path} HTTP/1.1\r\nHost: x\r\n{auth}\r\n".encode())
    await writer.drain()
    head = await reader.readuntil(b"\r\n\r\n")
    status = int(head.split()[1])
    length = next(
        (
            int(line.split(b":")[1])
            for line in head.split(b"\r\n")
            if line.lower().startswith(b"content-length")
        ),
        0,
    )
    body = await reader.readexactly(length) if length else b""
    writer.close()
    return status, body


def token_from(page: bytes) -> str:
    marker = b'window.SESSION_TOKEN = "'
    start = page.index(marker) + len(marker)
    return page[start : page.index(b'"', start)].decode()


async def recv_type(ws, msg_type: str) -> dict:
    while True:
        msg = json.loads(await asyncio.wait_for(ws.recv(), timeout=3))
        if msg["type"] == msg_type:
            return msg


async def test_page_needs_the_password(panel):
    assert (await http_get(panel.port, "/", password=None))[0] == 401
    assert (await http_get(panel.port, "/", password="wrong"))[0] == 401
    status, page = await http_get(panel.port, "/")
    assert status == 200
    assert b"__SESSION_TOKEN__" not in page and len(token_from(page)) > 20


async def test_static_files_and_no_traversal(panel):
    status, js = await http_get(panel.port, "/app.js")
    assert status == 200 and b"WebSocket" in js
    assert (await http_get(panel.port, "/../server.py"))[0] == 404
    assert (await http_get(panel.port, "/nope.txt"))[0] == 404


async def test_ws_refuses_a_wrong_token(panel):
    with pytest.raises(InvalidStatus):
        async with connect(f"ws://127.0.0.1:{panel.port}/ws?token=guess"):
            pass


async def test_live_state_and_commands(panel, fake_body):
    _, page = await http_get(panel.port, "/")
    async with connect(f"ws://127.0.0.1:{panel.port}/ws?token={token_from(page)}") as ws:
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

        for bad in ("quit", "fly away", "x" * 700):
            await ws.send(json.dumps({"id": 4, "cmd": bad}))
            assert not (await recv_type(ws, "result"))["ok"]


def test_random_password_when_none_configured(server):
    p = WebPanel(WebConfig(password=None), server, CommandRunner(server))
    assert len(p.password) >= 12
    assert p.password.isalnum()  # nothing a copy-paste can mangle


async def test_password_ignores_surrounding_whitespace(panel):
    assert (await http_get(panel.port, "/", password=f" {PASSWORD} \n"))[0] == 200
    assert (await http_get(panel.port, "/", password=PASSWORD[:-1]))[0] == 401
