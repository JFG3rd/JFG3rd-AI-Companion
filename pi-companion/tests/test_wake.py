"""A poke wakes a sleepy robot (stackchan/wake.py)."""

from __future__ import annotations

import asyncio
from types import SimpleNamespace
from typing import Any

from companion.stackchan.protocol import MsgType, Role
from companion.stackchan.wake import WakeOnPoke


class FakeServer:
    def __init__(self) -> None:
        self.mood: tuple[str, float] = ("neutral", 0.7)
        self.mood_seq = 0
        self.state = SimpleNamespace(last_state={})
        self.sent: list[tuple[str, dict[str, Any]]] = []

    async def broadcast(
        self, msg_type: str, roles: tuple[Role, ...] | None = None, **fields: Any
    ) -> list[Role]:
        if msg_type == MsgType.EMOTION and roles is None:
            self.mood = (fields["name"], fields["intensity"])
            self.mood_seq += 1
        self.sent.append((msg_type, fields))
        return [Role.HEAD, Role.BODY]


def names(server: FakeServer) -> list[str]:
    return [f["name"] for t, f in server.sent if t == MsgType.EMOTION]


async def test_awake_robot_ignores_pokes() -> None:
    server = FakeServer()
    wake = WakeOnPoke(server, hold_s=0.01)
    wake.on_touch(Role.BODY, {"gesture": "tap", "region": "heart"})
    await asyncio.sleep(0.05)
    assert server.sent == []


async def test_sleepy_mood_wakes_surprised_then_neutral() -> None:
    server = FakeServer()
    server.mood = ("sleepy", 0.8)
    wake = WakeOnPoke(server, hold_s=0.01)
    wake.on_touch(Role.BODY, {"gesture": "tap", "region": "torso"})
    wake.on_touch(Role.BODY, {"gesture": "tap", "region": "torso"})  # again while waking: nothing more
    await asyncio.sleep(0.05)
    assert names(server) == ["surprised", "neutral"]
    assert not wake.sleepy()


async def test_drowsy_head_wakes_on_a_face_poke() -> None:
    server = FakeServer()
    server.state.last_state = {"idle": "asleep"}
    wake = WakeOnPoke(server, hold_s=0.01)
    assert wake.sleepy()
    wake.on_touch(Role.HEAD, {"gesture": "tap", "region": "face"})
    await asyncio.sleep(0.05)
    assert names(server) == ["surprised", "neutral"]


async def test_a_new_emotion_meanwhile_is_kept() -> None:
    server = FakeServer()
    server.mood = ("sleepy", 0.8)
    wake = WakeOnPoke(server, hold_s=0.05)
    wake.on_touch(Role.BODY, {"gesture": "tap", "region": "heart"})
    await asyncio.sleep(0.01)
    await server.broadcast(MsgType.EMOTION, name="happy", intensity=0.7)
    await asyncio.sleep(0.1)
    assert names(server) == ["surprised", "happy"]


async def test_the_server_passes_both_screens_pokes_and_keeps_the_mood(server) -> None:
    touched: list[tuple[str, str]] = []
    server.on_touch = lambda role, msg: touched.append((role.value, msg["region"]))
    assert server._on_head_message({"type": "touch", "gesture": "tap", "region": "face", "x": 1, "y": 2})
    assert server._on_body_message({"type": "touch", "gesture": "tap", "region": "heart", "x": 3, "y": 4})
    assert touched == [("head", "face"), ("body", "heart")]
    seq = server.mood_seq
    await server.broadcast(MsgType.EMOTION, name="sleepy", intensity=0.9)
    assert server.mood == ("sleepy", 0.9) and server.mood_seq == seq + 1
    await server.broadcast(MsgType.EMOTION, roles=(Role.BODY,), name="happy", intensity=0.5)
    assert server.mood == ("sleepy", 0.9)  # only what every device got counts
