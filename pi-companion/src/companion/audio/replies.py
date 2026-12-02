"""Simple replies to what the robot heard (M4 slice C), before Claude answers in M6.

Modes: ``off`` (it only shows what it heard), ``echo`` (it says it back), ``canned``
(fixed answers to a few everyday phrases, in the language it heard; anything else
is said back). Nothing here leaves the Pi. The fourth mode, ``claude``, asks Claude
(llm/claude.py, M6); this module is not used for it.
"""

from __future__ import annotations

import re
import time
from collections.abc import Callable

REPLY_MODES = ("off", "echo", "canned", "claude")

EN_DAYS = ("Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday")
DE_DAYS = ("Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag", "Sonntag")
EN_MONTHS = ("January", "February", "March", "April", "May", "June", "July", "August", "September",
             "October", "November", "December")  # fmt: skip
DE_MONTHS = ("Januar", "Februar", "März", "April", "Mai", "Juni", "Juli", "August", "September",
             "Oktober", "November", "Dezember")  # fmt: skip


def _time(lang: str, now: time.struct_time) -> str:
    if lang == "de":
        return f"Es ist {now.tm_hour}:{now.tm_min:02d} Uhr."
    hour = now.tm_hour % 12 or 12
    return f"It is {hour}:{now.tm_min:02d} {'am' if now.tm_hour < 12 else 'pm'}."


def _date(lang: str, now: time.struct_time) -> str:
    if lang == "de":
        return f"Heute ist {DE_DAYS[now.tm_wday]}, der {now.tm_mday}. {DE_MONTHS[now.tm_mon - 1]}."
    return f"Today is {EN_DAYS[now.tm_wday]}, {EN_MONTHS[now.tm_mon - 1]} {now.tm_mday}."


def _greeting(lang: str, now: time.struct_time) -> str:
    h = now.tm_hour
    if lang == "de":
        return "Guten Morgen!" if h < 11 else "Hallo! Schön, dich zu hören." if h < 18 else "Guten Abend!"
    return "Good morning!" if h < 11 else "Hello! Nice to hear you." if h < 18 else "Good evening!"


Rule = tuple[str, Callable[[str, time.struct_time], str] | dict[str, str]]

# (pattern on the lower-case text without punctuation, the reply). The first match wins.
RULES: list[Rule] = [
    (r"\b(what time|what's the time|whats the time|wie spät|wie ?viel uhr)\b", _time),
    (r"\b(what day|what'?s the date|which day|welche[rs] (tag|datum)|was für ein tag)\b", _date),
    (r"\b(how are you|how're you|wie geht'?s|wie geht es dir)\b",
     {"en": "I'm fine, thank you. How are you?", "de": "Mir geht es gut, danke. Und dir?"}),
    (r"\b(who are you|what('s| is) your name|wer bist du|wie heißt du)\b",
     {"en": "I'm your robot companion.", "de": "Ich bin dein Roboter-Begleiter."}),
    (r"\b(can you hear me|do you hear me|hörst du mich|kannst du mich hören)\b",
     {"en": "Yes, I can hear you.", "de": "Ja, ich höre dich."}),
    (r"\b(thank you|thanks|danke)\b", {"en": "You're welcome.", "de": "Gern geschehen."}),
    (r"\b(good night|gute nacht)\b", {"en": "Good night. Sleep well.", "de": "Gute Nacht. Schlaf gut."}),
    (r"\b(good morning|guten morgen)\b", {"en": "Good morning!", "de": "Guten Morgen!"}),
    (r"\b(good evening|guten abend)\b", {"en": "Good evening!", "de": "Guten Abend!"}),
    (r"\b(bye|goodbye|see you|tschüss|auf wiedersehen|bis später)\b",
     {"en": "Goodbye! See you soon.", "de": "Tschüss! Bis bald."}),
    (r"^(hello|hi|hey|hallo|servus|moin)\b", _greeting),
]  # fmt: skip


def _plain(text: str) -> str:
    return " ".join(re.sub(r"[^\w\s']", " ", text.lower()).split())


def echo(text: str, lang: str) -> str:
    return f"Du hast gesagt: {text}" if lang == "de" else f"You said: {text}"


def reply_for(text: str, lang: str, mode: str, now: time.struct_time | None = None) -> str | None:
    """What the robot says to ``text`` (heard in ``lang``), or None."""
    text = text.strip()
    if mode in ("off", "claude") or not text:
        return None
    lang = "de" if lang == "de" else "en"
    if mode == "canned":
        plain = _plain(text)
        now = now or time.localtime()
        for pattern, answer in RULES:
            if re.search(pattern, plain):
                return answer(lang, now) if callable(answer) else answer[lang]
    return echo(text, lang)
