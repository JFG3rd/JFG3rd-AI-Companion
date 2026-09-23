"""End-to-end: pi-companion server <-> simulated StackChan over a real WebSocket."""

import asyncio
import json

import pytest
from websockets.asyncio.client import connect

from companion.cli import CommandRunner, parse_command
from companion.sim.fake_stackchan import FakeStackChan
from companion.stackchan.protocol import MsgType


async def run_cli(server, line: str) -> str:
    return await CommandRunner(server, server.latency).run(parse_command(line))


async def test_handshake(server, fake):
    assert server.state.session
    assert server.state.device is not None
    assert server.state.device.firmware == "0.1.0-sim"
    assert "radar_ld2450" in server.state.device.caps
    assert fake.fake.hello_ack["accepted"] is True
    assert fake.fake.hello_ack["proto"] == 1


async def test_telemetry_arrives(server, fake):
    await asyncio.sleep(1.2)
    assert server.state.radar.latest is not None
    assert server.state.radar.updates >= 3  # ~5 Hz while occupied
    assert server.state.radar.active is not None
    assert server.state.last_state.get("owner") == "AUTO_TRACK"
    assert server.state.last_diag["radar"]["status"] == "OK"


async def test_ping_rtt_and_latency_log(server, fake, tmp_path):
    rtt = await server.ping()
    assert 0 <= rtt < 1000
    assert server.state.rtt_ms == rtt
    assert "stackchan_rtt" in server.latency.summary()
    lines = (tmp_path / "latency.jsonl").read_text().splitlines()
    events = {json.loads(line)["event"] for line in lines}
    assert {"stackchan_connected", "stackchan_rtt"} <= events


async def test_stackchan_initiated_ping_is_answered(server, fake):
    await asyncio.sleep(0.6)  # fake pings every 0.2 s
    assert fake.fake.rtt_ms is not None


async def test_cli_commands_reach_stackchan(server, fake):
    sim = fake.fake
    assert await run_cli(server, "look 0.3 -0.1") == "ok: MANUAL_GAZE"
    assert sim.owner == "MANUAL_GAZE"
    assert sim.gaze == (0.3, -0.1)

    assert await run_cli(server, "head 15 8 0.4") == "ok: MANUAL_HEAD"
    assert sim.owner == "MANUAL_HEAD"
    assert sim.head == (15.0, 8.0)

    assert await run_cli(server, "auto") == "ok: AUTO_TRACK"
    assert sim.owner == "AUTO_TRACK"

    assert await run_cli(server, "selftest") == "ok: servo self-test running"
    assert await run_cli(server, "selftest") == "refused: busy_or_suspended"
    assert sim.selftest_active

    diag = json.loads(await run_cli(server, "diag"))
    assert diag["radar"]["status"] == "OK"
    assert (await run_cli(server, "ping")).startswith("rtt ")
    assert "session" in await run_cli(server, "status")
    types = [m["type"] for m in sim.received]
    assert {"look", "head", "auto", "selftest", "get_diag", "ping"} <= set(types)


async def test_cli_reports_not_connected(server):
    assert await run_cli(server, "look 0 0") == "StackChan is not connected"


async def test_unknown_types_do_not_disconnect(server, fake):
    await server.send(MsgType.EMOTION, valence=0.7, arousal=0.4)  # reserved type
    reply = await server.request("teleport", where="moon")  # completely unknown
    assert reply["ok"] is False and reply["error"] == "unsupported"
    assert await run_cli(server, "auto") == "ok: AUTO_TRACK"  # link still alive
    assert server.state.connected


async def test_server_ignores_malformed_and_unknown_from_stackchan(server, fake):
    # A second, raw client: garbage must not crash the server or kill the session.
    url = f"ws://127.0.0.1:{server.port}/stackchan"
    async with connect(url) as raw:
        await raw.send("{not json")
        await raw.send('{"v":1,"type":"from_the_future","x":1}')
        await raw.send(
            '{"v":1,"type":"hello","seq":1,"t_ms":0,"device_id":"raw","fw":"t",'
            '"proto_min":1,"proto_max":1,"extra":true}'
        )
        reply = json.loads(await asyncio.wait_for(raw.recv(), 2))
        while reply["type"] != "hello_ack":
            reply = json.loads(await asyncio.wait_for(raw.recv(), 2))
        assert reply["accepted"] is True
    assert server.state.device.device_id == "raw"  # newest connection won


async def test_protocol_mismatch_rejected(server):
    fake = FakeStackChan(f"ws://127.0.0.1:{server.port}/stackchan", proto_range=(2, 3))
    await asyncio.wait_for(fake.run(), timeout=5)  # server closes the connection
    assert fake.hello_ack["accepted"] is False
    assert fake.hello_ack["error"] == "protocol_mismatch"
    assert not server.state.session


async def test_wrong_path_rejected(server):
    with pytest.raises(Exception):  # noqa: B017 - connection refused/closed
        async with connect(f"ws://127.0.0.1:{server.port}/other") as ws:
            await asyncio.wait_for(ws.recv(), 2)


async def test_reconnect_after_disconnect(server, fake):
    fake.task.cancel()
    await asyncio.sleep(0.2)
    assert not server.state.connected
    assert server.state.radar.latest is None
    again = FakeStackChan(f"ws://127.0.0.1:{server.port}/stackchan", scenario="empty")
    task = asyncio.create_task(again.run())
    await server.wait_for_session(timeout=5)
    assert server.state.connections == 2
    await asyncio.sleep(1.1)
    assert server.state.radar.latest is not None and server.state.radar.latest.targets == 0
    task.cancel()
