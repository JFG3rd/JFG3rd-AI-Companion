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

from companion.llm.costs import usage_cost
from companion.llm.robot_tools import NOTE as SCHEDULE_NOTE
from companion.llm.robot_tools import SCHEDULE_TOOL_NAMES, SCHEDULE_TOOLS, run_schedule_tool
from companion.llm.tags import TagFilter, strip_tags
from companion.llm.weather import TOOL as WEATHER_TOOL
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
MAX_TOKENS_SCREEN = 16000  # typed on the workspace page and read there: as long as it needs to be
FORGET_AFTER_S = 600.0  # a new conversation after ten quiet minutes
MAX_MESSAGES = 60  # then a new conversation (only whole histories are dropped, never edited)
TIMEOUT_S = 30.0
_KEY_OK = re.compile(r"^sk-ant-[A-Za-z0-9_\-]{20,200}$")
WEB_SEARCH_MAX = 3  # searches per answer ($10 per 1000 searches)
MAX_ROUNDS = 5  # tool calls and their results within one answer
TOOLS_NOTE = (
    "Tools: you can look up the weather (get_weather){web}. Use them when the answer depends on current "
    "information. Do not announce that you are looking something up and do not read out web addresses; "
    "just give the answer, in a sentence or two. Call get_weather for every question about the weather, even "
    "if you looked it up earlier in this conversation: the robot shows the weather on its display from that "
    "call, and it is cheap (the forecast is kept for a while)."
)
HAIKU = "claude-haiku-5-5"
# Which model answers (user, 2026-12-03): "fixed" the chosen model; "haiku" Haiku, the stronger model
# when you say "think harder"; "auto" Haiku, which hands a question to the stronger model itself.
MODES = ("fixed", "haiku", "auto")
DEFAULT_MODE = "haiku"
DEEP_EFFORT = "medium"  # "think harder": the stronger model, thinking more
THINK_HARDER = re.compile(
    r"\b(?:think (?:harder|carefully|it through|about it carefully|properly|again)"
    r"|denk (?:genauer|gründlich|gruendlich|nochmal|noch mal|scharf|richtig|besser) nach"
    r"|überleg (?:genau|gründlich|nochmal|noch mal)|ueberleg (?:genau|gruendlich))\b[\s,.:;!?-]*",
    re.IGNORECASE,
)
ESCALATE_TOOL = {
    "name": "ask_opus",
    "description": (
        "Hand this question to a stronger model when you cannot answer it well yourself: it needs careful "
        "reasoning, expert knowledge, calculations, planning, nuanced personal advice or a long explanation. "
        "Call it at once, before writing anything. Simple questions, small talk and the weather you answer "
        "yourself."
    ),
    "input_schema": {
        "type": "object",
        "properties": {"reason": {"type": "string", "description": "A few words on why."}},
        "additionalProperties": False,
    },
    "eager_input_streaming": True,
}
ESCALATE_NOTE = (
    "If a question needs more than you can answer well (careful reasoning, expert knowledge, calculations, "
    "planning, nuanced advice), call ask_opus at once instead of answering."
)
ESCALATE_SAY = {"en": "Let me think about that properly.", "de": "Moment, da denke ich genauer nach."}
# Said once a day after an answer (CostBook.warning() keys), English and German.
COST_NOTICES = {
    "near_day": (
        "By the way, I've used most of today's Claude budget.",
        "Übrigens, ich habe den Großteil des heutigen Claude-Budgets verbraucht.",
    ),
    "near_month": (
        "By the way, I've used most of this month's Claude budget.",
        "Übrigens, ich habe den Großteil des Claude-Budgets für diesen Monat verbraucht.",
    ),
    "near_low": (
        "By the way, the Claude credit is running low.",
        "Übrigens, das Claude-Guthaben wird knapp.",
    ),
    "over_day": (
        "Today's Claude budget is used up, so I'm answering with the smaller model now.",
        "Das heutige Claude-Budget ist aufgebraucht, deshalb antworte ich jetzt mit dem kleineren Modell.",
    ),
    "over_month": (
        "This month's Claude budget is used up, so I'm answering with the smaller model now.",
        "Das Claude-Budget für diesen Monat ist aufgebraucht, deshalb antworte ich jetzt mit dem kleineren "
        "Modell.",
    ),
    "over_credit": (
        "The Claude credit I know of is used up. Please top it up and enter it on the control panel.",
        "Das Claude-Guthaben ist nach meiner Rechnung aufgebraucht. Bitte lade es auf und trage es im "
        "Kontrollfeld ein.",
    ),
}
TIDY_MODEL = HAIKU  # tidying a spoken note: small and fast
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
    "budget": {"en": "I've reached the Claude budget, so I'm keeping my answers simple.",
               "de": "Das Claude-Budget ist erreicht, deshalb antworte ich jetzt einfacher."},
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


