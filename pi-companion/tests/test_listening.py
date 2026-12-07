"""The listening service: modes, settings, the Talk key without a voice link."""

from __future__ import annotations

import asyncio
import json
from typing import ClassVar

from companion.audio.listening import ListenService
from companion.audio.stt import WhisperStt
from companion.cli import CommandRunner, parse_command
from companion.stackchan.protocol import Role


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
    assert {"id": "alexa_v0.1", "name": "alexa", "typed": False} in status["wake_phrases"]
    assert status["wake_phrase"] == "hey jarvis" and status["top_touch"] is None  # no head connected
    assert "needs a speech model" in await svc.set_phrase("hey robot")  # a typed phrase, but no Whisper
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


def test_a_typed_phrase_is_found_in_what_whisper_heard() -> None:
    from companion.audio.listening import match_phrase

    assert match_phrase("hey robot", "Hey robot.") == ""
    assert match_phrase("hey robot", "Hey, Robert!") == ""  # a small mishearing still counts
    assert match_phrase("hey robot", "Okay, hey robot, what time is it?") == "what time is it"
    assert match_phrase("hallo roboter", "Hallo Roboter, wie spät ist es?") == "wie spät ist es"
    assert match_phrase("hey robot", "We went to the market.") is None
    assert match_phrase("hey robot", "") is None
    assert match_phrase("hey robot", "Hey Bob.") is None


async def test_a_typed_phrase_becomes_the_wake_phrase(server, tmp_path) -> None:
    stt_dir = tmp_path / "stt"
    (stt_dir / "tiny").mkdir(parents=True)
    settings = tmp_path / "l.json"
    svc = ListenService(server, WhisperStt(stt_dir), settings, tmp_path / "wake")
    assert "needs a speech model" in await svc.set_phrase("Hey  Robot")  # no model.bin yet
    (stt_dir / "tiny" / "model.bin").write_bytes(b"x")
    assert await svc.set_phrase("Hey  Robot") == 'wake phrase: "hey robot" (typed: spotted by Whisper)'
    assert svc.typed_phrase == "hey robot" and svc.wake_model == "say:hey robot"
    assert "1 to 5 words" in await svc.set_phrase("<script>")
    again = ListenService(server, WhisperStt(stt_dir), settings, tmp_path / "wake")
    assert again.typed == ["hey robot"] and again.typed_phrase == "hey robot"  # survives a restart
    status = again.status()
    assert {"id": "say:hey robot", "name": "hey robot", "typed": True} in status["wake_phrases"]
    assert status["wake_typed"] is True
    assert await again.set_mode("wake") == 'listening mode: wake (say "hey robot")'
    await again.set_mode("tap")


async def test_training_needs_a_good_phrase_and_reports_progress(server, tmp_path) -> None:
    from companion.audio.wake_train import similar_texts, slug

    svc = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake")
    assert "1 to 5 words" in await svc.train("<b>")
    assert svc.training() is None
    prog = tmp_path / "wake_train" / slug("hey robot") / "progress.json"
    prog.parent.mkdir(parents=True)
    prog.write_text(json.dumps({"phrase": "hey robot", "stage": "speak", "pct": 40, "message": "x"}))
    t = svc.status()["training"]
    assert t["phrase"] == "hey robot" and t["running"] is False
    assert slug("Hey, Robot!") == "hey_robot" and svc.phrase_name("hey_robot_v1") == "hey robot"
    assert svc.phrase_name("hey_vera_v0.1") == "hey vera"  # not cut at "_v"era
    import random

    texts = similar_texts("hey robot", 50, random.Random(1))
    assert len(texts) == 50 and "hey robot" not in [t.lower() for t in texts]


def test_train_parsing() -> None:
    assert parse_command("listen train Hey Robot").args == ("train", "hey robot")
    assert parse_command("listen train stop").args == ("train", "stop")


