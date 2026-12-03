"""ClaudeChat (llm/claude.py) and the secret store, with a fake Anthropic client."""

from __future__ import annotations

import asyncio
import os
import stat
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import pytest

from companion.cli import parse_command, redact_secret
from companion.llm.claude import (
    DEFAULT_MODEL,
    FALLBACK_BETA,
    ClaudeChat,
    ClaudeError,
    explain,
    system_prompt,
    user_text,
)
from companion.secret_store import SecretStore, hint

KEY = "sk-ant-api03-" + "x" * 40 + "4f2a"


@dataclass
class Block:
    text: str
    type: str = "text"


@dataclass
class Usage:
    input_tokens: int = 100
    cache_read_input_tokens: int = 80
    output_tokens: int = 20


@dataclass
class Final:
    content: list[Any]
    stop_reason: str = "end_turn"
    model: str = DEFAULT_MODEL
    usage: Usage = field(default_factory=Usage)


class FakeStream:
    def __init__(self, pieces: list[str], stop: str, error: BaseException | None) -> None:
        self._pieces, self._stop, self._error = pieces, stop, error
        self.text_stream = self._gen()

    async def __aenter__(self) -> FakeStream:
        if self._error:
            raise self._error
        return self

    async def __aexit__(self, *exc: Any) -> None:
        return None

    async def _gen(self) -> Any:
        for p in self._pieces:
            await asyncio.sleep(0)
            yield p

    async def get_final_message(self) -> Final:
        return Final([Block("".join(self._pieces))], self._stop)


class FakeMessages:
    def __init__(self) -> None:
        self.calls: list[dict[str, Any]] = []
        self.pieces = ["Hello ", "there."]
        self.stop = "end_turn"
        self.error: BaseException | None = None

    def stream(self, **kwargs: Any) -> FakeStream:
        # The messages list is the chat's own (it grows later): copy it as sent.
        self.calls.append({**kwargs, "messages": list(kwargs["messages"])})
        return FakeStream(self.pieces, self.stop, self.error)


class FakeClient:
    def __init__(self) -> None:
        self.beta = type("Beta", (), {})()
        self.beta.messages = FakeMessages()


def make(
    tmp_path: Path, env: dict[str, str] | None = None, key: str | None = KEY, mode: str | None = "fixed"
) -> tuple[ClaudeChat, FakeClient]:
    secrets = SecretStore(tmp_path / "secrets.json")
    if key:
        secrets.set("anthropic_api_key", key)
    (tmp_path / "personality.yaml").write_text(
        "name: TestBot\nsummary: Kind.\n"
        "speaking_style:\n  max_sentences_per_turn: 2\n  avoid:\n    - long monologues\n"
    )
    client = FakeClient()
    keys: list[str] = []

    def factory(k: str) -> FakeClient:
        keys.append(k)
        return client

    chat = ClaudeChat(secrets, tmp_path / "claude.json", tmp_path / "personality.yaml", env=env or {},
                      client_factory=factory)  # fmt: skip
    chat._keys = keys  # type: ignore[attr-defined]
    if mode is not None:
        chat.mode = mode  # most tests: always the chosen model (the default is Haiku mode)
    return chat, client


def test_secret_store_file_is_private_and_hint_hides_the_key(tmp_path: Path) -> None:
    s = SecretStore(tmp_path / "secrets.json")
    s.set("anthropic_api_key", KEY)
    mode = stat.S_IMODE(os.stat(tmp_path / "secrets.json").st_mode)
    assert mode == 0o600
    assert SecretStore(tmp_path / "secrets.json").get("anthropic_api_key") == KEY
    assert hint(KEY) == "…4f2a"
    assert s.remove("anthropic_api_key") and not s.remove("anthropic_api_key")


def test_status_never_contains_the_key(tmp_path: Path) -> None:
    chat, _ = make(tmp_path)
    status = chat.status()
    assert KEY not in repr(status) and status["key"] == "…4f2a" and status["key_source"] == "panel"
    assert KEY not in chat.describe()


def test_set_key_checks_the_format_and_never_echoes_it(tmp_path: Path) -> None:
    chat, _ = make(tmp_path, key=None)
    assert chat.set_key("hello").startswith("refused")
    said = chat.set_key(KEY)
    assert KEY not in said and "…4f2a" in said
    assert chat.status()["key"] == "…4f2a"
    assert chat.remove_key() == "API key removed" and chat.status()["key"] is None


def test_environment_key_wins(tmp_path: Path) -> None:
    env_key = "sk-ant-api03-" + "e" * 40
    chat, _ = make(tmp_path, env={"ANTHROPIC_API_KEY": env_key})
    assert chat.status()["key_source"] == "environment"
    asyncio.run(chat.reply("hi", "en"))
    assert chat._keys == [env_key]  # type: ignore[attr-defined]


def test_no_key_is_a_clear_error(tmp_path: Path) -> None:
    chat, _ = make(tmp_path, key=None)
    with pytest.raises(ClaudeError) as e:
        asyncio.run(chat.reply("hi", "en"))
    assert e.value.kind == "no_key"
    assert chat.messages == []


