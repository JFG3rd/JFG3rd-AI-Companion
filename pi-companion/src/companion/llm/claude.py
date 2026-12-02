"""The conversation with Claude (M6 slice A): an async streaming client for spoken answers.

What the robot heard goes to the Anthropic API only in the ``claude`` reply mode. The API key
is entered on the control panel (kept in ``state/secrets.json``, see secret_store.py) or set as
``ANTHROPIC_API_KEY`` in the environment (which wins). The model is chosen on the panel
(saved in ``state/claude.json``); otherwise ``llm.model`` / ``CLAUDE_MODEL``; otherwise Opus 5.5.

The conversation is kept while you talk and forgotten after ten quiet minutes. The history is
only ever appended to (the API checks that earlier turns are unchanged), and the system prompt
stays the same for a whole conversation, so the prompt cache stays warm between turns. The
profile (profile.py: who you are, where the robot is, the notes) is read into it when a
conversation starts; a note made by voice meanwhile is added to the conversation as a turn.
"""

from __future__ import annotations

import asyncio
import contextlib
import json
import logging
import os
import re
import time
from collections.abc import AsyncIterator, Callable, Mapping
from pathlib import Path
from typing import Any

import yaml

from companion.secret_store import SecretStore, hint

log = logging.getLogger(__name__)

MODELS = {"claude-opus-5-5": "Opus 5.5", "claude-sonnet-5-5": "Sonnet 5.5", "claude-haiku-5-5": "Haiku 5.5"}
DEFAULT_MODEL = "claude-opus-5-5"
KEY_NAME = "anthropic_api_key"
# If Claude declines a request for a safety reason, the API answers with another model in the
# same call (server-side fallback; Opus and Sonnet only).
FALLBACK_BETA = "server-side-fallback-2026-07-01"
FALLBACK_MODELS = {"claude-opus-5-5", "claude-sonnet-5-5"}
EFFORT = "low"  # little thinking: spoken small talk, and the first word comes sooner
MAX_TOKENS = 4000  # thinking included; the answers themselves are a few sentences
FORGET_AFTER_S = 600.0  # a new conversation after ten quiet minutes
MAX_MESSAGES = 60  # then a new conversation (only whole histories are dropped, never edited)
TIMEOUT_S = 30.0
_KEY_OK = re.compile(r"^sk-ant-[A-Za-z0-9_\-]{20,200}$")
TIDY_MODEL = "claude-haiku-5-5"  # tidying a spoken note: small and fast
TIDY_TIMEOUT_S = 8.0
TIDY_PROMPT = """You tidy up a note that a person asked their robot companion to remember.
The words come from speech recognition and may contain mistakes: misheard words, wrong spellings of
names, places, foods or products. Reply with exactly two lines and nothing else:
NOTE: the note as a short fact about the person in the third person, in the language it was said in,
with obvious recognition mistakes fixed. Add nothing that was not said. If you cannot tell what was
meant, keep the words as they are.
SAY: a short spoken confirmation in the same language that addresses the person as "you" and repeats
the note, so they can hear whether it was understood.

Examples:
"I like ASAN T" ->
NOTE: Likes Assam tea.
SAY: Okay, I'll remember that you like Assam tea.
"ich trinke morgens Kaffee mit Hafermilch" ->
NOTE: Trinkt morgens Kaffee mit Hafermilch.
SAY: Okay, ich merke mir, dass du morgens Kaffee mit Hafermilch trinkst."""
DAYS = ("Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday")


class ClaudeError(RuntimeError):
    """Why there is no answer; ``kind`` is one of no_key, key, credit, busy, network, other."""

    def __init__(self, kind: str, text: str) -> None:
        super().__init__(text)
        self.kind = kind


SPOKEN_ERRORS = {
    "no_key": {"en": "I have no Claude API key yet. Please enter it on the control panel.",
               "de": "Ich habe noch keinen Claude API-Schlüssel. Bitte gib ihn im Kontrollfeld ein."},
    "key": {"en": "My Claude API key does not work. Please check it on the control panel.",
            "de": "Mein Claude API-Schlüssel funktioniert nicht. Bitte prüfe ihn im Kontrollfeld."},
    "credit": {"en": "The Claude account has no credit left.",
               "de": "Das Claude-Konto hat kein Guthaben mehr."},
    "busy": {"en": "Claude is busy right now. Please try again in a moment.",
             "de": "Claude ist gerade beschäftigt. Versuch es gleich noch einmal."},
    "network": {"en": "I cannot reach Claude right now.", "de": "Ich kann Claude gerade nicht erreichen."},
    "other": {"en": "Something went wrong with Claude.", "de": "Mit Claude ist etwas schiefgegangen."},
}  # fmt: skip