async def test_it_replies_and_a_tap_while_speaking_interrupts(server, tmp_path) -> None:
    from companion.audio.stt import Transcript

    said: list[tuple[str, str]] = []
    stopped: list[bool] = []

    async def say(text: str, lang: str = "en") -> None:
        said.append((text, lang))

    async def stop() -> None:
        stopped.append(True)

    svc = ListenService(
        server,
        WhisperStt(tmp_path / "stt"),
        tmp_path / "l.json",
        tmp_path / "wake",
        say=say,
        stop_speaking=stop,
    )
    assert svc.reply == "canned"
    svc.history.append({"when": "x", "text": "Danke!", "language": "de"})
    await svc._respond(Transcript("Danke!", "de", 1.0, 1.0, 0.0, 1.0, "base"))
    assert said == [("Gern geschehen.", "de")] and svc.history[-1]["reply"] == "Gern geschehen."
    assert "says back" in svc.set_reply("echo")
    assert (
        ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake").reply
        == "echo"
    )
    assert "must be one of" in svc.set_reply("loud")

    class Hub:  # the body is speaking
        playing = True
        connected = False

    server.audio = Hub()
    svc.on_button("talk", "click", Role.HEAD)
    await asyncio.wait_for(svc._once_task, 2)
    assert stopped == [True]  # the speech was stopped first, then it tried to listen
    assert "audio link" in (svc.last_error or "")


def test_reply_parsing() -> None:
    assert parse_command("listen reply echo").args == ("reply", "echo")


async def test_a_command_is_done_instead_of_a_reply(server, tmp_path) -> None:
    from companion.audio.commands import CommandContext
    from companion.audio.stt import Transcript

    said: list[str] = []
    lines: list[str] = []

    async def say(text: str, lang: str = "en") -> None:
        said.append(text)

    async def run(line: str) -> str:
        lines.append(line)
        return "ok"

    svc = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake", say=say)
    svc.commands = CommandContext(run=run)
    svc.history.append({"when": "x", "text": "Folge mir!", "language": "de"})
    await svc._respond(Transcript("Folge mir!", "de", 1.0, 1.0, 0.0, 1.0, "base"))
    assert lines == ["track on", "auto"] and said == ["Ich folge dir."]
    assert svc.history[-1]["reply"] == "[follow_on] Ich folge dir."
    await svc._respond(Transcript("Start.", "en", 1.0, 1.0, 0.0, 1.0, "base"))
    assert said[-1] == "You said: Start."  # nothing to start: an ordinary sentence


async def test_captions_follow_the_switch(server, tmp_path) -> None:
    from companion.captions import Captions
    from companion.stackchan.protocol import caption_fields

    cap = Captions(server, tmp_path / "display.json")
    assert cap.on is False
    assert "captions on" in await cap.set(True)
    assert Captions(server, tmp_path / "display.json").on is True  # saved
    long = caption_fields("word " * 80, "you", 99)
    assert len(long["text"].encode()) <= 200 and long["text"].endswith("...") and long["ttl_s"] == 60
    assert caption_fields("Grüße", "robot")["text"] == "Grüße"
    assert parse_command("body captions on").args == ("captions", "on")
    assert parse_command("body captions style comic").args == ("captions", "style", "comic")
    assert cap.style == "comic" and "plain" in await cap.set_style("plain")
    assert Captions(server, tmp_path / "display.json").style == "plain"
    assert caption_fields("Hi", "you", 3, "comic")["style"] == "comic"


async def test_claude_replies_and_says_why_not(server, tmp_path) -> None:
    from companion.audio.stt import Transcript
    from companion.llm.claude import ClaudeError

    said: list[tuple[str, str]] = []

    async def say(text: str, lang: str = "en") -> None:
        said.append((text, lang))

    class Brain:
        def __init__(self) -> None:
            self.last = {"first_s": 1.2}
            self.fail: str | None = None
            self.states: list[str] = []

        async def reply(self, text: str, lang: str) -> str:
            self.states.append(svc.state)
            if self.fail:
                raise ClaudeError(self.fail, "no key")
            return f"Answer to {text}"

    svc = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake", say=say)
    svc.brain = Brain()
    assert "Anthropic" in svc.set_reply("claude")
    svc.history.append({"when": "x", "text": "Tell me a joke", "language": "en"})
    await svc._respond(Transcript("Tell me a joke", "en", 1.0, 1.0, 0.0, 1.0, "base"))
    assert said == [("Answer to Tell me a joke", "en")]
    assert svc.history[-1]["reply"] == "Answer to Tell me a joke" and svc.history[-1]["claude_s"] == 1.2
    assert svc.brain.states == ["thinking"] and svc.state == "idle"  # the face thinks meanwhile
    svc.brain.fail = "no_key"
    await svc._respond(Transcript("Hallo", "de", 1.0, 1.0, 0.0, 1.0, "base"))
    assert "API-Schlüssel" in said[-1][0] and "Claude" in (svc.last_error or "")