SMALL_TALK_ON = (
    "- Be warm and natural, and ask a question back now and then, as in a friendly chat. Do not claim to "
    "have done things in the world that you cannot do."
)
SMALL_TALK_OFF = (
    "- Be warm and natural, but just answer: do not end with a question, an offer or a suggestion of what "
    "else you could do. Ask back only when you truly cannot answer without knowing something. Do not claim "
    "to have done things in the world that you cannot do."
)


EMOTION_TAGS = (
    "- Show how you feel: start each answer with one tag in square brackets, one of [happy], [sad], "
    "[surprised], [curious], [thinking], [sleepy], [excited], [angry] or [neutral], with a strength from 0.1 "
    "to 1 if it is mild or strong ([happy 0.4], [excited 0.9]). Add another tag before a later sentence only "
    "when the feeling changes. Whenever you answer yes, agree or confirm, put [nod] right before that "
    "sentence; whenever you answer no or disagree, put [shake]; when someone shares something personal or "
    'you show sympathy or warm interest, put [lean_in]. Example: "[happy][nod] Yes, Boston is the '
    'capital of Massachusetts." The tags are not spoken or shown: they move your face, body and head. Use '
    "[angry] only playfully."
)


def system_prompt(personality: Mapping[str, Any], small_talk: bool = False, emotions: bool = True) -> str:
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
        '- A note that starts with "Typed" means the message was typed (or pasted, perhaps with pictures '
        'or documents) on the robot\'s workspace page. If the note also says "on screen", your answer is '
        "read there and not spoken: answer in the language of the message, as fully as it needs, and "
        "markdown is fine. Otherwise it is spoken as usual.",
        "- The words come from speech recognition and may contain mistakes. Guess the likely meaning; if it "
        "makes no sense, ask briefly.",
        SMALL_TALK_ON if small_talk else SMALL_TALK_OFF,
        *([EMOTION_TAGS] if emotions else []),
        "- Commands like stop, privacy on, follow me, louder or quieter are handled by the robot itself "
        "before you see the message.",
    ]
    lines += [f"- Avoid {a}." for a in avoid]
    return "\n".join(lines)


def user_text(text: str, lang: str, now: time.struct_time | None = None, typed: str | None = None) -> str:
    """The message with its note: typed None (heard), "spoken" (typed, the answer spoken) or "screen"
    (typed, the answer read on the workspace page)."""
    now = now or time.localtime()
    language = "German" if lang == "de" else "English"
    how = {"spoken": f"Typed, {language}", "screen": "Typed, on screen"}.get(typed or "", language)
    return f"[{how}, {DAYS[now.tm_wday]} {now.tm_hour:02d}:{now.tm_min:02d}] {text}"


def user_content(text: str, lang: str, typed: str | None = None, attachments: list[Any] | None = None) -> Any:
    """A user turn's content: the text, or the attachments (workspace.Attachment), then the text."""
    note = user_text(text, lang, typed=typed)
    if not attachments:
        return note
    return [*(a.block for a in attachments), {"type": "text", "text": note}]


def is_question(m: dict[str, Any]) -> bool:
    """A user turn that someone asked (not tool results)."""
    c = m["content"]
    return m["role"] == "user" and (isinstance(c, str) or not any(_kind(b) == "tool_result" for b in c))


