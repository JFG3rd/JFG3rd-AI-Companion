"""Multi-device server: StackChan head + ESP32-P4 body display over one WebSocket path."""

import asyncio
import contextlib
import json

import pytest
from websockets.asyncio.client import connect
from websockets.exceptions import ConnectionClosed

from companion.cli import CommandRunner, parse_command
from companion.config import StackChanConfig
from companion.sim.fake_body import FakeBody
from companion.stackchan.protocol import MsgType, Role
from companion.stackchan.state import StackChanState
from companion.stackchan.websocket import DeviceServer, NotConnectedError


async def run_cli(server, line: str) -> str:
    return await CommandRunner(server, server.latency).run(parse_command(line))


def hello(device_id: str, role: str | None = None) -> str:
    msg = {"v": 1, "type": "hello", "seq": 1, "t_ms": 0, "device_id": device_id, "fw": "t", "proto_min": 1}
    msg["proto_max"] = 1
    if role is not None:
        msg["role"] = role
    return json.dumps(msg)


async def recv_type(ws, msg_type: str, timeout: float = 2.0) -> dict:
    while True:
        msg = json.loads(await asyncio.wait_for(ws.recv(), timeout))
        if msg["type"] == msg_type:
            return msg


async def until(predicate, timeout: float = 3.0) -> None:
    """Poll state that other tasks (server, simulators) update; tests only."""
    async with asyncio.timeout(timeout):
        while not predicate():  # noqa: ASYNC110 - polling foreign state is the point here
            await asyncio.sleep(0.02)


async def test_head_and_body_coexist(server, fake, fake_body):
    assert server.device(Role.HEAD).device_id == "stackchan-sim"
    assert server.device(Role.BODY).device_id == "body-sim"
    assert server.state.session and server.body.session
    assert fake.fake.hello_ack["role"] == "head"  # hello without a role = head
    assert fake_body.fake.hello_ack["role"] == "body"
    assert [s.role for s in server.sessions()] == [Role.HEAD, Role.BODY]


async def test_body_telemetry_stays_with_the_body(server, fake, fake_body):
    await until(lambda: server.body.last_body_state and server.state.radar.latest)
    assert server.body.last_body_state["screen"] == "body"
    assert server.body.privacy is False
    assert server.state.last_state.get("owner") == "AUTO_TRACK"
    assert "screen" not in server.state.last_state


async def test_unknown_role_rejected(server):
    fake = FakeBody(f"ws://127.0.0.1:{server.port}/stackchan", role="tail")
    await asyncio.wait_for(fake.run(), timeout=5)  # server closes the connection
    assert fake.hello_ack["accepted"] is False
    assert fake.hello_ack["error"] == "unknown_role"
    assert server.session(Role.BODY) is None


async def test_same_body_id_reconnect_fails_pending_request(server):
    url = f"ws://127.0.0.1:{server.port}/stackchan"
    async with connect(url) as stale:
        await stale.send(hello("body-sim", "body"))
        await recv_type(stale, "hello_ack")
        pending = asyncio.create_task(server.request(MsgType.DISPLAY_CLEAR, to=Role.BODY))
        await recv_type(stale, "display_clear")  # the stale body never answers

        fresh = FakeBody(url)
        task = asyncio.create_task(fresh.run())
        await asyncio.wait_for(fresh.session.wait(), 5)
        with pytest.raises(NotConnectedError, match="replaced"):
            await pending
        assert server.session(Role.BODY) is not None
        assert server.body.connections == 2
        task.cancel()
        with contextlib.suppress(asyncio.CancelledError):
            await task


async def test_new_body_replaces_old_body_head_untouched(server, fake, fake_body):
    other = FakeBody(f"ws://127.0.0.1:{server.port}/stackchan", device_id="body-2")
    task = asyncio.create_task(other.run())
    await asyncio.wait_for(other.session.wait(), 5)
    await until(lambda: server.device(Role.BODY).device_id == "body-2")
    await asyncio.wait_for(fake_body.task, 5)  # old body was closed by the server
    assert server.state.session and server.device(Role.HEAD).device_id == "stackchan-sim"
    task.cancel()
    with contextlib.suppress(asyncio.CancelledError):
        await task


