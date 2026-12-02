"""What Claude costs (llm/costs.py): list prices, the book, budgets and the Haiku fallback."""

from __future__ import annotations

import asyncio
import time
from dataclasses import dataclass, field
from pathlib import Path

import pytest

from companion.cli import parse_command
from companion.llm.claude import ClaudeError, plain_history
from companion.llm.costs import CostBook, usage_cost, usd
from test_claude import Block, make


@dataclass
class Server:
    web_search_requests: int = 0


@dataclass
class U:
    input_tokens: int = 0
    cache_creation_input_tokens: int = 0
    cache_read_input_tokens: int = 0
    output_tokens: int = 0
    server_tool_use: Server = field(default_factory=Server)


def test_list_prices() -> None:
    # Opus: $4 in, $5 cache write, $0.20 cache read, $20 out per million; $0.01 a search.
    u = U(1_000_000, 1_000_000, 1_000_000, 1_000_000, Server(2))
    assert usage_cost("claude-opus-5-5", u) == pytest.approx(4 + 5 + 0.2 + 20 + 0.02)
    assert usage_cost("claude-sonnet-5-5", U(output_tokens=1_000_000)) == pytest.approx(10)
    assert usage_cost("claude-haiku-5-5", U(input_tokens=1_000_000)) == pytest.approx(0.5)  # over 100k: long
    assert usage_cost("claude-haiku-5-5", U(input_tokens=50_000, output_tokens=1000)) == pytest.approx(
        0.005 + 0.0005
    )
    assert usage_cost("claude-opus-5-5-20261101", U(output_tokens=1000)) == pytest.approx(0.02)  # a dated id
    assert usd(0.0042) == "0.42¢" and usd(12.5) == "$12.50"


class Clock:
    def __init__(self) -> None:
        self.t = time.mktime((2026, 12, 2, 12, 0, 0, 0, 0, -1))

    def __call__(self) -> time.struct_time:
        return time.localtime(self.t)


def test_book_credit_budgets_and_warnings(tmp_path: Path) -> None:
    clock = Clock()
    book = CostBook(tmp_path / "costs.json", clock=clock)
    assert book.state() == ("ok", None) and book.body_text() == ("$0.00 today", "ok")
    book.set_credit(10.0)
    book.add(0.5)
    assert book.left() == pytest.approx(9.5) and book.today() == pytest.approx(0.5)
    book.set_budget("day", 1.0)
    book.add(0.35)  # 0.85 of 1.00: near
    assert book.state() == ("near", "day")
    assert book.warning() == "near_day" and book.warning() is None  # once a day
    book.add(0.2)
    assert book.state() == ("over", "day") and book.warning() == "over_day"
    clock.t += 86400  # the next day: a new daily budget
    assert book.state() == ("ok", None) and book.today() == 0.0
    assert book.month() == pytest.approx(1.05)
    book.set_warn_below(9.0)
    assert book.state() == ("near", "low")
    book.set_credit(1.0)  # a top-up entered: spent since starts again
    assert book.left() == pytest.approx(1.0)
    book.add(1.0)
    assert book.state() == ("over", "credit")
    assert book.body_text() == ("$0.00", "over")
    book.set_body("low")
    assert book.body_text() is not None
    book.set_credit(None)
    book.set_warn_below(2.0)
    book.set_budget("day", 5.0)
    assert book.state() == ("ok", None) and book.body_text() is None  # "low": nothing while all is well
    again = CostBook(tmp_path / "costs.json", clock=clock)  # kept
    assert again.total == pytest.approx(2.05) and again.day_budget == 5.0 and again.body == "low"
    assert book.set_budget("day", -1).startswith("refused") and book.set_limit_action("x").startswith(
        "refused"
    )