def explain(exc: BaseException) -> ClaudeError:
    """An API error as a ClaudeError the panel and the voice can say."""
    import anthropic

    if isinstance(exc, ClaudeError):
        return exc
    if isinstance(exc, anthropic.AuthenticationError):
        return ClaudeError("key", "the API key was not accepted")
    if isinstance(exc, anthropic.PermissionDeniedError):
        return ClaudeError("key", "the API key may not use this model")
    if isinstance(exc, anthropic.NotFoundError):
        return ClaudeError("other", "unknown model")
    if isinstance(exc, anthropic.RateLimitError):
        return ClaudeError("busy", "too many requests: try again shortly")
    if isinstance(exc, anthropic.BadRequestError) and "credit" in str(exc).lower():
        return ClaudeError("credit", "no credit left on the Anthropic account")
    if isinstance(exc, anthropic.APITimeoutError | anthropic.APIConnectionError):
        return ClaudeError("network", "no connection to Anthropic")
    if isinstance(exc, anthropic.APIStatusError):
        if exc.status_code >= 500:
            return ClaudeError("busy", f"Anthropic is busy or down ({exc.status_code})")
        return ClaudeError("other", f"API error {exc.status_code}")
    return ClaudeError("other", type(exc).__name__)


def system_prompt(personality: Mapping[str, Any]) -> str:
    """The fixed instructions (never changed while the companion runs: the cache depends on it)."""
    name = str(personality.get("name") or "StackChan")
    summary = " ".join(str(personality.get("summary") or "").split())
    style = personality.get("speaking_style") or {}
    most = int(style.get("max_sentences_per_turn") or 3)
    avoid = [str(a) for a in style.get("avoid") or []]
    lines = [
        f"You are {name}, a small robot companion. {summary}".strip(),
        "Your body: a StackChan head with an animated face that can look around and follow people with a "
        "radar, and a 7-inch display below it that shows your body and captions. You talk through a small "
        "speaker; people talk to you through a microphone.",
        "",
        "How you answer:",
        "- Everything you write is spoken aloud by a text-to-speech voice, so write plain spoken sentences: "
        "no markdown, lists, headings, emoji, links or code. Write numbers, times and units the way they "
        "are said.",
        f"- Keep it short: usually one or two sentences, at most {most}, unless asked for more.",
        "- Each user message starts with a note in square brackets: the language the speech was "
        "recognised in and the local time. Answer in that language (English or German). Never repeat the "
        "note.",
        "- The words come from speech recognition and may contain mistakes. Guess the likely meaning; if it "
        "makes no sense, ask briefly.",
        "- Be warm and natural, and ask a question back now and then. Do not claim to have done things in "
        "the world that you cannot do.",
        "- Commands like stop, privacy on, follow me, louder or quieter are handled by the robot itself "
        "before you see the message.",
    ]
    lines += [f"- Avoid {a}." for a in avoid]
    return "\n".join(lines)


def user_text(text: str, lang: str, now: time.struct_time | None = None) -> str:
    now = now or time.localtime()
    language = "German" if lang == "de" else "English"
    return f"[{language}, {DAYS[now.tm_wday]} {now.tm_hour:02d}:{now.tm_min:02d}] {text}"