def _kind(block: Any) -> str:
    return block.get("type", "") if isinstance(block, dict) else getattr(block, "type", "")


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
        self._personality = personality
        self.small_talk = False  # asks back and chats on; off: just answers (user, 2026-12-03)
        self.mode = DEFAULT_MODE
        with contextlib.suppress(OSError, ValueError, TypeError, AttributeError):
            saved_mode = json.loads(settings_path.read_text()).get("mode")
            if saved_mode in MODES:
                self.mode = saved_mode
        self._effort = EFFORT  # this answer's effort ("think harder": DEEP_EFFORT)
        self._escalate = False  # this answer may be handed to the stronger model (auto)
        self._last_question = ""
        with contextlib.suppress(OSError, ValueError, TypeError, AttributeError):
            self.small_talk = bool(json.loads(settings_path.read_text()).get("small_talk", False))
        self.emotions = True  # emotion and gesture tags (slice C)
        with contextlib.suppress(OSError, ValueError, TypeError, AttributeError):
            self.emotions = bool(json.loads(settings_path.read_text()).get("emotions", True))
        self.system = system_prompt(personality, self.small_talk, self.emotions)
        self.profile: Any = None  # Profile (profile.py), set by the companion
        self.weather: Any = None  # Weather (weather.py), the get_weather tool; set by the companion
        self.schedule: Any = None  # Schedule (schedule.py): the reminder tools (2026-12-08)
        self.web_search = True
        self.costs: Any = None  # CostBook (costs.py); set by the companion
        self.notice: str | None = None  # a cost warning to say after the next answer
        # Called after a tool ran, with (tool name, language): the weather card shows at once.
        self.on_tool: Callable[[str, str], Any] | None = None
        self._lang = "en"
        with contextlib.suppress(OSError, ValueError, TypeError, AttributeError):
            self.web_search = bool(json.loads(settings_path.read_text()).get("web_search", True))
        # The system prompt and the tools of this conversation (fixed while it lasts: the cache).
        self._conv_system = self.system
        self._conv_tools: list[dict[str, Any]] = []
        self._conv_model = self.model
        self.messages: list[dict[str, Any]] = []
        self.log: Any = None  # ConversationLog (workspace.py): the workspace page shows it
        self.busy = False  # an answer is being written (one at a time)
        self._shown = TagFilter()  # the answer for the workspace page, without its tags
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
        self._save_settings()
        self.forget()  # thinking from one model is not read by another: start fresh
        return f"Claude model: {MODELS[model]} ({model})"

    def set_web_search(self, on: bool) -> str:
        self.web_search = on
        self._save_settings()
        self.forget()  # the tools are fixed for a conversation
        return f"web search {'on' if on else 'off'} (from a new conversation)"

    def set_mode(self, mode: str) -> str:
        """fixed (the chosen model), haiku (Haiku; "think harder" for the stronger one) or auto."""
        if mode not in MODES:
            return f"refused: the mode is one of {', '.join(MODES)}"
        self.mode = mode
        self._save_settings()
        self.forget()
        strong = MODELS[self.strong()]
        return {
            "fixed": f"always {MODELS[self.model]}",
            "haiku": f'Haiku answers; "think harder" asks {strong}',
            "auto": f"Haiku answers and hands hard questions to {strong} itself",
        }[mode]

    def strong(self) -> str:
        """The stronger model for "think harder" and auto: the chosen one, or Opus if Haiku is chosen."""
        return self.model if self.model != HAIKU else DEFAULT_MODEL

    def set_small_talk(self, on: bool) -> str:
        """Small talk on (asks back, chats on) or off (just answers); from a new conversation."""
        self.small_talk = on
        self.system = system_prompt(self._personality, on, self.emotions)
        self._save_settings()
        self.forget()  # the system prompt is fixed for a conversation
        return "small talk on: it chats and asks back" if on else "small talk off: it just answers"

    def set_emotions(self, on: bool) -> str:
        """Claude tags its sentences with emotions and nods (on) or not; from a new conversation."""
        self.emotions = on
        self.system = system_prompt(self._personality, self.small_talk, on)
        self._save_settings()
        self.forget()
        return "emotions on: the face and head follow the answer" if on else "emotions off"

    def _save_settings(self) -> None:
        self._settings_path.parent.mkdir(parents=True, exist_ok=True)
        data = {"model": self.model, "web_search": self.web_search, "small_talk": self.small_talk}
        data["mode"] = self.mode
        data["emotions"] = self.emotions
        self._settings_path.write_text(json.dumps(data))

    def forget(self) -> str:
        self.messages = []
        if self.log is not None:
            self.log.reset()
        return "conversation forgotten"

    def _system_now(self, escalate: bool = False) -> str:
        parts = [self.system]
        if escalate:
            parts.append(ESCALATE_NOTE)
        if self.weather is not None:
            parts.append(TOOLS_NOTE.format(web=" and search the web (web_search)" if self.web_search else ""))
        if self.schedule is not None:
            parts.append(SCHEDULE_NOTE)
        if self.profile is not None and (extra := self.profile.prompt()):
            parts.append(extra)
        return "\n\n".join(parts)

    async def _location(self) -> dict[str, Any] | None:
        """Where the robot is, for the web search (city, country, time zone)."""
        here = self.profile.here() if self.profile is not None else None
        if not here:
            return None
        loc: dict[str, Any] = {"type": "approximate", "city": here["city"].split(",")[0].strip()}
        if self.weather is not None:
            with contextlib.suppress(Exception):
                found = await asyncio.to_thread(self.weather.find, here["city"])
                loc["city"] = found["name"]
                if found.get("country_code"):
                    loc["country"] = found["country_code"]
                if found.get("timezone"):
                    loc["timezone"] = found["timezone"]
        return loc

    async def _tools_now(self, model: str, escalate: bool = False) -> list[dict[str, Any]]:
        tools: list[dict[str, Any]] = [ESCALATE_TOOL] if escalate else []
        if self.weather is not None:
            tools.append(WEATHER_TOOL)
        if self.schedule is not None:
            tools.extend(SCHEDULE_TOOLS)
        if self.web_search:
            # Dynamic filtering (the 20260209 version) is for Opus and Sonnet; Haiku has the basic one.
            kind = "web_search_20250305" if model == HAIKU else "web_search_20260209"
            search: dict[str, Any] = {"type": kind, "name": "web_search", "max_uses": WEB_SEARCH_MAX}
            if loc := await self._location():
                search["user_location"] = loc
            tools.append(search)
        return tools

    async def _run_tool(self, block: Any) -> dict[str, Any]:
        if block.name == "get_weather" and self.weather is not None:
            text, error = await self.weather.run(block.input)
        elif block.name in SCHEDULE_TOOL_NAMES and self.schedule is not None:
            text, error = run_schedule_tool(self.schedule, block.name, block.input, self._lang)
        else:
            text, error = f"Error: there is no tool called {block.name}", True
        result: dict[str, Any] = {"type": "tool_result", "tool_use_id": block.id, "content": text}
        if error:
            result["is_error"] = True
        log.info("claude: tool %s%s", block.name, " (error)" if error else "")
        if not error and self.on_tool is not None:
            with contextlib.suppress(Exception):
                self.on_tool(block.name, self._lang)
        return result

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
            "turns": sum(1 for m in self.messages if is_question(m)),
            "busy": self.busy,
            "web_search": self.web_search,
            "small_talk": self.small_talk,
            "emotions": self.emotions,
            "mode": self.mode,
            "strong": self.strong(),
            "weather": self.weather is not None,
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

    def _request(
        self,
        messages: list[dict[str, Any]],
        max_tokens: int = MAX_TOKENS,
        tools: list[dict[str, Any]] | None = None,
        model: str | None = None,
    ) -> dict[str, Any]:
        """The request's arguments."""
        model = model or self.model
        kwargs: dict[str, Any] = {
            "model": model,
            "max_tokens": max_tokens,
            "system": self._conv_system,
            "messages": messages,
            "output_config": {"effort": self._effort},
            "cache_control": {"type": "ephemeral"},  # the conversation so far is cached for the next turn
        }
        if tools:
            kwargs["tools"] = tools
        if model in FALLBACK_MODELS:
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
            self._charge(final, self.model)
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
            self._charge(final, TIDY_MODEL)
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

    async def stream(
        self,
        text: str,
        lang: str,
        attachments: list[Any] | None = None,
        typed: str | None = None,
        source: str = "voice",
    ) -> AsyncIterator[str]:
        """Claude's answer to what was heard, as it is written (text pieces); tool calls (the
        weather) are answered on the way, web searches run at Anthropic. From the workspace page:
        typed ("spoken" or "screen", see user_text) and pictures and documents (workspace.Attachment).

        Raises ClaudeError. If the caller stops early (you interrupted it), the part said so far
        stays in the conversation."""
        if self.busy:
            raise ClaudeError("busy", "still answering the last question")
        api = self._api()
        if self.messages and (
            time.monotonic() - self._last_turn > FORGET_AFTER_S or len(self.messages) >= MAX_MESSAGES
        ):
            self.forget()
        if self.messages and self.messages[-1]["role"] == "user":
            self.messages.pop()  # an unanswered question (an error): never two user turns in a row
        self._lang = lang
        deep, text = self._think_harder(text)
        model = self._model_now(lang, deep)
        if not self.messages:
            self._conv_system = self._system_now(self._escalate)
            self._conv_tools = await self._tools_now(model, self._escalate)
            self._conv_model = model
        elif model != self._conv_model:
            # Another model this time ("think harder", a budget, the mode): the conversation goes on with
            # it as plain text (thinking is read only by the model that wrote it).
            self.messages = plain_history(self.messages)
            self._conv_system = self._system_now(self._escalate)
            self._conv_tools = await self._tools_now(model, self._escalate)
            self._conv_model = model
        self._last_question = text
        start = len(self.messages)
        self.messages.append({"role": "user", "content": user_content(text, lang, typed, attachments)})
        max_tokens = MAX_TOKENS_SCREEN if typed == "screen" else MAX_TOKENS
        answer_id: int | None = None
        error: str | None = None
        self._shown = TagFilter()  # the workspace page gets the answer without its tags
        if self.log is not None:
            self.log.question(text, source, attachments)
            answer_id = self.log.answer(self._conv_model)
        self.busy = True
        started = time.monotonic()
        first: float | None = None
        pieces: list[str] = []
        final: Any = None
        done = False
        totals: dict[str, Any] = {
            "input_tokens": 0,
            "cached_tokens": 0,
            "output_tokens": 0,
            "searches": 0,
            "cost_usd": 0.0,
        }
        used: list[str] = []
        sources: dict[str, str] = {}
        try:
            for round_no in range(1, MAX_ROUNDS + 1):
                final = None
                gap = bool(pieces) and not pieces[-1].endswith((" ", "\n"))
                request = self._request(
                    self.messages, max_tokens, tools=self._conv_tools, model=self._conv_model
                )
                async with api.stream(**request) as s:
                    async for piece in s.text_stream:
                        if first is None:
                            first = time.monotonic() - started
                        if gap:
                            pieces.append(" ")
                            self._logged(answer_id, " ")
                            yield " "
                            gap = False
                        pieces.append(piece)
                        self._logged(answer_id, piece)
                        yield piece
                    final = await s.get_final_message()
                _count(final, totals, used, sources)
                totals["cost_usd"] += self._charge(final, self._conv_model)
                stop = getattr(final, "stop_reason", None)
                if stop == "pause_turn" and round_no < MAX_ROUNDS:
                    self._add_assistant(final.content)  # a long search: send it back, it goes on
                    continue
                calls = [b for b in final.content if getattr(b, "type", "") == "tool_use"]
                if any(b.name == ESCALATE_TOOL["name"] for b in calls) and self._escalate:
                    # Auto: Haiku hands the question on. Its turn is dropped; the stronger model answers
                    # the same question, with the conversation so far as plain text.
                    reason = next((b.input for b in calls if b.name == ESCALATE_TOOL["name"]), {})
                    log.info("claude: Haiku hands the question to %s (%s)", self.strong(), reason)
                    history = plain_history(self.messages[:start])
                    self.messages = [*history, self.messages[start]]
                    start = len(history)
                    self._escalate = False
                    self._effort = EFFORT
                    self._conv_model = self.strong()
                    self._conv_system = self._system_now()
                    self._conv_tools = await self._tools_now(self._conv_model)
                    used.append(ESCALATE_TOOL["name"])
                    say = ESCALATE_SAY["de" if lang == "de" else "en"] + " "
                    pieces.append(say)
                    self._logged(answer_id, say)
                    yield say
                    continue
                if stop == "tool_use" and calls and round_no < MAX_ROUNDS:
                    self._add_assistant(final.content)
                    self.messages.append(
                        {"role": "user", "content": [await self._run_tool(b) for b in calls]}
                    )
                    used += [b.name for b in calls]
                    continue
                break
            done = True
        except ClaudeError as exc:
            error = str(exc)
            raise
        except Exception as exc:
            err = explain(exc)
            error = str(err)
            self.last_error = str(err)
            if err.kind == "other":
                log.warning("claude: %s", err, exc_info=exc)
            else:
                log.warning("claude: %s", err)
            raise err from exc
        finally:
            self.busy = False
            self._close_turn(start, final if done else None, "".join(pieces))
            self._last_turn = time.monotonic()
            if self.log is not None and answer_id is not None:
                self.log.delta(answer_id, self._shown.flush())
                self.log.done(
                    answer_id,
                    model=getattr(final, "model", None) or self._conv_model,
                    cost=round(totals["cost_usd"], 5),
                    sources=[{"url": u, "title": t} for u, t in list(sources.items())[:5]],
                    interrupted=not done and error is None,
                    error=error,
                )
        self.last_error = None
        if self.costs is not None and (key := self.costs.warning()) in COST_NOTICES:
            self.notice = COST_NOTICES[key][1 if lang == "de" else 0]
        totals["cost_usd"] = round(totals["cost_usd"], 5)
        self.last = {
            "when": time.strftime("%H:%M:%S"),
            "model": getattr(final, "model", self.model),
            "first_s": round(first if first is not None else time.monotonic() - started, 1),
            "total_s": round(time.monotonic() - started, 1),
            **totals,
            "tools": used,
            "sources": [{"url": u, "title": t} for u, t in list(sources.items())[:5]],
            "stop": getattr(final, "stop_reason", None),
        }
        log.info(
            "claude: %s, first words after %.1f s, %.1f s in all (%s in, %s cached, %s out; tools %s)",
            self.last["model"], self.last["first_s"], self.last["total_s"],
            totals["input_tokens"], totals["cached_tokens"], totals["output_tokens"], used or "none",
        )  # fmt: skip

    def _logged(self, answer_id: int | None, piece: str) -> None:
        if self.log is not None and answer_id is not None:
            self.log.delta(answer_id, self._shown.feed(piece))

    def _add_assistant(self, content: Any) -> None:
        """An assistant turn; a paused turn's continuation is added to it (its content extended)."""
        if self.messages and self.messages[-1]["role"] == "assistant":
            prev = self.messages[-1]["content"]
            self.messages[-1] = {"role": "assistant", "content": [*prev, *content]}
        else:
            self.messages.append({"role": "assistant", "content": content})

    def _close_turn(self, start: int, final: Any, said: str) -> None:
        """Finish the turn that began at ``start`` (append only: earlier turns never change)."""
        if final is not None and getattr(final, "stop_reason", None) not in (
            "refusal",
            "tool_use",
            "pause_turn",
        ):
            # The whole answer, thinking blocks and tool calls included, exactly as it came.
            self._add_assistant(final.content)
            return
        del self.messages[start + 1 :]  # an unfinished tool round must not stay
        if said.strip():
            # Interrupted (or declined part way): what was said so far.
            self.messages.append({"role": "assistant", "content": said.strip() + " ..."})
        else:
            del self.messages[start:]  # nothing came back: as if it had not been asked

    async def reply(self, text: str, lang: str) -> str:
        """The whole answer at once (slice A; slice B speaks it sentence by sentence), with a cost
        warning after it once a day."""
        answer = strip_tags("".join([piece async for piece in self.stream(text, lang)])).strip()
        notice = self.take_notice()
        return f"{answer} {notice}".strip() if notice else answer

    def take_notice(self) -> str | None:
        notice, self.notice = self.notice, None
        return notice

    def _think_harder(self, text: str) -> tuple[bool, str]:
        """ "Think harder" anywhere in what was said: (True, the question without it). Said on its own,
        the question is the previous one again."""
        if not THINK_HARDER.search(text):
            return False, text
        rest = " ".join(THINK_HARDER.sub(" ", text).split()).lstrip(" ,.:;!?-")
        if len(rest.split()) < 2 and self._last_question:
            return True, self._last_question
        return True, rest or text

    def _model_now(self, lang: str, deep: bool = False) -> str:
        """This answer's model (and its effort, and whether it may be handed on): the mode decides;
        Haiku when a budget is used up (or no answer at all: "simple")."""
        self._effort, self._escalate = EFFORT, False
        if self.costs is None or self.costs.state()[0] != "over":
            if deep:
                self._effort = DEEP_EFFORT
                return self.strong()
            if self.mode == "fixed":
                return self.model
            self._escalate = self.mode == "auto" and self.strong() != HAIKU
            return HAIKU
        which = self.costs.state()[1]
        key = self.costs.warning()
        if self.costs.limit_action == "simple":
            raise ClaudeError("budget", f"the Claude {which} budget is used up")
        if key in COST_NOTICES:
            self.notice = COST_NOTICES[key][1 if lang == "de" else 0]  # said after this answer
        return HAIKU

    def _charge(self, final: Any, model: str) -> float:
        """Book one response's cost; returns it (USD)."""
        cost = usage_cost(getattr(final, "model", None) or model, getattr(final, "usage", None))
        if self.costs is not None:
            self.costs.add(cost)
        return cost


