"""The body camera on the Pi (2026-12-04): fetching a picture, what is this?, scan, the triggers."""

from __future__ import annotations

import pytest

from companion import camera as cam
from companion.audio.commands import CommandContext, match_command, run_command
from companion.audio.listening import ListenService
from companion.audio.stt import WhisperStt
from companion.cli import CommandError, parse_command

JPEG = b"\xff\xd8\xff\xe0" + b"\0" * 100


class _Session:
    peer = ("192.168.1.12", 50000)


class _Body(tuple):
    """(answers, asked), plus .keys: the camera key each request carried."""

    keys: list

    def __new__(cls, answers, asked, keys):  # type: ignore[no-untyped-def]
        self = super().__new__(cls, (answers, asked))
        self.keys = keys
        return self


@pytest.fixture
def body(server, monkeypatch):
    """The body as the Pi sees it: a session, and its HTTP answers (by path)."""
    answers: dict[str, tuple[int, bytes]] = {"/api/status": (200, b'{"camera":"MIPI-CSI"}')}
    asked: list[str] = []
    keys: list[str | None] = []

    def fake_get(url: str, timeout: float, key: str | None = None) -> tuple[int, bytes]:
        path = url.split(":80", 1)[1]
        asked.append(path)
        keys.append(key)
        if path.startswith("/api/camera") and key is None:
            return 401, b""  # the body's camera routes need the key (2026-12-05)
        return answers.get(path, (0, b""))

    monkeypatch.setattr(cam, "_get", fake_get)
    monkeypatch.setattr(server, "session", lambda role: _Session())
    return _Body(answers, asked, keys)


async def test_a_picture_or_why_not(server, body) -> None:
    answers, _ = body
    c = cam.BodyCamera(server)
    await c.refresh()
    assert c.available and c.sensor == "MIPI-CSI"
    answers["/api/camera.jpg"] = (200, JPEG)
    pic = await c.snapshot()
    assert pic.is_image and pic.data == JPEG and pic.block["source"]["media_type"] == "image/jpeg"
    for code, kind in ((403, "privacy"), (503, "busy"), (0, "offline"), (500, "failed")):
        answers["/api/camera.jpg"] = (code, b"")
        with pytest.raises(cam.CameraError) as exc:
            await c.snapshot()
        assert exc.value.kind == kind
    answers["/api/status"] = (200, b'{"camera":"none"}')
    answers["/api/camera.jpg"] = (503, b"")
    with pytest.raises(cam.CameraError) as exc:
        await c.snapshot()
    assert exc.value.kind == "none" and not c.available


class _Brain:
    busy = False
    emotions = False
    last: dict = {}  # noqa: RUF012

    def __init__(self, answer: list[str]) -> None:
        self.answer = answer
        self.asked: list[tuple[str, dict]] = []

    async def stream(self, text: str, lang: str, **extra):  # type: ignore[no-untyped-def]
        self.asked.append((text, extra))
        for piece in self.answer:
            yield piece

    def take_notice(self) -> None:
        return None


async def test_what_is_this_and_scan(server, body, tmp_path) -> None:
    answers, _ = body
    answers["/api/camera.jpg?aim=3"] = (200, JPEG)  # the viewfinder on the body first
    said: list[str] = []
    streamed: list[list[str]] = []

    async def say(text: str, lang: str = "en") -> None:
        said.append(text)

    async def say_stream(sentences, lang: str) -> bool:  # type: ignore[no-untyped-def]
        streamed.append([s async for s in sentences])
        return True

    svc = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake", say=say)
    svc.say_stream = say_stream
    svc.camera = cam.BodyCamera(server)
    svc.brain = _Brain(["It is a red mug with a cat on it."])
    assert "spoken" in await svc.look("what", "en")
    prompt, extra = svc.brain.asked[0]
    assert "your own camera" in prompt and extra["attachments"][0].data == JPEG
    assert streamed == [["It is a red mug with a cat on it."]]

    svc.brain = _Brain(
        [
            "# Invoice\n\nTotal: 42 EUR. Due on Friday. ",
            "Zusammenfassung: Eine Rechnung über 42 Euro. ",
            "Sie ist am Freitag fällig.",
        ]
    )
    said.clear()
    assert "scanned" in await svc.look("scan", "de")
    assert said == ["Moment, ich schaue.", "Eine Rechnung über 42 Euro. Sie ist am Freitag fällig."]
    assert svc.brain.asked[0][1]["typed"] == "screen"  # the whole text on the page, not spoken

    answers["/api/camera.jpg?aim=3"] = (403, b"")  # privacy: it says why, and asks nothing
    svc.brain = _Brain(["never"])
    assert "no picture" in await svc.look("what", "en")
    assert said[-1].startswith("Privacy is on") and svc.brain.asked == []