def test_answers_are_charged_and_haiku_takes_over_at_the_budget(tmp_path: Path) -> None:
    chat, client = make(tmp_path)
    book = CostBook(tmp_path / "costs.json")
    chat.costs = book
    asyncio.run(chat.reply("hello", "en"))
    # The fake usage: 100 in, 80 cached, 20 out on Opus.
    one = (100 * 4 + 80 * 0.2 + 20 * 20) / 1e6
    assert (
        book.today() == pytest.approx(one)
        and chat.last
        and chat.last["cost_usd"] == pytest.approx(one, abs=1e-5)
    )
    book.set_budget("day", one)  # used up now
    answer = asyncio.run(chat.reply("and now?", "en"))
    second = client.beta.messages.calls[1]
    assert second["model"] == "claude-haiku-5-5" and "betas" not in second
    # The conversation went over as plain text: no blocks from the other model.
    assert all(isinstance(m["content"], str) for m in second["messages"])
    assert answer.endswith("so I'm answering with the smaller model now.")
    asyncio.run(chat.reply("again", "en"))
    assert client.beta.messages.calls[2]["model"] == "claude-haiku-5-5"
    assert not chat.notice  # said once


def test_simple_answers_at_the_budget(tmp_path: Path) -> None:
    chat, client = make(tmp_path)
    book = CostBook(tmp_path / "costs.json")
    book.set_budget("day", 0.000001)
    book.add(0.01)
    book.set_limit_action("simple")
    chat.costs = book
    with pytest.raises(ClaudeError) as e:
        asyncio.run(chat.reply("hello", "en"))
    assert e.value.kind == "budget" and client.beta.messages.calls == []


def test_plain_history() -> None:
    msgs = [
        {"role": "user", "content": "[English, Wed 10:00] weather?"},
        {"role": "assistant", "content": [Block("Let me see.")]},
        {"role": "user", "content": [{"type": "tool_result", "tool_use_id": "t", "content": "{}"}]},
        {"role": "assistant", "content": [Block("Five degrees.")]},
        {"role": "user", "content": "[English, Wed 10:01] thanks"},
        {"role": "assistant", "content": "You're welcome ..."},
        {"role": "user", "content": "unanswered"},
    ]
    assert plain_history(msgs) == [
        {"role": "user", "content": "[English, Wed 10:00] weather?"},
        {"role": "assistant", "content": "Let me see. Five degrees."},
        {"role": "user", "content": "[English, Wed 10:01] thanks"},
        {"role": "assistant", "content": "You're welcome ..."},
    ]


def test_console_cost() -> None:
    cmd = parse_command("cost credit $25")
    assert cmd and cmd.args == ("credit", 25.0)
    cmd = parse_command("cost budget day off")
    assert cmd and cmd.args == ("budget", "day", None)
    cmd = parse_command("cost body low")
    assert cmd and cmd.args == ("body", "low")


def test_cost_goes_to_the_body(tmp_path: Path) -> None:
    from companion.stackchan.protocol import MsgType, Role
    from companion.status_bar import announce_status

    sent: list[dict[str, object]] = []

    the_session = object()

    class Server:
        def session(self, role: Role) -> object:
            return the_session

        async def send(self, kind: MsgType, to: Role, **fields: object) -> None:
            sent.append({"type": kind, **fields})

    book = CostBook(tmp_path / "costs.json")
    book.set_credit(20.0)

    async def run() -> None:
        task = asyncio.create_task(
            announce_status(Server(), book, poll_s=0.01, tz="CET-1CEST,M3.5.0,M10.5.0/3")
        )
        await asyncio.sleep(0.05)
        book.set_body("off")
        await asyncio.sleep(0.05)
        task.cancel()

    asyncio.run(run())
    assert sent[0] == {"type": MsgType.STATUS_BAR, "tz": "CET-1CEST,M3.5.0,M10.5.0/3"}  # on connecting
    assert sent[1] == {"type": MsgType.COST, "text": "$20.00", "level": "ok"}
    assert sent[-1] == {"type": MsgType.COST, "text": "", "level": "ok"}  # hidden
    assert len(sent) == 3  # only on change


def test_local_tz_and_console(tmp_path: Path) -> None:
    from companion.status_bar import local_tz

    tzif = tmp_path / "localtime"
    tzif.write_bytes(b"TZif2\x00\x00binary\nCET-1CEST,M3.5.0,M10.5.0/3\n")
    assert local_tz(tzif) == "CET-1CEST,M3.5.0,M10.5.0/3"
    assert local_tz(tmp_path / "missing") is None
    cmd = parse_command("body statusbar clock")
    assert cmd and cmd.args == ("statusbar", "clock")