class ClaudeChat:
    def __init__(
        self,
        secrets: SecretStore,
        settings_path: Path,
        personality_path: Path,
        config_model: str | None = None,
        env: Mapping[str, str] | None = None,
        client_factory: Callable[[str], Any] | None = None,
    ) -> None:
        self._secrets = secrets
        self._settings_path = settings_path
        self._env = os.environ if env is None else env
        self._client_factory = client_factory or _make_client
        self._client: Any = None
        self._client_key: str | None = None
        self.model = config_model if config_model in MODELS else DEFAULT_MODEL
        with contextlib.suppress(OSError, ValueError, TypeError, AttributeError):
            saved = json.loads(settings_path.read_text()).get("model")
            if saved in MODELS:
                self.model = saved
        personality: dict[str, Any] = {}
        with contextlib.suppress(OSError, yaml.YAMLError):
            personality = yaml.safe_load(personality_path.read_text()) or {}
        self.system = system_prompt(personality)
        self.profile: Any = None  # Profile (profile.py), set by the companion
        self._conv_system = self.system  # the system prompt of this conversation (with the profile)
        self.messages: list[dict[str, Any]] = []
        self._last_turn = 0.0
        self.last: dict[str, Any] | None = None  # timing and tokens of the last answer
        self.last_test: str | None = None
        self.last_error: str | None = None

    # ------------------------------------------------------------------ settings
    def _key(self) -> tuple[str | None, str | None]:
        if self._env.get("ANTHROPIC_API_KEY"):
            return self._env["ANTHROPIC_API_KEY"], "environment"
        key = self._secrets.get(KEY_NAME)
        return (key, "panel") if key else (None, None)

    def set_key(self, key: str) -> str:
        key = key.strip()
        if not _KEY_OK.match(key):
            return "refused: that does not look like an Anthropic API key (it starts with sk-ant-)"
        self._secrets.set(KEY_NAME, key)
        self._client = None
        self.last_test = None
        log.info("claude: API key set on the panel (%s)", hint(key))
        note = (
            " (ANTHROPIC_API_KEY in the environment still wins)" if self._env.get("ANTHROPIC_API_KEY") else ""
        )
        return f"API key saved, {hint(key)}{note}; press Test to check it"

    def remove_key(self) -> str:
        removed = self._secrets.remove(KEY_NAME)
        self._client = None
        self.last_test = None
        if removed:
            log.info("claude: API key removed")
        return "API key removed" if removed else "no API key was saved"

    def set_model(self, model: str) -> str:
        if model not in MODELS:
            return f"refused: the model is one of {', '.join(MODELS)}"
        self.model = model
        self._settings_path.parent.mkdir(parents=True, exist_ok=True)
        self._settings_path.write_text(json.dumps({"model": model}))
        self.forget()  # thinking from one model is not read by another: start fresh
        return f"Claude model: {MODELS[model]} ({model})"

    def forget(self) -> str:
        self.messages = []
        return "conversation forgotten"

    def _system_now(self) -> str:
        extra = self.profile.prompt() if self.profile is not None else ""
        return f"{self.system}\n\n{extra}" if extra else self.system

    def noted(self, what: str, lang: str) -> None:
        """A note was made or dropped by voice: the running conversation hears of it (a new one
        reads the profile anyway). Appended as a turn pair, so earlier turns stay unchanged."""
        if not self.messages or self.messages[-1]["role"] != "assistant":
            return
        self.messages.append({"role": "user", "content": user_text(f"({what})", lang)})
        self.messages.append({"role": "assistant", "content": "Okay."})

    def status(self) -> dict[str, Any]:
        """JSON-ready, for the control panel (never the key itself)."""
        key, source = self._key()
        return {
            "key": hint(key),
            "key_source": source,
            "model": self.model,
            "models": [{"id": m, "name": n} for m, n in MODELS.items()],
            "turns": sum(1 for m in self.messages if m["role"] == "user"),
            "last": self.last,
            "last_test": self.last_test,
            "error": self.last_error,
        }

    def describe(self) -> str:
        s = self.status()
        key = f"key {s['key']} ({s['key_source']})" if s["key"] else "no API key (enter it on the panel)"
        last = s["last"]
        timing = (
            f"; last answer: first words after {last['first_s']} s, {last['total_s']} s in all"
            if last
            else ""
        )
        return f"Claude: {MODELS[self.model]}, {key}, {s['turns']} turns in this conversation{timing}"

    # ------------------------------------------------------------------ the API
    def _api(self) -> Any:
        key, _ = self._key()
        if not key:
            raise ClaudeError("no_key", "no API key: enter it on the Claude card")
        if self._client is None or self._client_key != key:
            self._client = self._client_factory(key)
            self._client_key = key
        return self._client.beta.messages

    def _request(self, messages: list[dict[str, Any]], max_tokens: int = MAX_TOKENS) -> dict[str, Any]:
        kwargs: dict[str, Any] = {
            "model": self.model,
            "max_tokens": max_tokens,
            "system": self._conv_system,
            "messages": messages,
            "output_config": {"effort": EFFORT},
            "cache_control": {"type": "ephemeral"},  # the conversation so far is cached for the next turn
        }
        if self.model in FALLBACK_MODELS:
            kwargs["betas"] = [FALLBACK_BETA]
            kwargs["fallbacks"] = "default"
        return kwargs

    async def test(self) -> str:
        """One tiny request: is the key good, is there credit, is the network up?"""
        try:
            api = self._api()
            started = time.monotonic()
            async with api.stream(
                **self._request([{"role": "user", "content": "Reply with the single word: ready"}], 1000)
            ) as s:
                final = await s.get_final_message()
            said = "".join(b.text for b in final.content if getattr(b, "type", "") == "text").strip()
            self.last_test = (
                f"works: {MODELS.get(self.model, self.model)} answered in "
                f"{time.monotonic() - started:.1f} s ({said[:20]!r})"
            )
            self.last_error = None
        except Exception as exc:
            self.last_test = f"failed: {explain(exc)}"
        return self.last_test

    async def tidy_note(self, text: str, lang: str) -> tuple[str, str] | None:
        """A spoken note with recognition mistakes fixed, and what to say back:
        (note, confirmation); None if Claude cannot be asked (then the words are kept as heard)."""
        try:
            api = self._api()
            request = {
                "model": TIDY_MODEL,
                "max_tokens": 400,
                "system": TIDY_PROMPT,
                "messages": [
                    {"role": "user", "content": f"[{'German' if lang == 'de' else 'English'}] {text}"}
                ],
            }

            async def ask() -> Any:
                async with api.stream(**request) as s:
                    return await s.get_final_message()

            final = await asyncio.wait_for(ask(), TIDY_TIMEOUT_S)
        except Exception as exc:  # no key, no network, slow: keep the note as heard
            log.info(
                "claude: note kept as heard (%s)",
                explain(exc) if not isinstance(exc, TimeoutError) else "slow",
            )
            return None
        said = "".join(b.text for b in final.content if getattr(b, "type", "") == "text")
        note = re.search(r"^\s*NOTE:\s*(.+)$", said, re.MULTILINE)
        say = re.search(r"^\s*SAY:\s*(.+)$", said, re.MULTILINE)
        if not note or not say:
            return None
        return note.group(1).strip(), say.group(1).strip()

    async def stream(self, text: str, lang: str) -> AsyncIterator[str]:
        """Claude's answer to what was heard, as it is written (text pieces).

        Raises ClaudeError. If the caller stops early (you interrupted it), the part said so far
        stays in the conversation."""
        api = self._api()
        if self.messages and (
            time.monotonic() - self._last_turn > FORGET_AFTER_S or len(self.messages) >= MAX_MESSAGES
        ):
            self.forget()
        if self.messages and self.messages[-1]["role"] == "user":
            self.messages.pop()  # an unanswered question (an error): never two user turns in a row
        if not self.messages:
            self._conv_system = self._system_now()
        self.messages.append({"role": "user", "content": user_text(text, lang)})
        started = time.monotonic()
        first: float | None = None
        pieces: list[str] = []
        final: Any = None
        try:
            async with api.stream(**self._request(self.messages)) as s:
                async for piece in s.text_stream:
                    if first is None:
                        first = time.monotonic() - started
                    pieces.append(piece)
                    yield piece
                final = await s.get_final_message()
        except ClaudeError:
            raise
        except Exception as exc:
            err = explain(exc)
            self.last_error = str(err)
            if err.kind == "other":
                log.warning("claude: %s", err, exc_info=exc)
            else:
                log.warning("claude: %s", err)
            raise err from exc
        finally:
            self._close_turn(final, "".join(pieces))
            self._last_turn = time.monotonic()
        self.last_error = None
        usage = getattr(final, "usage", None)
        self.last = {
            "when": time.strftime("%H:%M:%S"),
            "model": getattr(final, "model", self.model),
            "first_s": round(first if first is not None else time.monotonic() - started, 1),
            "total_s": round(time.monotonic() - started, 1),
            "input_tokens": getattr(usage, "input_tokens", None),
            "cached_tokens": getattr(usage, "cache_read_input_tokens", None),
            "output_tokens": getattr(usage, "output_tokens", None),
            "stop": getattr(final, "stop_reason", None),
        }
        log.info(
            "claude: %s, first words after %.1f s, %.1f s in all (%s in, %s cached, %s out)",
            self.last["model"], self.last["first_s"], self.last["total_s"],
            self.last["input_tokens"], self.last["cached_tokens"], self.last["output_tokens"],
        )  # fmt: skip

    def _close_turn(self, final: Any, said: str) -> None:
        """Append the answer (append only: earlier turns are never changed)."""
        if final is not None and getattr(final, "stop_reason", None) != "refusal":
            # The whole answer, thinking blocks included, exactly as it came.
            self.messages.append({"role": "assistant", "content": final.content})
        elif said.strip():
            # Interrupted (or declined part way): what was said so far.
            self.messages.append({"role": "assistant", "content": said.strip() + " ..."})
        elif self.messages and self.messages[-1]["role"] == "user":
            self.messages.pop()  # nothing came back: as if it had not been asked

    async def reply(self, text: str, lang: str) -> str:
        """The whole answer at once (slice A; slice B speaks it sentence by sentence)."""
        return "".join([piece async for piece in self.stream(text, lang)]).strip()


def _make_client(key: str) -> Any:
    import anthropic

    return anthropic.AsyncAnthropic(api_key=key, timeout=TIMEOUT_S, max_retries=1)