async def test_claude_answer_is_spoken_sentence_by_sentence(server, tmp_path) -> None:
    from companion.audio.stt import Transcript
    from companion.llm.claude import ClaudeError

    spoken: list[list[str]] = []
    states: list[str] = []

    async def say_stream(sentences, lang: str) -> bool:  # type: ignore[no-untyped-def]
        got = []
        async for s in sentences:
            states.append(svc.state)
            got.append(s)
        spoken.append(got)
        return True

    class Brain:
        def __init__(self) -> None:
            self.last = {"first_s": 0.9, "cost_usd": 0.004}
            self.fail: str | None = None
            self.notice: str | None = None

        async def stream(self, text: str, lang: str):  # type: ignore[no-untyped-def]
            states.append(svc.state)
            if self.fail:
                raise ClaudeError(self.fail, "busy")
            for piece in ("It is four ", "degrees and cloudy. Rain ", "comes later tonight."):
                yield piece

        def take_notice(self) -> str | None:
            notice, self.notice = self.notice, None
            return notice

    svc = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake")
    svc.brain = Brain()
    svc.say_stream = say_stream
    svc.set_reply("claude")
    svc.history.append({"when": "x", "text": "Weather?", "language": "en"})
    svc.brain.notice = "By the way, the Claude credit is running low."
    await svc._respond(Transcript("Weather?", "en", 1.0, 1.0, 0.0, 1.0, "base"))
    assert spoken[0] == [
        "It is four degrees and cloudy.",
        "Rain comes later tonight.",
        "By the way, the Claude credit is running low.",
    ]
    assert states[0] == "thinking" and states[1] == "idle"  # thinks until the first sentence
    h = svc.history[-1]
    assert h["reply"].startswith("It is four degrees") and h["claude_s"] == 0.9 and h["cost"] == 0.004
    svc.brain.fail = "busy"
    await svc._respond(Transcript("Hallo", "de", 1.0, 1.0, 0.0, 1.0, "base"))
    assert spoken[1] == ["Claude ist gerade beschäftigt. Versuch es gleich noch einmal."]
    assert svc.state == "idle" and "busy" in (svc.last_error or "")


async def test_after_a_claude_answer_it_listens_on(server, tmp_path) -> None:
    """Slice D: the follow-up window. Another question is answered without a tap; silence or a
    voice command ends it; off, the always mode and privacy skip it."""
    from companion.audio.commands import CommandContext
    from companion.audio.stt import Transcript

    asked: list[str] = []
    heard: list[Transcript | None] = []
    waits: list[float] = []

    async def say_stream(sentences, lang: str) -> bool:  # type: ignore[no-untyped-def]
        async for _ in sentences:
            pass
        return True

    class Brain:
        last: ClassVar[dict] = {}

        async def stream(self, text: str, lang: str):  # type: ignore[no-untyped-def]
            asked.append(text)
            yield "Sure."

        def take_notice(self) -> None:
            return None

    async def hear(wait_s: float, show_listening: bool) -> Transcript | None:
        assert not show_listening  # no "Listening..." card in the window: the LEDs and the face say it
        waits.append(wait_s)
        return heard.pop(0) if heard else None

    async def run(line: str) -> str:
        return "ok"

    def said(text: str) -> Transcript:
        return Transcript(text, "en", 1.0, 1.0, 0.0, 1.0, "base")

    svc = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake")
    svc.brain, svc.say_stream, svc._hear = Brain(), say_stream, hear  # type: ignore[method-assign]
    svc.commands = CommandContext(run=run)
    svc.set_reply("claude")
    assert svc.follow_up_s == 6.0

    heard[:] = [said("And tomorrow?"), None]
    assert await svc._respond(said("Weather today?")) is True
    await svc._follow_up()
    assert asked == ["Weather today?", "And tomorrow?"] and waits == [6.0, 6.0]

    heard[:] = [said("Follow me!"), said("Never asked")]  # a command is done, and the window closes
    waits.clear()
    await svc._follow_up()
    assert waits == [6.0] and "Never asked" not in asked

    assert "off" in svc.set_follow_up(0)
    waits.clear()
    await svc._follow_up()
    assert waits == []
    assert "2 to 20" in svc.set_follow_up(30)
    assert "10 s" in svc.set_follow_up(10)
    again = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake")
    assert again.follow_up_s == 10.0 and again.status()["follow_up_s"] == 10.0  # saved

    svc.mode = "always"  # it listens all the time anyway
    await svc._follow_up()
    assert waits == []
    svc.mode = "tap"
    svc.reply = "echo"  # only Claude's answers open the window
    svc.say = lambda text, lang="en": asyncio.sleep(0)  # type: ignore[assignment]
    assert await svc._respond(said("Hello")) is False


