"""The archive (T4): Claude's answers kept on the Pi, searched, deleted after their time."""

from __future__ import annotations

import asyncio
import json
import time
from pathlib import Path

from companion.archive import Archive, fts_query
from companion.cli import parse_command, redact_secret


def archive(tmp_path: Path) -> Archive:
    return Archive(tmp_path / "archive.db", tmp_path / "archive.json")


def test_keep_search_and_delete(tmp_path: Path) -> None:
    a = archive(tmp_path)
    last = {"model": "claude-opus-5-5", "cost_usd": 0.004, "tools": ["get_weather", "get_weather"],
            "sources": [{"url": "https://example.org", "title": "Ex"}]}  # fmt: skip
    first = a.add("Wie wird das Wetter morgen?", "Morgen regnet es in Berlin.", "de", "voice", last)
    second = a.add("Why is the sky blue?", "Sunlight scatters off the air.", "en", "typed")
    assert first and second and a.count() == 2
    newest = a.search()
    assert [e["id"] for e in newest] == [second, first]  # newest first
    hit = a.search("wetter berlin")
    assert len(hit) == 1 and hit[0]["model"] == "claude-opus-5-5" and hit[0]["tools"] == ["get_weather"]
    assert hit[0]["sources"][0]["url"] == "https://example.org"
    assert [e["id"] for e in a.search("SKY scat")] == [second]  # case, word starts
    assert a.search("regen und sonne") == []
    assert a.search('"); DROP TABLE entries; --') == []  # only words reach the query
    assert [e["id"] for e in a.search("", before_id=second)] == [first]  # the next page
    assert a.delete(first) and not a.delete(first)
    assert a.search("wetter") == []  # gone from the index too
    assert a.clear() == 1 and a.count() == 0
    assert (tmp_path / "archive.db").stat().st_mode & 0o777 == 0o600


def test_off_empty_and_settings(tmp_path: Path) -> None:
    a = archive(tmp_path)
    assert a.add("question", "  ") is None
    assert "off" in a.set_on(False)
    assert a.add("question", "answer") is None
    assert a.set_keep(0).startswith("refused")
    a.set_keep(30)
    again = archive(tmp_path)
    assert again.on is False and again.keep_days == 30


def test_old_entries_are_purged(tmp_path: Path) -> None:
    a = archive(tmp_path)
    a.add("old question", "old answer")
    a.add("new question", "new answer")
    with a._lock:
        a._db.execute(
            "UPDATE entries SET ts = ? WHERE question = 'old question'", (time.time() - 40 * 86400,)
        )
        a._db.commit()
    assert "1 older ones deleted" in a.set_keep(30)
    assert [e["question"] for e in a.search()] == ["new question"]
    a.close()


def test_fts_query() -> None:
    assert fts_query("Wie wird das Wetter?") == '"wie"* "wird"* "das"* "wetter"*'
    assert fts_query("") == ""


def test_console_and_redaction(tmp_path: Path) -> None:
    from companion.cli import CommandRunner

    cmd = parse_command("archive search Wetter morgen")
    assert cmd and cmd.args == ("search", "Wetter morgen", 0)
    cmd = parse_command("archive more 17 Wetter")
    assert cmd and cmd.args == ("search", "Wetter", 17)
    assert redact_secret("archive search my secret") == "archive search ****"
    assert redact_secret("archive more 17 my secret") == "archive more 17 ****"
    runner = CommandRunner.__new__(CommandRunner)
    runner.archive = archive(tmp_path)
    runner.archive.add("Hello there", "Hi!")
    out = json.loads(runner._archive(("search", "hello", 0)))
    assert out["archive"][0]["answer"] == "Hi!"
    assert runner._archive(("status",)).startswith("archive on: 1 answers")


async def test_streamed_answers_are_archived(server, tmp_path) -> None:  # type: ignore[no-untyped-def]
    from companion.audio.listening import ListenService
    from companion.audio.stt import Transcript, WhisperStt

    async def say_stream(sentences, lang: str) -> bool:  # type: ignore[no-untyped-def]
        async for _ in sentences:
            pass
        return True

    class Brain:
        def __init__(self) -> None:
            self.last = {"first_s": 1.0, "model": "claude-opus-5-5", "cost_usd": 0.002}

        async def stream(self, text: str, lang: str):  # type: ignore[no-untyped-def]
            yield "It is sunny today. "
            yield "Enjoy it."

        def take_notice(self) -> str | None:
            return "By the way, the Claude credit is running low."

    svc = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake")
    svc.brain = Brain()
    svc.say_stream = say_stream
    svc.archive = archive(tmp_path)
    svc.set_reply("claude")
    svc._source = "typed"  # as listen hear does
    await svc._respond(Transcript("Weather?", "en", 1.0, 1.0, 0.0, 1.0, "base"))
    await asyncio.sleep(0)
    await svc._respond(Transcript("And tomorrow?", "en", 1.0, 1.0, 0.0, 1.0, "base"))
    entries = svc.archive.search()
    assert [e["question"] for e in entries] == ["And tomorrow?", "Weather?"]
    assert entries[1]["answer"] == "It is sunny today. Enjoy it."  # no cost notice
    assert entries[1]["source"] == "typed" and entries[0]["source"] == "voice"
    assert entries[0]["cost"] == 0.002 and not entries[0]["interrupted"]
