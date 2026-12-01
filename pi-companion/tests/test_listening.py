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