async def test_silent_socket_closed_after_hello_timeout(tmp_path):
    cfg = StackChanConfig(listen_host="127.0.0.1", listen_port=0, hello_timeout_s=0.3)
    srv = DeviceServer(cfg, StackChanState())
    await srv.start()
    try:
        async with connect(f"ws://127.0.0.1:{srv.port}/stackchan") as ws:
            with pytest.raises(ConnectionClosed) as info:
                await asyncio.wait_for(ws.recv(), 2)
            assert info.value.rcvd.code == 1008
        assert srv.session(Role.HEAD) is None
    finally:
        await srv.stop()


async def test_emotion_broadcast_reaches_head_and_body(server, fake, fake_body):
    assert await run_cli(server, "emotion happy 0.8") == "emotion happy 0.8 sent to: head, body"
    await until(lambda: fake_body.fake.emotion == "happy" and fake.fake.emotion == "happy")
    assert fake_body.fake.intensity == pytest.approx(0.8)
    await until(lambda: server.body.last_body_state.get("emotion") == "happy")


async def test_emotion_broadcast_without_body(server, fake):
    assert await run_cli(server, "emotion curious") == "emotion curious 0.7 sent to: head"
    assert await server.broadcast(MsgType.EMOTION, roles=(Role.BODY,), name="sad") == []


async def test_emotion_with_nobody_connected(server):
    assert await run_cli(server, "emotion sad") == "no devices connected"


async def test_body_commands_need_the_body(server, fake):
    assert await run_cli(server, "body show hello") == "body is not connected"
    assert await run_cli(server, "ping body") == "body is not connected"


async def test_body_cards_and_status(server, fake_body):
    body = fake_body.fake
    assert await run_cli(server, "body show hello   world") == "ok: card shown"
    assert body.card["text"] == "hello   world"
    await until(lambda: server.body.last_body_state.get("screen") == "card")
    assert await run_cli(server, "body clear") == "ok: card cleared"
    assert body.card is None
    status = await run_cli(server, "body status")
    assert status.startswith("body:") and "privacy" in status
    assert "volume" in status and "muted" in status
    too_long = "x" * 481
    assert "longer than 480 bytes" in await run_cli(server, f"body show {too_long}")


async def test_unknown_card_kind_is_refused(server, fake_body):
    reply = await server.request(MsgType.DISPLAY_SHOW, to=Role.BODY, card="weather", text="sunny")
    assert reply["ok"] is False and reply["error"] == "unsupported_card"


async def test_keys_touch_and_privacy(server, fake_body):
    body = fake_body.fake
    await body.simulate_touch("heart", "tap")
    await body.simulate_button("talk", "click")
    await body.simulate_button("privacy", "click")
    await until(lambda: server.body.privacy is True and server.body.buttons == 2)
    assert server.body.touches == 1
    assert server.body.last_touch["region"] == "heart"
    snapshot = server.body.snapshot()
    assert snapshot["last_button"] == "privacy click"
    assert snapshot["privacy"] is True

    fake_body.task.cancel()
    await until(lambda: not server.body.connected)
    assert server.body.privacy is None  # unknown while the body is away


async def test_body_ping_and_latency(server, fake_body):
    reply = await run_cli(server, "ping body")
    assert reply.startswith("body: rtt ")
    assert server.body.rtt_ms is not None
    assert "body_rtt" in server.latency.summary()


async def test_ping_all_and_devices(server, fake, fake_body):
    lines = (await run_cli(server, "ping all")).splitlines()
    assert lines[0].startswith("head: rtt ") and lines[1].startswith("body: rtt ")
    devices = await run_cli(server, "devices")
    assert "stackchan-sim" in devices and "body-sim" in devices
    status = await run_cli(server, "status")
    assert "head:" in status and "body:" in status


async def test_body_disconnect_leaves_head_running(server, fake, fake_body):
    await until(lambda: server.state.radar.latest is not None)
    fake_body.task.cancel()
    await until(lambda: not server.body.connected)
    assert server.state.connected and server.state.session
    assert server.state.radar.latest is not None
    assert await run_cli(server, "auto") == "ok: AUTO_TRACK"
    devices = await run_cli(server, "devices")
    assert "body  body not connected" in devices