def test_follow_up_parsing() -> None:
    assert parse_command("listen followup off").args == ("followup", 0.0)
    assert parse_command("listen followup 8").args == ("followup", 8.0)
    import pytest

    from companion.cli import CommandError

    with pytest.raises(CommandError):
        parse_command("listen followup 60")


async def test_talking_over_it_stops_the_speech_and_listens(server, tmp_path) -> None:
    """Slice F: the body reports someone talking over the robot; the speech stops and what they say
    is heard from its first words (since the report). Off, or with privacy on, nothing happens."""
    stopped: list[bool] = []
    heard: list[float | None] = []

    async def stop() -> None:
        stopped.append(True)

    class Hub:
        playing = True
        connected = False
        barge_at = 12.5
        on_barge = None
        barge_mode = (False, 10)
        modes: list[tuple[bool, int]] = []  # noqa: RUF012

        async def set_barge_mode(self, on: bool, margin: int) -> None:
            self.modes.append((on, margin))

    svc = ListenService(
        server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake", stop_speaking=stop
    )

    async def listen_once(wait_s: float = 8.0, since: float | None = None) -> None:
        heard.append(since)

    svc.listen_once = listen_once  # type: ignore[method-assign]
    server.audio = Hub()
    assert svc.barge_in is True and svc.status()["barge_margin"] == 14
    svc.on_barge()
    await asyncio.wait_for(svc._once_task, 2)
    assert stopped == [True] and heard == [12.5]

    assert "off" in await svc.set_barge(on=False)
    assert server.audio.modes[-1] == (False, 14) and server.audio.on_barge == svc.on_barge
    svc.on_barge()
    assert len(heard) == 1  # off: ignored
    assert "12 dB" in await svc.set_barge(on=True, margin=12)
    assert "3 to 30" in await svc.set_barge(margin=50)
    again = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake")
    assert again.barge_in is True and again.barge_margin == 12  # saved

    assert parse_command("listen bargein off").args == ("barge", False, None)
    assert parse_command("listen bargein margin 14").args == ("barge", None, 14)


async def test_the_body_hears_whether_the_head_follows_people(server, fake, fake_body, tmp_path) -> None:
    # 2026-12-07: the body's menu switch shows the head's track setting (listen_state `follow`).
    svc = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake")
    body = fake_body.fake
    svc.start()
    try:
        async with asyncio.timeout(5):
            while (body.listen_state or {}).get("follow") is not False:  # noqa: ASYNC110
                await asyncio.sleep(0.02)
        await CommandRunner(server).run(parse_command("track on"))
        async with asyncio.timeout(5):
            while body.listen_state.get("follow") is not True:  # noqa: ASYNC110
                await asyncio.sleep(0.02)
    finally:
        await svc._stop_loop()
        svc._announce_task.cancel()
