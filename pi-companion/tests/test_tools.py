"""Claude's tools (T2): the weather (Open-Meteo, faked here), web search settings, the tool loop."""

from __future__ import annotations

import asyncio
import json
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import pytest

from companion.cli import parse_command
from companion.llm.claude import ClaudeError
from companion.llm.weather import FORECAST_URL, GEO_URL, Weather
from companion.profile import Profile
from test_claude import Block, make


@dataclass
class ToolUse:
    id: str
    name: str
    input: Any
    type: str = "tool_use"


@dataclass
class ServerUse:
    web_search_requests: int = 0


@dataclass
class Usage:
    input_tokens: int = 50
    cache_read_input_tokens: int = 10
    output_tokens: int = 5
    server_tool_use: ServerUse = field(default_factory=ServerUse)


@dataclass
class Cite:
    url: str
    title: str


@dataclass
class CitedBlock:
    text: str
    citations: list[Cite]
    type: str = "text"


@dataclass
class Reply:
    content: list[Any]
    stop_reason: str = "end_turn"
    usage: Usage = field(default_factory=Usage)
    model: str = "claude-opus-5-5"


class ScriptStream:
    def __init__(self, reply: Reply | BaseException) -> None:
        self._reply = reply
        texts = (
            [b.text for b in reply.content if getattr(b, "type", "") == "text"]
            if isinstance(reply, Reply)
            else []
        )
        self.text_stream = self._gen(texts)

    async def __aenter__(self) -> ScriptStream:
        if isinstance(self._reply, BaseException):
            raise self._reply
        return self

    async def __aexit__(self, *exc: Any) -> None:
        return None

    async def _gen(self, texts: list[str]) -> Any:
        for t in texts:
            await asyncio.sleep(0)
            yield t

    async def get_final_message(self) -> Reply:
        assert isinstance(self._reply, Reply)
        return self._reply


class ScriptMessages:
    def __init__(self, replies: list[Reply | BaseException]) -> None:
        self.replies = replies
        self.calls: list[dict[str, Any]] = []

    def stream(self, **kwargs: Any) -> ScriptStream:
        self.calls.append({**kwargs, "messages": list(kwargs["messages"])})
        return ScriptStream(self.replies.pop(0))


GEO = {"results": [
    {"name": "Springfield", "admin1": "Illinois", "country": "United States", "country_code": "US",
     "latitude": 39.8, "longitude": -89.6, "timezone": "America/Chicago"},
    {"name": "Springfield", "admin1": "Victoria", "country": "Australia", "country_code": "AU",
     "latitude": -37.0, "longitude": 145.0, "timezone": "Australia/Melbourne"},
]}  # fmt: skip
FORECAST = {
    "current": {"time": "2026-12-02T14:30", "temperature_2m": 5.2, "apparent_temperature": 2.9,
                "weather_code": 3, "wind_speed_10m": 4.4, "precipitation": 0.0, "relative_humidity_2m": 84,
                "is_day": 1},
    "hourly": {"time": ["2026-12-02T15:00", "2026-12-02T16:00"], "temperature_2m": [5.1, 4.8],
               "precipitation_probability": [0, 10], "weather_code": [3, 61]},
    "daily": {"time": ["2026-12-02"], "weather_code": [61], "temperature_2m_min": [2.9],
              "temperature_2m_max": [5.2], "precipitation_probability_max": [58],
              "sunrise": ["2026-12-02T08:04"], "sunset": ["2026-12-02T16:27"]},
}  # fmt: skip


def fake_fetch(log: list[tuple[str, dict[str, Any]]]) -> Any:
    def fetch(url: str, params: dict[str, Any]) -> Any:
        log.append((url, params))
        return GEO if url == GEO_URL else FORECAST

    return fetch


def test_weather_finds_the_place_and_caches() -> None:
    log: list[tuple[str, dict[str, Any]]] = []
    w = Weather(here=lambda: "Springfield", fetch=fake_fetch(log))
    text, error = asyncio.run(w.run({}))
    assert not error
    data = json.loads(text)
    assert data["place"] == "Springfield, Illinois, United States"
    assert data["now"]["sky"] == "overcast" and data["now"]["temperature_c"] == 5.2
    assert data["next_hours"][1]["sky"] == "light rain" and data["days"][0]["sunset"] == "16:27"
    assert "code" not in data["now"]  # Claude gets words; the codes stay for the card
    assert w.last and w.last["now"]["code"] == 3
    asyncio.run(w.run({}))
    assert len(log) == 3  # one lookup, one forecast, the air quality; then the cache
    au = w.find("Springfield, Australia")
    assert au["country_code"] == "AU"
    assert log[-1][0] == GEO_URL and log[-1][1]["name"] == "Springfield"
    assert any(u == FORECAST_URL for u, _ in log)


def test_weather_errors() -> None:
    w = Weather(fetch=lambda url, params: {"results": []})
    text, error = asyncio.run(w.run({}))
    assert error and "does not know where it is" in text
    text, error = asyncio.run(w.run({"place": "Nowhere"}))
    assert error and "no place called" in text
    text, error = asyncio.run(w.run({"place": 5}))
    assert error and "INVALID_JSON" in text

    def broken(url: str, params: dict[str, Any]) -> Any:
        raise OSError("down")

    text, error = asyncio.run(Weather(here=lambda: "X", fetch=broken).run({}))
    assert error and "cannot be reached" in text


