import asyncio
from types import SimpleNamespace

import pytest

from companion.audio.commands import match_command
from companion.camera import BodyCamera, CameraError
from companion.cli import CommandError, parse_command
from companion.stackchan.privacy import PrivacyMirror
from companion.stackchan.protocol import MsgType, Role


class Server:
    def __init__(self, body_state=None, head=True, body=True):
        self.body = SimpleNamespace(last_body_state=body_state or {}, privacy=False)
        self._sessions = {Role.HEAD: object() if head else None, Role.BODY: object() if body else None}
        self.sent = []

    def session(self, role):
        return self._sessions[role]

    async def request(self, msg_type, timeout=None, *, to=Role.HEAD, **fields):
        self.sent.append((msg_type, to, fields))
        return {"ok": True}


def test_privacy_mirror_fails_closed_and_follows():
    async def run():
        server = Server(body_state={})  # no body_state yet: unknown
        m = PrivacyMirror(server)
        await m.tell()
        assert server.sent[-1] == (MsgType.PRIVACY, Role.HEAD, {"on": True})
        server.body.last_body_state = {"privacy": False}
        await m.tell()
        assert server.sent[-1][2] == {"on": False}
        server.body.privacy = True  # the body's privacy message, before the next body_state
        assert m.wanted() is True
        server._sessions[Role.BODY] = None  # the body went away: on
        assert m.wanted() is True

    asyncio.run(run())


def test_privacy_mirror_no_head_sends_nothing():
    async def run():
        server = Server(head=False)
        await PrivacyMirror(server).tell()
        assert server.sent == []

    asyncio.run(run())


def test_head_camera_key_goes_to_the_head():
    async def run():
        server = Server()
        cam = BodyCamera(server, None, role=Role.HEAD)
        await cam.send_key()
        assert server.sent[-1][0] == MsgType.CAMERA_KEY and server.sent[-1][1] is Role.HEAD
        assert cam.name == "head"

    asyncio.run(run())


def test_head_camera_offline_message():
    server = Server(head=False)
    cam = BodyCamera(server, None, role=Role.HEAD)
    with pytest.raises(CameraError) as e:
        asyncio.run(cam.snapshot(aim_s=3))
    assert e.value.kind == "offline" and "head" in str(e.value)


def test_voice_what_do_you_see_uses_the_head():
    assert match_command("what do you see").intent == "camera_see"
    assert match_command("was siehst du").intent == "camera_see"
    assert match_command("what is this").intent == "camera_what"
    assert match_command("can you see me").intent == "radar_where"


def test_cli_camera_head():
    assert parse_command("camera head see").args == ("head_see", None)
    assert parse_command("camera head see de").args == ("head_see", "de")
    assert parse_command("camera head snap").args == ("head_snap", None)
    with pytest.raises(CommandError):
        parse_command("camera head what")
