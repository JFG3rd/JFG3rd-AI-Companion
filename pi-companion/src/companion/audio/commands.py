"""Voice commands (M4, after slice C): short spoken phrases that do something, in English or German.

Strict on purpose: the whole utterance must be the command (a leading "hey robot",
"please", "okay" and the like are ignored), so a sentence in a conversation never
triggers one by accident. Nothing leaves the Pi.

General commands work any time the robot listens: stop (talking), privacy on (it
cannot switch privacy off: that stays the red key), follow me / stop following,
look at me, louder / quieter, what can you do. The radar calibration's commands
(start, save, again, cancel, and "calibrate the radar") work while it runs, and the
calibration listens for them by itself after each question (radar/cal_routine.py).
"""

from __future__ import annotations

import logging
import re
from collections.abc import Awaitable, Callable
from dataclasses import dataclass
from typing import Any

log = logging.getLogger(__name__)

# Words that may come before or after a command without changing it.
FILLERS = {
    "hey", "hi", "okay", "ok", "please", "now", "robot", "robbie", "stackchan", "stack", "chan", "jarvis",
    "bitte", "jetzt", "mal", "doch", "roboter", "so", "well", "just", "and", "und", "then", "dann",
}  # fmt: skip

# intent -> phrases (lower case, no punctuation), English and German.
PHRASES: dict[str, tuple[str, ...]] = {
    "cal_start": (
        "calibrate the radar", "calibrate radar", "radar calibration", "start radar calibration",
        "start the radar calibration", "start calibration", "radar kalibrieren", "kalibriere das radar",
        "kalibriere radar", "radar kalibrierung", "starte die radar kalibrierung", "kalibrierung starten",
    ),
    "cal_go": ("start", "go", "ready", "i'm ready", "im ready", "i am ready", "let's go", "lets go", "begin",
               "start now", "los", "los geht's", "los gehts", "bereit", "ich bin bereit", "starten",
               "start jetzt"),
    "cal_save": ("save", "save it", "safe", "save that", "speichern", "speicher", "abspeichern", "sichern"),
    "cal_retry": ("again", "once more", "try again", "retry", "do it again", "one more time", "nochmal",
                  "noch mal", "noch einmal", "wiederholen", "neu"),
    "cal_cancel": ("cancel", "abort", "cancel calibration", "stop calibration", "abbrechen", "abbruch",
                   "kalibrierung abbrechen"),
    "stop": ("stop", "stop it", "stop talking", "be quiet", "quiet", "shut up", "enough", "halt", "stopp",
             "sei still", "ruhe", "hör auf", "hoer auf", "genug"),
    "privacy": ("privacy", "privacy on", "privacy mode", "stop listening", "don't listen", "dont listen",
                "privatsphäre", "privatsphäre an", "privatmodus", "hör auf zuzuhören", "nicht zuhören"),
    "follow_on": ("follow me", "follow people", "start following", "folge mir", "folg mir", "verfolge mich"),
    "follow_off": ("stop following", "stop following me", "don't follow me", "dont follow me",
                   "nicht folgen", "hör auf zu folgen", "folge mir nicht"),
    "look": ("look at me", "look here", "look over here", "watch me", "schau mich an", "schau her",
             "sieh mich an", "guck mich an", "guck her"),
    "louder": ("louder", "speak up", "volume up", "lauter", "sprich lauter"),
    "quieter": ("quieter", "softer", "volume down", "not so loud", "leiser", "sprich leiser",
                "nicht so laut"),
    "help": ("what can you do", "help", "commands", "voice commands", "was kannst du", "hilfe", "befehle"),
}  # fmt: skip

CALIBRATION = {"cal_go": "go", "cal_save": "save", "cal_retry": "retry", "cal_cancel": "cancel"}
_LOOKUP = {p: intent for intent, phrases in PHRASES.items() for p in phrases}
_DISTANCE = re.compile(
    r"\b(?:at|bei|auf|mit)?\s*(\d+(?:[.,]\d+)?)\s*(cm|centimeters?|centimetres?|zentimeter|m|meters?|metres?|meter)\b"
)


@dataclass(frozen=True)
class Match:
    intent: str
    distance_mm: float | None = None  # "calibrate the radar at 70 cm"


