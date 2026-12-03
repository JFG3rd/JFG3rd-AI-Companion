"""Which model answers (user, 2026-12-03): Haiku mode with "think harder", auto, fixed."""

from __future__ import annotations

import asyncio
from pathlib import Path

from companion.cli import parse_command
from companion.llm.claude import ESCALATE_TOOL, HAIKU
from companion.llm.costs import CostBook
from test_claude import Block, make
from test_tools import Reply, ScriptMessages, ToolUse

OPUS = "claude-opus-5-5"


def chat_with(tmp_path: Path, replies: list[Reply], mode: str) -> tuple[object, ScriptMessages]:
    chat, client = make(tmp_path, mode=None)
    msgs = ScriptMessages(replies)  # type: ignore[arg-type]
    client.beta.messages = msgs
    assert chat.mode == "haiku"  # the default
    chat.set_mode(mode)
    return chat, msgs


def test_haiku_mode_and_think_harder(tmp_path: Path) -> None:
    chat, msgs = chat_with(tmp_path, [Reply([Block("Blue light scatters.")])] * 3, "haiku")
    asyncio.run(chat.reply("Why is the sky blue?", "en"))  # type: ignore[attr-defined]
    first = msgs.calls[0]
    assert first["model"] == HAIKU and first["output_config"] == {"effort": "low"}
    assert all(t["name"] != ESCALATE_TOOL["name"] for t in first.get("tools", []))
    asyncio.run(chat.reply("Think harder: why is the sky blue at noon?", "en"))  # type: ignore[attr-defined]
    second = msgs.calls[1]
    assert second["model"] == OPUS and second["output_config"] == {"effort": "medium"}
    assert second["messages"][-1]["content"].endswith("why is the sky blue at noon?")  # the phrase is gone
    assert all(isinstance(m["content"], str) for m in second["messages"])  # Haiku's turn as plain text
    asyncio.run(chat.reply("Denk genauer nach!", "de"))  # type: ignore[attr-defined]
    assert msgs.calls[2]["model"] == OPUS
    assert msgs.calls[2]["messages"][-1]["content"].endswith("why is the sky blue at noon?")  # asked again


def test_auto_hands_a_hard_question_to_opus(tmp_path: Path) -> None:
    chat, msgs = chat_with(tmp_path, [
        Reply([ToolUse("t1", "ask_opus", {"reason": "maths"})], "tool_use"),
        Reply([Block("It is about 4.2 percent a year.")]),
    ], "auto")  # fmt: skip
    answer = asyncio.run(chat.reply("What is the yearly rate if 1000 grow to 1500 in 10 years?", "en"))  # type: ignore[attr-defined]
    haiku, opus = msgs.calls
    assert haiku["model"] == HAIKU and any(t["name"] == "ask_opus" for t in haiku["tools"])
    assert "ask_opus" in haiku["system"]
    assert opus["model"] == OPUS and all(t["name"] != "ask_opus" for t in opus.get("tools", []))
    assert answer == "Let me think about that properly. It is about 4.2 percent a year."
    assert [m["role"] for m in chat.messages] == ["user", "assistant"]  # type: ignore[attr-defined]
    assert "ask_opus" in chat.last["tools"]  # type: ignore[attr-defined]


def test_fixed_mode_and_the_budget_win(tmp_path: Path) -> None:
    chat, msgs = chat_with(tmp_path, [Reply([Block("Hi.")])] * 2, "fixed")
    asyncio.run(chat.reply("Hello", "en"))  # type: ignore[attr-defined]
    assert msgs.calls[0]["model"] == OPUS
    book = CostBook(tmp_path / "costs.json")
    book.set_budget("day", 0.000001)
    book.add(0.01)
    chat.costs = book  # type: ignore[attr-defined]
    asyncio.run(chat.reply("Think harder about it, please", "en"))  # type: ignore[attr-defined]
    assert msgs.calls[1]["model"] == HAIKU  # a used-up budget beats "think harder"


def test_mode_saved_and_console(tmp_path: Path) -> None:
    chat, _ = chat_with(tmp_path, [], "auto")
    again, _ = make(tmp_path, mode=None)
    assert again.mode == "auto" and again.status()["mode"] == "auto"
    assert chat.set_mode("turbo").startswith("refused")  # type: ignore[attr-defined]
    cmd = parse_command("claude mode haiku")
    assert cmd and cmd.args == ("mode", "haiku")