async def test_the_voice_and_console_triggers() -> None:
    assert match_command("What is this?").intent == "camera_what"
    assert match_command("Lies mir das vor.").intent == "camera_scan"
    assert match_command("Was siehst du?").intent == "camera_see"  # the head camera since 2026-12-06
    looked: list[tuple[str, str]] = []

    async def look(kind: str, lang: str) -> str:
        looked.append((kind, lang))
        return "ok"

    m = match_command("scan this")
    assert await run_command(m, "en", CommandContext(look=look)) == ""
    assert looked == [("scan", "en")]
    assert await run_command(m, "en", CommandContext()) is None  # no camera: ordinary talk
    assert parse_command("camera what de").args == ("what", "de")
    assert parse_command("camera snap").args == ("snap", None)
    with pytest.raises(CommandError):
        parse_command("camera film")


async def test_the_viewfinder_and_the_live_view_target(server, body) -> None:
    answers, asked = body
    answers["/api/camera.jpg?aim=3"] = (200, JPEG)
    c = cam.BodyCamera(server)
    await c.refresh()
    assert c.live_target() == ("192.168.1.12", 80, c.key, None)
    pic = await c.snapshot(aim_s=3)
    assert pic.data == JPEG and asked[-1] == "/api/camera.jpg?aim=3"
    answers["/api/camera.jpg?aim=5"] = (200, JPEG)
    await c.snapshot(aim_s=9)  # at most 5 s of aiming
    assert asked[-1] == "/api/camera.jpg?aim=5"
    answers["/api/status"] = (200, b'{"camera":"none"}')
    await c.refresh(force=True)
    assert c.live_target() is None


async def test_resolution_and_countdown(server, body, tmp_path) -> None:
    answers, asked = body
    answers["/api/status"] = (
        200,
        b'{"camera":"SC2336","camera_sizes":["1920x1080","1280x720"],"camera_size":"1280x720"}',
    )
    answers["/api/camera/size?set=1920x1080"] = (200, b"ok")
    c = cam.BodyCamera(server, tmp_path / "camera.json")
    assert c.countdown == 3
    await c.refresh()
    assert c.sizes == ["1920x1080", "1280x720"] and c.size == "1280x720"
    assert "1920x1080" in await c.set_size("1920x1080") and asked[-1] == "/api/camera/size?set=1920x1080"
    assert "has 1920x1080, 1280x720" in await c.set_size("640x480")
    assert "5 s" in c.set_countdown(5) and "0 to 5" in c.set_countdown(9)
    assert cam.BodyCamera(server, tmp_path / "camera.json").countdown == 5  # saved
    assert "no countdown" in c.set_countdown(0)
    assert parse_command("camera size 1920x1080").args == ("size", "1920x1080")
    assert parse_command("camera countdown off").args == ("countdown", 0)
    assert parse_command("camera countdown 2").args == ("countdown", 2)


class _Secrets:
    def __init__(self) -> None:
        self.values: dict[str, str] = {}

    def get(self, name: str) -> str | None:
        return self.values.get(name)

    def set(self, name: str, value: str) -> None:
        self.values[name] = value


async def test_the_camera_key(server, body, monkeypatch) -> None:
    """Made once, kept in the secret store, sent on every camera request and to the body."""
    answers, _ = body
    store = _Secrets()
    c = cam.BodyCamera(server, secret_store=store)
    key = c.key
    assert len(key) == 32 and all(ch in "0123456789abcdef" for ch in key)
    assert store.values["camera_key"] == key and c.key == key  # kept
    assert cam.BodyCamera(server, secret_store=store).key == key  # the next start uses it too
    await c.refresh()
    answers["/api/camera.jpg"] = (200, JPEG)
    await c.snapshot()
    assert set(body.keys[1:]) == {key}  # every camera request carried it (not the status)

    sent: list[tuple[str, dict]] = []

    async def request(msg_type, timeout=None, *, to=None, **fields):  # type: ignore[no-untyped-def]
        sent.append((msg_type, fields))
        return {"type": "ack", "ok": True}

    monkeypatch.setattr(server, "request", request, raising=False)
    await c.send_key()
    assert sent == [("camera_key", {"key": key})]

    answers["/api/camera.jpg"] = (401, b"")  # the body lost it: locked, and it is sent again
    with pytest.raises(cam.CameraError) as exc:
        await c.snapshot()
    assert exc.value.kind == "locked"
    for task in list(c._tasks):
        await task
    assert len(sent) == 2
