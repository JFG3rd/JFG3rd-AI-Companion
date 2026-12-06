import asyncio
from types import SimpleNamespace

from companion.camera_live import Frame, PartParser
from companion.cli import parse_command
from companion.stackchan.protocol import MsgType, Role
from companion.vision.faces import Face, FaceFinder, face_fields, make_detector, parse_stamp, pick


class Detector:
    name = "fake"

    def __init__(self, faces):
        self.faces = faces
        self.calls = 0

    def detect(self, jpeg):
        self.calls += 1
        return self.faces


class Relay:
    def __init__(self):
        self.watching = []
        self.left = []

    def watch(self, send, ended):
        v = SimpleNamespace(send=send, ended=ended)
        self.watching.append(v)
        return v

    async def leave(self, v):
        self.left.append(v)


class Server:
    def __init__(self):
        self.state = SimpleNamespace(
            last_state={"owner": "AUTO_TRACK", "attention": {"enabled": True}},
            radar=SimpleNamespace(occupied=True),
        )
        self.head = SimpleNamespace(trusted=True)
        self.sent = []

    def session(self, role):
        return self.head if role is Role.HEAD else None

    async def send(self, msg_type, *, to=Role.HEAD, **fields):
        self.sent.append((msg_type, to, fields))


def frame(stamp="5.5,-2.0,1234"):
    f = Frame(b"\xff\xd8jpeg")
    f.head = {"x-head": stamp} if stamp else {}
    return f


def test_part_parser_keeps_headers():
    p = PartParser()
    data = b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: 4\r\nX-Head: 1.0,2.0,3\r\n\r\nabcd\r\n"
    (f,) = p.feed(data)
    assert bytes(f) == b"abcd" and f.head["x-head"] == "1.0,2.0,3"
    assert parse_stamp(f.head) == (1.0, 2.0, 3)
    assert parse_stamp({"x-head": "garbled"}) is None
    assert parse_stamp({}) is None


def test_pick_and_fields():
    small = Face(0.2, 0.5, 0.1, 0.12, 0.9)
    big = Face(0.75, 0.25, 0.3, 0.35, 0.8)
    assert pick([small, big]) is big
    assert pick([]) is None
    f = face_fields(big, (5.5, -2.0, 1234))
    assert f == {
        "seen": True,
        "x": 0.5,
        "y": -0.5,
        "size": 0.3,
        "score": 0.8,
        "yaw": 5.5,
        "pitch": -2.0,
        "ms": 1234,
    }
    assert face_fields(None, (0, 0, 0)) == {"seen": False}


def test_runs_only_when_wanted_and_stops_after_a_while():
    async def run():
        server, relay = Server(), Relay()
        clock = [0.0]
        privacy_off = [True]
        ff = FaceFinder(server, relay, lambda: privacy_off[0], Detector([]), clock=lambda: clock[0])
        await ff.step()
        assert len(relay.watching) == 1 and ff.status()["running"]
        server.state.radar.occupied = False  # nobody near
        await ff.step()
        assert ff.status()["running"] and ff.why == "nobody near (radar)"
        clock[0] += 11
        await ff.step()
        assert not ff.status()["running"] and len(relay.left) == 1
        assert server.sent[-1] == (MsgType.FACE, Role.HEAD, {"seen": False})
        server.state.radar.occupied = True
        await ff.step()
        assert ff.status()["running"]
        privacy_off[0] = False  # privacy: stops at once
        await ff.step()
        assert not ff.status()["running"] and ff.why == "privacy is on"

    asyncio.run(run())


def test_not_following_or_not_paired_or_off():
    server, relay = Server(), Relay()
    ff = FaceFinder(server, relay, lambda: True, Detector([]))
    server.state.last_state = {"owner": "MANUAL_HEAD", "attention": {"enabled": True}}
    assert ff.wanted() == (False, "the head is not following people")
    server.state.last_state = {"owner": "AUTO_TRACK", "attention": {"enabled": True}}
    server.head.trusted = False
    assert ff.wanted()[0] is False
    server.head.trusted = True
    ff.enabled = False
    assert ff.wanted() == (False, "off")
    assert FaceFinder(server, relay, lambda: True, None, "no model").wanted() == (False, "no model")


def test_frame_to_face_message():
    async def run():
        server, relay = Server(), Relay()
        det = Detector([Face(0.75, 0.5, 0.25, 0.3, 0.95)])
        ff = FaceFinder(server, relay, lambda: True, det)
        await ff.step()
        await relay.watching[0].send(frame())
        assert det.calls == 1
        msg, to, fields = server.sent[-1]
        assert msg == MsgType.FACE and to is Role.HEAD
        assert fields["seen"] and fields["x"] == 0.5 and fields["yaw"] == 5.5 and fields["ms"] == 1234
        await relay.watching[0].send(frame(stamp=None))  # an older head: no stamp, nothing sent
        assert det.calls == 1

    asyncio.run(run())


def test_settings_saved(tmp_path):
    path = tmp_path / "vision.json"
    ff = FaceFinder(Server(), Relay(), lambda: True, Detector([]), settings_path=path)
    ff.set_enabled(False)
    assert FaceFinder(Server(), Relay(), lambda: True, Detector([]), settings_path=path).enabled is False


def test_make_detector_reasons(tmp_path):
    assert make_detector("hailo", tmp_path / "x.onnx", 0.7)[0] is None
    det, why = make_detector("cpu", tmp_path / "missing.onnx", 0.7)
    assert det is None and "get_vision.sh" in why


def test_cli_vision():
    assert parse_command("vision").args == ("status",)
    assert parse_command("vision faces off").args == ("off",)