def test_request_shape_and_appended_history(tmp_path: Path) -> None:
    chat, client = make(tmp_path)
    assert asyncio.run(chat.reply("how are you", "de")) == "Hello there."
    call = client.beta.messages.calls[0]
    assert call["model"] == DEFAULT_MODEL
    assert call["output_config"] == {"effort": "low"}
    assert call["betas"] == [FALLBACK_BETA] and call["fallbacks"] == "default"
    assert call["cache_control"] == {"type": "ephemeral"}
    assert "thinking" not in call and "temperature" not in call
    assert call["messages"][0]["content"].startswith("[German, ") and call["messages"][0]["content"].endswith(
        "how are you"
    )
    asyncio.run(chat.reply("and you?", "en"))
    second = client.beta.messages.calls[1]["messages"]
    # Append only: the first two turns exactly as before, the answer as it came (its content blocks).
    assert second[:2] == chat.messages[:2] and second[0] == call["messages"][0]
    assert second[1]["role"] == "assistant" and second[1]["content"][0].text == "Hello there."
    assert [m["role"] for m in chat.messages] == ["user", "assistant", "user", "assistant"]
    assert client.beta.messages.calls[0]["system"] == client.beta.messages.calls[1]["system"]
    assert chat.last and chat.last["cached_tokens"] == 80


def test_haiku_has_no_fallback(tmp_path: Path) -> None:
    chat, client = make(tmp_path)
    assert "Haiku" in chat.set_model("claude-haiku-5-5")
    asyncio.run(chat.reply("hi", "en"))
    assert "fallbacks" not in client.beta.messages.calls[0]
    assert chat.set_model("gpt").startswith("refused")
    again, _ = make(tmp_path)
    assert again.model == "claude-haiku-5-5"  # saved


def test_interrupted_answer_keeps_what_was_said(tmp_path: Path) -> None:
    chat, client = make(tmp_path)
    client.beta.messages.pieces = ["One. ", "Two. ", "Three."]

    async def first_piece() -> None:
        gen = chat.stream("count", "en")
        async for _ in gen:
            break
        await gen.aclose()

    asyncio.run(first_piece())
    assert chat.messages[-1] == {"role": "assistant", "content": "One. ..."}
    asyncio.run(chat.reply("again", "en"))
    assert [m["role"] for m in chat.messages] == ["user", "assistant", "user", "assistant"]


def test_errors_leave_no_dangling_question(tmp_path: Path) -> None:
    import anthropic
    import httpx2 as httpx

    chat, client = make(tmp_path)
    client.beta.messages.error = anthropic.APIConnectionError(request=httpx.Request("POST", "https://x"))
    with pytest.raises(ClaudeError) as e:
        asyncio.run(chat.reply("hi", "en"))
    assert e.value.kind == "network" and chat.messages == []
    assert "no connection" in (chat.status()["error"] or "")
    client.beta.messages.error = None
    asyncio.run(chat.reply("hi", "en"))
    assert chat.status()["error"] is None


def test_refusal_is_not_kept(tmp_path: Path) -> None:
    chat, client = make(tmp_path)
    client.beta.messages.pieces = []
    client.beta.messages.stop = "refusal"
    assert asyncio.run(chat.reply("something", "en")) == ""
    assert chat.messages == []


def test_forgets_after_quiet(tmp_path: Path) -> None:
    chat, _ = make(tmp_path)
    asyncio.run(chat.reply("hi", "en"))
    chat._last_turn -= 601
    asyncio.run(chat.reply("hello again", "en"))
    assert len(chat.messages) == 2


def test_test_reports_the_error(tmp_path: Path) -> None:
    import anthropic
    import httpx2 as httpx

    chat, client = make(tmp_path)
    assert asyncio.run(chat.test()).startswith("works")
    req = httpx.Request("POST", "https://x")
    client.beta.messages.error = anthropic.AuthenticationError(
        "bad", response=httpx.Response(401, request=req), body=None
    )
    assert asyncio.run(chat.test()) == "failed: the API key was not accepted"


def test_explain_credit() -> None:
    import anthropic
    import httpx2 as httpx

    req = httpx.Request("POST", "https://x")
    exc = anthropic.BadRequestError(
        "Your credit balance is too low", response=httpx.Response(400, request=req), body=None
    )
    assert explain(exc).kind == "credit"


def test_prompt_and_user_text() -> None:
    p = system_prompt({"name": "Robo", "speaking_style": {"max_sentences_per_turn": 2, "avoid": ["lists"]}})
    assert "You are Robo" in p and "at most 2" in p and "Avoid lists." in p
    import time as _t

    now = _t.strptime("2026-12-02 09:05", "%Y-%m-%d %H:%M")
    assert user_text("hallo", "de", now) == "[German, Wednesday 09:05] hallo"


def test_console_key_is_redacted() -> None:
    line = f"claude key {KEY}"
    cmd = parse_command(line)
    assert cmd is not None and cmd.args == ("key", KEY)
    assert redact_secret(line) == "claude key ****"
    assert redact_secret("claude key remove") == "claude key remove"
    assert parse_command("claude ask de wie spät ist es").args == ("ask", "de", "wie spät ist es")
    assert parse_command("listen reply claude").args == ("reply", "claude")


def test_small_talk_setting(tmp_path: Path) -> None:
    from companion.llm.claude import SMALL_TALK_OFF, SMALL_TALK_ON

    chat, client = make(tmp_path)
    assert chat.small_talk is False and SMALL_TALK_OFF in chat.system  # off unless switched on
    asyncio.run(chat.reply("hi", "en"))
    assert "just answer" in client.beta.messages.calls[0]["system"]
    assert "small talk on" in chat.set_small_talk(True)
    assert chat.messages == [] and SMALL_TALK_ON in chat.system  # a new conversation with it
    asyncio.run(chat.reply("hi", "en"))
    assert "friendly chat" in client.beta.messages.calls[1]["system"]
    again, _ = make(tmp_path)
    assert again.small_talk is True and again.status()["small_talk"] is True
    cmd = parse_command("claude smalltalk off")
    assert cmd and cmd.args == ("smalltalk", "off")