def setup(tmp_path: Path, replies: list[Reply | BaseException]) -> tuple[Any, ScriptMessages]:
    chat, client = make(tmp_path)
    msgs = ScriptMessages(replies)
    client.beta.messages = msgs
    profile = Profile(tmp_path / "profile.json", network=lambda: None)
    profile.set_place("Home", "Springfield")
    chat.profile = profile
    chat.weather = Weather(here=lambda: "Springfield", fetch=fake_fetch([]))
    return chat, msgs


def test_weather_tool_round_trip(tmp_path: Path) -> None:
    chat, msgs = setup(tmp_path, [
        Reply([Block("Let me see."), ToolUse("tu1", "get_weather", {})], "tool_use"),
        Reply([Block("It's five degrees and cloudy.")]),
    ])  # fmt: skip
    answer = asyncio.run(chat.reply("what's the weather?", "en"))
    assert answer == "Let me see. It's five degrees and cloudy."
    first, second = msgs.calls
    names = [t["name"] for t in first["tools"]]
    assert names == ["get_weather", "web_search"] and first["tools"] == second["tools"]
    search = first["tools"][1]
    assert search["type"] == "web_search_20260209" and search["max_uses"] == 3
    assert search["user_location"] == {"type": "approximate", "city": "Springfield", "country": "US",
                                       "timezone": "America/Chicago"}  # fmt: skip
    assert "get_weather" in first["system"] and "Springfield" in first["system"]
    result = second["messages"][2]["content"][0]
    assert (
        result["type"] == "tool_result" and result["tool_use_id"] == "tu1" and "overcast" in result["content"]
    )
    roles = [m["role"] for m in chat.messages]
    assert roles == ["user", "assistant", "user", "assistant"]
    assert chat.status()["turns"] == 1
    assert chat.last and chat.last["tools"] == ["get_weather"] and chat.last["input_tokens"] == 100


def test_web_search_counts_sources_and_pause(tmp_path: Path) -> None:
    cited = CitedBlock("The match ended two to one.", [Cite("https://example.org/a", "Report")])
    chat, msgs = setup(tmp_path, [
        Reply([Block("Searching")], "pause_turn", Usage(server_tool_use=ServerUse(1))),
        Reply([cited], "end_turn", Usage(server_tool_use=ServerUse(1))),
    ])  # fmt: skip
    assert asyncio.run(chat.reply("who won?", "en")) == "Searching The match ended two to one."
    # The paused turn was sent back as it was, and the continuation added to the same turn.
    assert [m["role"] for m in msgs.calls[1]["messages"]] == ["user", "assistant"]
    assert [m["role"] for m in chat.messages] == ["user", "assistant"]
    assert len(chat.messages[1]["content"]) == 2
    assert (
        chat.last
        and chat.last["searches"] == 2
        and chat.last["sources"] == [{"url": "https://example.org/a", "title": "Report"}]
    )


def test_search_off_and_haiku_basic_search(tmp_path: Path) -> None:
    chat, msgs = setup(tmp_path, [Reply([Block("Hi.")]), Reply([Block("Hi.")])])
    assert "off" in chat.set_web_search(False)
    asyncio.run(chat.reply("hi", "en"))
    assert [t["name"] for t in msgs.calls[0]["tools"]] == ["get_weather"]
    assert "web_search" not in msgs.calls[0]["system"]
    chat.set_web_search(True)
    chat.set_model("claude-haiku-5-5")
    asyncio.run(chat.reply("hi", "en"))
    assert msgs.calls[1]["tools"][1]["type"] == "web_search_20250305"
    again, _ = make(tmp_path)  # the settings are kept
    assert again.web_search and again.model == "claude-haiku-5-5"


def test_failure_after_a_tool_leaves_a_clean_history(tmp_path: Path) -> None:
    chat, _ = setup(tmp_path, [
        Reply([ToolUse("tu1", "get_weather", {})], "tool_use"),
        RuntimeError("the connection broke"),
    ])  # fmt: skip
    with pytest.raises(ClaudeError):
        asyncio.run(chat.reply("weather?", "en"))
    assert chat.messages == []  # no tool call without its result stays behind


def test_tool_rounds_are_limited(tmp_path: Path) -> None:
    replies: list[Reply | BaseException] = [
        Reply([ToolUse(f"t{i}", "get_weather", {})], "tool_use") for i in range(5)
    ]
    chat, msgs = setup(tmp_path, replies)
    asyncio.run(chat.reply("weather forever", "en"))
    assert len(msgs.calls) == 5
    assert chat.messages == []  # it never answered: as if not asked


def test_console_search_and_weather() -> None:
    cmd = parse_command("claude search off")
    assert cmd and cmd.args == ("search", "off")
    cmd = parse_command("weather Springfield, Australia")
    assert cmd and cmd.name == "weather" and cmd.args == ("Springfield, Australia",)