async def test_drop_during_send_does_not_leak_a_future_exception():
    """A connection lost while a request is still being sent must not leave an
    unretrieved exception behind ("Future exception was never retrieved")."""
    import gc
    import itertools

    from companion.stackchan.session import DeviceSession
    from companion.stackchan.state import BodyState, DeviceInfo

    gate = asyncio.Event()

    class SlowConn:
        remote_address = ("192.0.2.10", 1234)

        async def send(self, text):
            await gate.wait()
            raise ConnectionClosed(None, None)

    session = DeviceSession(
        SlowConn(),
        Role.BODY,
        DeviceInfo("body-x", "0.1.0", 1, role="body"),
        BodyState(),
        itertools.count(1),
        1.0,
    )
    loop = asyncio.get_running_loop()
    reported = []
    loop.set_exception_handler(lambda _loop, ctx: reported.append(ctx.get("message", "")))
    try:
        task = asyncio.create_task(session.ping())
        await asyncio.sleep(0)  # ping is now blocked inside send()
        session.mark_closed()
        session.fail_pending(NotConnectedError("body disconnected"))
        gate.set()
        with pytest.raises(NotConnectedError):
            await task
        del task
        gc.collect()
        await asyncio.sleep(0)
    finally:
        loop.set_exception_handler(None)
    assert not [m for m in reported if "never retrieved" in m]


def test_body_rotate_parsing():
    from companion.cli import CommandError

    assert parse_command("body rotate 90").args == ("rotate", 90)
    assert parse_command("body rotate 0").args == ("rotate", 0)
    for bad in ("body rotate", "body rotate 45", "body rotate portrait", "body rotate 90 1"):
        with pytest.raises(CommandError):
            parse_command(bad)


async def test_body_rotate_uses_the_body_console(server, fake_body):
    """`body rotate` saves through the body's settings API, then restarts it."""
    seen: list[tuple[str, str, bytes]] = []

    async def fake_console(reader, writer):
        head = await reader.readuntil(b"\r\n\r\n")
        method, path = head.split()[0].decode(), head.split()[1].decode()
        length = next(
            (
                int(line.split(b":")[1])
                for line in head.split(b"\r\n")
                if line.lower().startswith(b"content-length")
            ),
            0,
        )
        body = await reader.readexactly(length) if length else b""
        seen.append((method, path, body))
        writer.write(b"HTTP/1.1 200 OK\r\nContent-Length: 6\r\nConnection: close\r\n\r\nSaved.")
        await writer.drain()
        writer.close()

    console = await asyncio.start_server(fake_console, "127.0.0.1", 0)
    port = console.sockets[0].getsockname()[1]
    try:
        runner = CommandRunner(server, body_console_port=port)
        text = await runner.run(parse_command("body rotate 270"))
    finally:
        console.close()
        await console.wait_closed()
    assert text.startswith("ok: rotation 270 (portrait)")
    assert seen[0][:2] == ("PUT", "/api/settings")
    assert json.loads(seen[0][2]) == {"rotation": 270}
    assert seen[1][:2] == ("POST", "/reboot")


async def test_body_rotate_without_body(server):
    assert "not connected" in await CommandRunner(server).run(parse_command("body rotate 90"))


async def test_body_rotate_reports_a_refusal(server, fake_body):
    runner = CommandRunner(server, body_console_port=1)  # nothing listens there
    assert (await runner.run(parse_command("body rotate 90"))).startswith("refused")


def test_gesture_parsing():
    from companion.cli import CommandError

    assert parse_command("gesture tantrum").args == ("tantrum",)
    assert parse_command("gesture tantrum 0.5").args == ("tantrum", 0.5)
    assert parse_command("gesture thinking").args == ("thinking",)
    assert parse_command("emotion angry 0.9").args == ("angry", 0.9)
    for bad in ("gesture", "gesture wave", "gesture tantrum 2", "gesture tantrum x"):
        with pytest.raises(CommandError):
            parse_command(bad)


async def test_gesture_broadcast_reaches_the_body(server, fake, fake_body):
    runner = CommandRunner(server)
    text = await runner.run(parse_command("gesture tantrum 0.8"))
    assert text.startswith("gesture tantrum 0.8 sent to:")
    assert "head" in text and "body" in text
    await until(lambda: fake_body.fake.gestures == ["tantrum"])


async def test_head_only_gestures_skip_the_body(server, fake, fake_body):
    # M7 (2026-12-07): look_away is the head's alone. Since 2026-12-11 the body plays its part of tilt,
    # recoil and lean_in too (natural body movement).
    runner = CommandRunner(server)
    assert parse_command("gesture look_away").args == ("look_away",)
    assert await runner.run(parse_command("gesture look_away 0.6")) == "gesture look_away 0.6 sent to: head"
    for name in ("tilt", "recoil", "lean_in", "nod"):
        text = await runner.run(parse_command(f"gesture {name} 0.6"))
        assert text.startswith(f"gesture {name} 0.6 sent to:") and "body" in text
    await until(lambda: fake_body.fake.gestures == ["tilt", "recoil", "lean_in", "nod"])