def _words(text: str) -> list[str]:
    return re.sub(r"[^\w\s']", " ", text.lower()).split()


def match_command(text: str) -> Match | None:
    """The command the whole utterance is, or None."""
    distance = None
    found = _DISTANCE.search(text.lower())
    if found:
        value = float(found.group(1).replace(",", "."))
        distance = value * 10 if found.group(2).startswith(("c", "z")) else value * 1000
        text = text[: found.start()] + text[found.end() :]
    words = _words(text)
    while words and words[0] in FILLERS:
        words.pop(0)
    while words and words[-1] in FILLERS:
        words.pop()
    if not words or len(words) > 6:
        return None
    intent = _LOOKUP.get(" ".join(words))
    if intent is None:
        return None
    if distance is not None and intent != "cal_start":
        return None  # "start at 70 cm" is not a calibration answer
    return Match(intent, distance)


@dataclass
class CommandContext:
    """What the commands act on; filled in by the companion (assistant.py)."""

    radar_cal: Any = None  # RadarCalRoutine
    stop_speaking: Callable[[], Awaitable[Any]] | None = None
    run: Callable[[str], Awaitable[str]] | None = None  # a console command line, e.g. "track on"
    privacy_on: Callable[[], Awaitable[Any]] | None = None
    volume: Callable[[], int | None] | None = None  # the body's volume now


SPOKEN = {
    "stop": {"en": "Okay.", "de": "Okay."},
    "privacy": {"en": "Privacy on. I'm not listening now. Press the red key to switch it off.",
                "de": "Privatsphäre an. Ich höre jetzt nicht zu. Die rote Taste schaltet sie wieder aus."},
    "follow_on": {"en": "I'll follow you.", "de": "Ich folge dir."},
    "follow_off": {"en": "I'll stop following.", "de": "Ich folge nicht mehr."},
    "look": {"en": "I'm looking at you.", "de": "Ich schaue dich an."},
    "louder": {"en": "Is this better?", "de": "Ist es so besser?"},
    "quieter": {"en": "Is this better?", "de": "Ist es so besser?"},
    "help": {
        "en": "You can say: stop, privacy on, follow me, stop following, look at me, louder, quieter, "
        "and calibrate the radar.",
        "de": "Du kannst sagen: stopp, Privatsphäre an, folge mir, nicht folgen, schau mich an, lauter, "
        "leiser, und Radar kalibrieren.",
    },
}  # fmt: skip


async def run_command(m: Match, lang: str, ctx: CommandContext) -> str | None:
    """Do it and return what to say ("" for nothing); None if it is not a command now (then the
    utterance is ordinary talk: "start" with nothing to start)."""
    lang = "de" if lang == "de" else "en"
    cal = ctx.radar_cal
    if m.intent in CALIBRATION:
        if cal is None or not cal.active:
            return None  # "start" with nothing to start is ordinary talk
        allowed = {a["id"] for a in cal.status().get("actions", [])}
        action = CALIBRATION[m.intent]
        if action not in allowed:
            return None
        log.info("voice command: radar calibration %s", action)
        await cal.action(action)
        return ""  # the calibration speaks for itself
    if m.intent == "cal_start":
        if cal is None:
            return None
        log.info("voice command: radar calibration start")
        reply = await cal.start(m.distance_mm)
        return "" if cal.active else reply
    log.info("voice command: %s", m.intent)
    match m.intent:
        case "stop":
            if ctx.stop_speaking:
                await ctx.stop_speaking()
            return ""  # silence is the answer
        case "privacy":
            if ctx.privacy_on is None:
                return None
            reply = SPOKEN["privacy"][lang]
            await ctx.privacy_on()
            return reply
        case "follow_on" | "look":
            if ctx.run:
                await ctx.run("track on")
                await ctx.run("auto")
        case "follow_off":
            if ctx.run:
                await ctx.run("track off")
        case "louder" | "quieter":
            now = ctx.volume() if ctx.volume else None
            if ctx.run is None or now is None:
                return None
            new = max(10, min(100, now + (15 if m.intent == "louder" else -15)))
            await ctx.run(f"volume {new}")
    return SPOKEN.get(m.intent, {}).get(lang, "")
