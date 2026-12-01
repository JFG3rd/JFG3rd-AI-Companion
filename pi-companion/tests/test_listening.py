"""The listening service: modes, settings, the Talk key without a voice link."""

from __future__ import annotations

import asyncio
import json

from companion.audio.listening import ListenService
from companion.audio.stt import WhisperStt
from companion.cli import parse_command


async def test_modes_are_saved_and_checked(server, tmp_path) -> None:
    settings = tmp_path / "listen.json"
    svc = ListenService(server, WhisperStt(tmp_path / "stt"), settings, tmp_path / "wake")
    assert svc.mode == "tap"
    assert "must be one of" in await svc.set_mode("sometimes")
    assert await svc.set_mode("always") == "listening mode: always"
    assert json.loads(settings.read_text())["mode"] == "always"
    # The wake phrase needs its models: without them it says so and keeps the mode.
    assert "can't run" in await svc.set_mode("wake")
    assert svc.mode == "always"
    again = ListenService(server, WhisperStt(tmp_path / "stt"), settings, tmp_path / "wake")
    assert again.mode == "always"  # survives a restart
    await svc.set_mode("tap")
    status = svc.status()
    assert status["mode"] == "tap" and status["state"] == "idle" and status["history"] == []
    assert "mode tap" in svc.describe()


async def test_talk_key_without_the_voice_link_reports_it(server, tmp_path) -> None:
    svc = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake")
    svc.on_button("privacy", "click")  # other keys: nothing
    assert svc._once_task is None
    svc.on_button("talk", "click")
    await asyncio.wait_for(svc._once_task, 2)
    assert "audio link" in (svc.last_error or "")


def test_listen_mode_parsing() -> None:
    assert parse_command("listen mode always").args == ("mode", "always")
    assert parse_command("listen status").args == ("status",)


async def test_the_body_hears_the_listening_state(server, fake_body, tmp_path) -> None:
    svc = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake")
    body = fake_body.fake
    svc.start()
    try:
        async with asyncio.timeout(3):
            while body.listen_state is None:  # noqa: ASYNC110 - the sim body's own task fills it
                await asyncio.sleep(0.02)
        assert (body.listen_state["state"], body.listen_state["mode"]) == ("idle", "tap")
        svc.state = "thinking"
        async with asyncio.timeout(3):
            while body.listen_state["state"] != "thinking":  # noqa: ASYNC110
                await asyncio.sleep(0.02)
    finally:
        await svc._stop_loop()
        svc._announce_task.cancel()


async def test_what_is_heard_stays_out_of_the_log_by_default(server, tmp_path) -> None:
    settings = tmp_path / "l.json"
    svc = ListenService(server, WhisperStt(tmp_path / "stt"), settings, tmp_path / "wake")
    assert svc.log_text is False and svc.status()["log_text"] is False
    assert "also goes into the log" in svc.set_log_text(True)
    again = ListenService(server, WhisperStt(tmp_path / "stt"), settings, tmp_path / "wake")
    assert again.log_text is True
    assert parse_command("listen log off").args == ("log", "off")


async def test_a_tap_on_the_heads_top_is_the_talk_key(server) -> None:
    pressed: list[tuple[str, str]] = []
    server.on_button = lambda key, action, source: pressed.append((key, action, source.value))
    assert server._on_head_message({"type": "button", "key": "talk", "action": "click"})
    assert pressed == [("talk", "click", "head")]


async def test_a_head_tap_never_stops_listening(server, tmp_path) -> None:
    from companion.stackchan.protocol import Role

    svc = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake")
    running = asyncio.get_running_loop().create_future()  # stands in for a sentence being heard
    svc._once_task = asyncio.ensure_future(running)
    svc._once_started = 0.0  # long ago: a body click would stop it now
    svc.on_button("talk", "click", Role.HEAD)
    await asyncio.sleep(0)
    assert not svc._once_task.cancelled()
    svc.on_button("talk", "click", Role.BODY)
    await asyncio.sleep(0)
    assert svc._once_task.cancelled()


async def test_wake_phrases_are_the_installed_models(server, tmp_path) -> None:
    wake = tmp_path / "wake"
    wake.mkdir()
    for name in ("hey_jarvis_v0.1", "alexa_v0.1", "melspectrogram", "embedding_model"):
        (wake / f"{name}.onnx").write_bytes(b"x" * 20000)
    (wake / "broken_v0.1.onnx").write_bytes(b"404")  # a failed download is not offered
    svc = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", wake)
    assert svc.wake_phrases() == ["alexa_v0.1", "hey_jarvis_v0.1"]
    status = svc.status()
    assert {"id": "alexa_v0.1", "name": "alexa"} in status["wake_phrases"]
    assert status["wake_phrase"] == "hey jarvis" and status["top_touch"] is None  # no head connected
    assert "no wake phrase 'hey robot'" in await svc.set_phrase("hey robot")
    assert svc.wake_model == "hey_jarvis_v0.1"


def test_phrase_and_touch_parsing() -> None:
    assert parse_command("listen phrase Hey Mycroft").args == ("phrase", "hey mycroft")
    assert parse_command("listen touch 14").args == ("touch", 14)
    for bad in ("listen touch 0", "listen touch 17", "listen touch 2.5", "listen touch", "listen phrase"):
        try:
            parse_command(bad)
        except Exception as exc:
            assert "listen" in str(exc)
        else:
            raise AssertionError(bad)


async def test_talk_is_ignored_while_privacy_is_on(server, tmp_path) -> None:
    from companion.stackchan.protocol import Role

    svc = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake")
    server.body.privacy = True
    svc.on_button("talk", "click", Role.HEAD)
    svc.on_button("talk", "click")
    assert svc._once_task is None  # nothing started, no "Listening..." card