def _make_client(key: str) -> Any:
    import anthropic

    return anthropic.AsyncAnthropic(api_key=key, timeout=TIMEOUT_S, max_retries=1)


def _count(final: Any, totals: dict[str, int], used: list[str], sources: dict[str, str]) -> None:
    """Add one response's tokens, web searches and cited sources to the answer's totals."""
    usage = getattr(final, "usage", None)
    totals["input_tokens"] += getattr(usage, "input_tokens", 0) or 0
    totals["cached_tokens"] += getattr(usage, "cache_read_input_tokens", 0) or 0
    totals["output_tokens"] += getattr(usage, "output_tokens", 0) or 0
    searches = getattr(getattr(usage, "server_tool_use", None), "web_search_requests", 0) or 0
    totals["searches"] += searches
    used += ["web_search"] * searches
    for block in getattr(final, "content", []) or []:
        for c in getattr(block, "citations", None) or []:
            url = getattr(c, "url", None)
            if url and url not in sources:
                sources[url] = getattr(c, "title", None) or url


def plain_history(messages: list[dict[str, Any]]) -> list[dict[str, Any]]:
    """The conversation as plain text turns (what was asked, what was answered), for another model."""
    out: list[dict[str, Any]] = []
    for m in messages:
        content = m["content"]
        if m["role"] == "user":
            if is_question(m):  # tool results are left out
                out.append({"role": "user", "content": content})
            continue
        text = (
            content
            if isinstance(content, str)
            else " ".join(
                b.text for b in content if getattr(b, "type", "") == "text" and getattr(b, "text", "")
            )
        )
        if not out or out[-1]["role"] != "user":
            if out and text:
                prev = out[-1]["content"]
                out[-1]["content"] = (
                    f"{prev} {text}".strip()
                    if isinstance(prev, str)
                    else [*prev, {"type": "text", "text": text}]
                )
            continue
        out.append({"role": "assistant", "content": text.strip() or "..."})
    if out and out[-1]["role"] == "user":
        out.pop()
    return out