async def test_hold_still_reaches_the_head_and_the_body(server, fake, fake_body, tmp_path):
    # 2026-12-07: "add a button to inhibit all head motion".
    from companion.audio.listening import ListenService
    from companion.audio.stt import WhisperStt

    assert parse_command("still on").args == ("on",)
    svc = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake")
    svc.start()
    try:
        assert await CommandRunner(server).run(parse_command("still on")) == "ok: the head holds still"
        assert fake.fake.still is True
        await until(lambda: (fake_body.fake.listen_state or {}).get("still") is True)
        await CommandRunner(server).run(parse_command("still off"))
        await until(lambda: fake_body.fake.listen_state.get("still") is False)
    finally:
        await svc._stop_loop()
        svc._announce_task.cancel()


async def test_gesture_with_nobody_connected(server):
    assert await CommandRunner(server).run(parse_command("gesture tantrum")) == "no devices connected"


def test_face_command_parsing():
    from companion.cli import CommandError

    assert parse_command("face color #f2c9a0").args == ("face", "#F2C9A0")
    assert parse_command("face features #3A2A20").args == ("features", "#3A2A20")
    assert parse_command("face brows off").args == ("brows", False)
    assert parse_command("face nose on").args == ("nose", "button")
    assert parse_command("face nose triangle").args == ("nose", "triangle")
    assert parse_command("face shape oval").args == ("shape", "oval")
    assert parse_command("face hair long").args == ("hair", "long")
    assert parse_command("face hair-color #3a2a20").args == ("hair_color", "#3A2A20")
    assert parse_command("face skin #F2C9A0").args == ("face", "#F2C9A0")
    assert parse_command("face reset").args == ("reset",)
    for bad in (
        "face",
        "face color red",
        "face color #12345",
        "face nose maybe",
        "face ears on",
        "face color",
    ):
        with pytest.raises(CommandError):
            parse_command(bad)


def test_face_style_fields_validate():
    from companion.stackchan.protocol import face_style_fields

    assert face_style_fields(face="#abcdef", brows=False) == {"face": "#ABCDEF", "brows": False}
    assert face_style_fields(reset=True) == {"reset": True}
    assert face_style_fields(shape="oval", hair="bun") == {"shape": "oval", "hair": "bun"}
    for bad in (
        {"face": "#12"},
        {"nose": "yes"},
        {"ears": "#000000"},
        {},
        {"shape": "cube"},
        {"brows": "on"},
    ):
        with pytest.raises(ValueError):
            face_style_fields(**bad)


async def test_face_colour_reaches_the_body_without_the_head(server, fake_body):
    text = await CommandRunner(server).run(parse_command("face color #F2C9A0"))
    assert "body follows the face" in text
    await until(lambda: fake_body.fake.skin == "#F2C9A0")
    # Only the skin matters to the body: a hair change is for the head alone.
    assert await CommandRunner(server).run(parse_command("face hair long")) == "head is not connected"


def test_body_look_parsing():
    from companion.cli import CommandError

    assert parse_command("body figure feminine").args == ("figure", "feminine")
    assert parse_command("body outfit dress").args == ("outfit", "dress")
    assert parse_command("body top #1fa59a").args == ("top", "#1FA59A")
    assert parse_command("body look reset").args == ("look", "reset")
    assert parse_command("face lashes on").args == ("lashes", True)
    assert parse_command("face lips #d0506a").args == ("lips", "#D0506A")
    for bad in ("body figure alien", "body outfit cape", "body top teal", "body look", "face lashes maybe"):
        with pytest.raises(CommandError):
            parse_command(bad)


async def test_body_look_reaches_the_body(server, fake_body):
    runner = CommandRunner(server)
    assert (await runner.run(parse_command("body figure feminine"))).startswith("ok")
    assert (await runner.run(parse_command("body outfit dress"))).startswith("ok")
    assert fake_body.fake.look == {"figure": "feminine", "outfit": "dress"}
    assert (await runner.run(parse_command("body look reset"))).startswith("ok")
    assert fake_body.fake.look == {}
    # The face background goes to the body as well.
    assert "body follows the face" in await runner.run(parse_command("face background #203040"))


def test_volume_max_parsing():
    from companion.cli import CommandError

    assert parse_command("volume max 60").args == ("max", 60)
    assert parse_command("volume 80").args == (80,)
    for bad in ("volume max 10", "volume max 101", "volume max"):
        with pytest.raises(CommandError):
            parse_command(bad)
