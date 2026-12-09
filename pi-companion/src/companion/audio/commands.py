"""Voice commands (M4, after slice C): short spoken phrases that do something, in English or German.

Strict on purpose: the whole utterance must be the command (a leading "hey robot",
"please", "okay" and the like are ignored), so a sentence in a conversation never
triggers one by accident. Nothing leaves the Pi.

General commands work any time the robot listens: stop (talking), privacy on (it
cannot switch privacy off: that stays the red key), follow me / stop following,
look at me, louder / quieter, what can you do; notes: "remember (that) ..." and
"forget (that) ..." (also "merk dir ...", "vergiss ...") keep or drop a note in the profile
(profile.py), which Claude is told about. The radar calibration's commands
(start, save, again, cancel, and "calibrate the radar") work while it runs, and the
calibration listens for them by itself after each question (radar/cal_routine.py).
"""

from __future__ import annotations

import logging
import re
import time
from collections.abc import Awaitable, Callable
from dataclasses import dataclass
from typing import Any

from companion.cards.clock import spoken as clock_spoken
from companion.profile import meaningful_words
from companion.schedule import voice_kind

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
    # "Tracking" too (user, 2026-12-07: "stop tracking me" went to Claude, which cannot switch it).
    "follow_on": ("follow me", "follow people", "start following", "track me", "start tracking",
                  "start tracking me", "tracking on", "turn tracking on", "turn on tracking", "follow on",
                  "folge mir", "folg mir", "verfolge mich", "verfolg mich", "tracking an", "verfolgung an",
                  "folgen an"),
    "follow_off": ("stop following", "stop following me", "don't follow me", "dont follow me",
                   "stop tracking", "stop tracking me", "don't track me", "dont track me", "tracking off",
                   "turn tracking off", "turn off tracking", "no tracking", "follow off",
                   "nicht folgen", "hör auf zu folgen", "folge mir nicht", "hör auf mich zu verfolgen",
                   "hoer auf mich zu verfolgen", "verfolge mich nicht", "nicht verfolgen", "tracking aus",
                   "verfolgung aus", "folgen aus"),
    # Hold still (2026-12-07): no head motion at all, until released.
    "still_on": ("hold still", "keep still", "stay still", "stop moving", "don't move", "dont move", "freeze",
                 "head still", "halt still", "halte still", "beweg dich nicht", "nicht bewegen",
                 "still halten", "stillhalten", "kopf still"),
    "still_off": ("you can move again", "move again", "start moving", "unfreeze", "you may move again",
                  "move freely", "du darfst dich wieder bewegen", "beweg dich wieder", "wieder bewegen",
                  "du kannst dich wieder bewegen"),
    "look": ("look at me", "look here", "look over here", "watch me", "schau mich an", "schau her",
             "sieh mich an", "guck mich an", "guck her"),
    "louder": ("louder", "speak up", "volume up", "lauter", "sprich lauter"),
    "quieter": ("quieter", "softer", "volume down", "not so loud", "leiser", "sprich leiser",
                "nicht so laut"),
    "thanks": ("thanks", "thank you", "thank you very much", "thanks a lot", "many thanks", "close",
               "close it", "close the card", "danke", "danke schön", "dankeschön", "vielen dank",
               "danke sehr", "schließen", "mach zu",
               # how Whisper has heard them: "danke" as "dunke" (user, 2026-12-02)
               "dunke", "danka", "dankö", "thank", "thanks you", "thank u",
               # both Whispers on a short "thanks" (2026-12-07)
               "thames"),
    "time": ("what time is it", "what's the time", "whats the time", "what is the time", "tell me the time",
             "the time", "time", "clock", "what's the date", "whats the date", "what is the date",
             "what day is it",
             "what day is today", "what's today's date", "wie spät ist es", "wie spät", "wie viel uhr ist es",
             "wieviel uhr ist es", "uhrzeit", "uhr", "welcher tag ist heute", "was ist heute für ein tag",
             "welches datum haben wir", "datum", "welches datum ist heute"),
    # The weather said by the robot itself, without Claude (user, 2026-12-08); other weather
    # questions ("should I take an umbrella to Hamburg?") still go to Claude.
    "weather": ("weather", "the weather", "what's the weather", "whats the weather", "what is the weather",
                "what's the weather like", "whats the weather like", "what is the weather like",
                "how's the weather", "hows the weather", "how is the weather", "what's the weather today",
                "whats the weather today", "what is the weather today", "what's the weather like today",
                "what is the weather like today", "how is the weather today", "how's the weather today",
                "weather today", "the weather today", "will it rain", "will it rain today",
                "is it going to rain", "is it going to rain today", "do i need an umbrella",
                "do i need an umbrella today", "how warm is it", "how cold is it", "how warm is it outside",
                "how cold is it outside", "what's the temperature", "what is the temperature",
                "weather report", "the forecast", "weather forecast", "the weather forecast",
                "wetter", "das wetter", "wie ist das wetter", "wie ist das wetter heute",
                "wie wird das wetter",
                "wie wird das wetter heute", "wetter heute", "das wetter heute", "regnet es",
                "regnet es heute",
                "wird es regnen", "wird es heute regnen", "brauche ich einen schirm",
                "brauche ich heute einen schirm", "wie warm ist es", "wie kalt ist es",
                "wie warm ist es draußen", "wie kalt ist es draußen", "wie viel grad sind es",
                "wieviel grad sind es", "wettervorhersage", "die wettervorhersage", "wetterbericht"),
    "weather_tomorrow": ("weather tomorrow", "the weather tomorrow", "what's the weather tomorrow",
                         "whats the weather tomorrow", "what is the weather tomorrow",
                         "what's the weather like tomorrow", "what is the weather like tomorrow",
                         "how is the weather tomorrow", "how's the weather tomorrow", "will it rain tomorrow",
                         "is it going to rain tomorrow", "do i need an umbrella tomorrow",
                         "wetter morgen", "das wetter morgen", "wie wird das wetter morgen",
                         "wie ist das wetter morgen", "regnet es morgen", "wird es morgen regnen"),
    "air": ("how's the air", "hows the air", "how is the air", "air quality", "the air quality",
            "what's the air quality", "what is the air quality", "how is the air quality",
            "how's the air quality",
            "pollen", "pollen count", "the pollen count", "what's the pollen count", "how is the pollen",
            "how's the pollen", "is there pollen", "any pollen", "wie ist die luft", "luftqualität",
            "die luftqualität", "wie ist die luftqualität", "pollen heute", "pollenflug",
            "wie ist der pollenflug",
            "gibt es pollen", "fliegen pollen"),
    # Timers, alarms and reminders (2026-12-08); setting one is a prefix command (schedule.voice_kind).
    "timer_left": ("how long is left", "how much time is left", "how long left", "how much longer",
                   "how long is left on the timer", "how much time is left on the timer",
                   "how long until the timer",
                   "time left", "timer", "the timer", "how's the timer", "hows the timer", "wie lange noch",
                   "wie lange dauert es noch", "wie lange läuft der timer noch", "wie viel zeit ist noch",
                   "wieviel zeit ist noch", "wie viel zeit bleibt noch", "restzeit", "der timer"),
    "schedule_list": ("what are my reminders", "my reminders", "reminders", "list my reminders",
                      "show my reminders", "what reminders do i have", "do i have any reminders",
                      "what alarms do i have", "which alarms are set", "what timers are running", "my alarms",
                      "what's planned", "whats planned", "what is planned", "welche erinnerungen habe ich",
                      "meine erinnerungen", "erinnerungen", "zeig meine erinnerungen",
                      "welche wecker sind gestellt",
                      "welche timer laufen", "habe ich erinnerungen", "was steht an", "was ist geplant"),
    "done": ("done", "i'm done", "im done", "i am done", "i did it", "i've done it", "ive done it",
             "i have done it", "did it", "i took them", "i took it", "i've taken them", "ive taken them",
             "taken", "got it", "i'm up", "im up", "i'm awake", "im awake", "all done",
             "it's done", "its done",
             "erledigt", "ist erledigt", "schon erledigt", "gemacht", "hab ich gemacht", "habe ich gemacht",
             "hab ich", "habe ich", "genommen", "hab sie genommen", "habe sie genommen", "ich bin wach",
             "bin wach", "ich bin auf", "fertig"),
    "snooze": ("snooze", "later", "remind me later", "not now", "in a minute", "ten more minutes",
               "10 more minutes", "five more minutes", "später", "spaeter", "schlummern", "nicht jetzt",
               "gleich", "noch zehn minuten", "noch 10 minuten", "erinner mich später",
               "erinnere mich später"),
    "help": ("what can you do", "help", "commands", "voice commands", "was kannst du", "hilfe", "befehle"),
    # Checking the radar (2026-12-04): what it sees, said aloud (radar/where.py).
    "radar_where": ("where am i", "how far am i", "how far away am i", "how far am i away", "do you see me",
                    "can you see me", "where do you see me", "wo bin ich", "wie weit bin ich weg",
                    "wie weit bin ich entfernt", "siehst du mich", "wo siehst du mich"),
    # The body camera (2026-12-04): a picture to Claude, only when asked like this.
    "camera_what": ("what is this", "what's this", "whats this", "what is that", "look at this",
                    "what am i holding", "was ist das", "schau dir das an", "schau mal", "was halte ich"),
    # The head camera (2026-12-06): what the robot sees where it looks.
    "camera_see": ("what do you see", "what can you see", "look at me", "what are you looking at",
                   "was siehst du", "sieh mich an", "schau mich an", "was schaust du an"),
    "camera_scan": ("scan this", "scan", "scan the document", "scan this document", "read this",
                    "read this to me", "scanne das", "scanne", "scanne das dokument", "lies das",
                    "lies mir das vor"),
}  # fmt: skip

CALIBRATION = {"cal_go": "go", "cal_save": "save", "cal_retry": "retry", "cal_cancel": "cancel"}
_LOOKUP = {p: intent for intent, phrases in PHRASES.items() for p in phrases}
_DISTANCE = re.compile(
    r"\b(?:at|bei|auf|mit)?\s*(\d+(?:[.,]\d+)?)\s*(cm|centimeters?|centimetres?|zentimeter|m|meters?|metres?|meter)\b"
)


_NOTE = re.compile(
    r"^(?:(?:hey|hi|okay|ok|please|bitte|robot|roboter|stackchan|so|well|and|und|now|jetzt)[\s,]+)*"
    r"(?:(?P<remember>remember|merk(?:e)?\s+dir|notier(?:e)?(?:\s+dir)?)"
    r"|(?P<forget>forget|vergiss))"
    r"[\s,:]+(?:(?:that|dass|das)[\s,]+)?(?P<text>.+?)[\s.!]*$",
    re.IGNORECASE,
)


@dataclass(frozen=True)
class Match:
    intent: str
    distance_mm: float | None = None  # "calibrate the radar at 70 cm"
    text: str | None = None  # the note of "remember ..." / "forget ..."; a schedule command as heard
    kind: str | None = None  # a schedule command: "timer", "alarm", "reminder" or "cancel"


def match_note(text: str) -> Match | None:
    """ "remember (that) X" / "forget (that) X" with at least two words of X."""
    m = _NOTE.match(" ".join(text.split()))
    if m is None or len(m.group("text").split()) < 2:
        return None
    return Match("remember" if m.group("remember") else "forget", text=m.group("text"))


def _words(text: str) -> list[str]:
    return re.sub(r"[^\w\s']", " ", text.lower()).split()


def match_command(text: str) -> Match | None:
    """The command the whole utterance is, or None."""
    note = match_note(text)
    if note is not None:
        return note
    exact = _exact(text)
    if exact is not None:
        return exact
    kind = voice_kind(text)
    return Match("schedule", text=text, kind=kind) if kind is not None else None


def _exact(text: str) -> Match | None:
    """The phrase the whole utterance is (PHRASES), or None."""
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
    profile: Any = None  # Profile (profile.py): the notes
    show_clock: Callable[[str], Awaitable[Any]] | None = None  # "what time is it": the clock card
    dismiss_card: Callable[[], Awaitable[bool]] | None = None  # "thanks": close the weather card
    noted: Callable[[str, str], Any] | None = None  # (what was noted or forgotten, lang): tells Claude
    # (note as heard, lang) -> (tidied note, what to say) or None: Claude fixes misheard words
    # (only in the claude reply mode: otherwise nothing leaves the Pi).
    tidy: Callable[[str, str], Awaitable[tuple[str, str] | None]] | None = None
    look: Callable[[str, str], Awaitable[str]] | None = None  # the body camera: ("what"|"scan", lang)
    radar_where: Callable[[str], str] | None = None  # "where am I?": what the radar sees (lang)
    # The weather said without Claude: (kind "today"|"tomorrow"|"air", lang) -> what to say, or None
    # (then it goes to Claude, e.g. the robot does not know where it is).
    weather: Callable[[str, str], Awaitable[str | None]] | None = None
    schedule: Any = None  # Schedule (schedule.py): timers, alarms, reminders
    answered: Callable[[], Awaitable[Any]] | None = None  # "done": the ringing ones answered, the card gone
    show_reminders: Callable[[str], Awaitable[Any]] | None = None  # "what are my reminders": the card


SPOKEN = {
    "stop": {"en": "Okay.", "de": "Okay."},
    "privacy": {"en": "Privacy on. I'm not listening now. Press the red key to switch it off.",
                "de": "Privatsphäre an. Ich höre jetzt nicht zu. Die rote Taste schaltet sie wieder aus."},
    "follow_on": {"en": "I'll follow you.", "de": "Ich folge dir."},
    "follow_off": {"en": "I'll stop following.", "de": "Ich folge nicht mehr."},
    "still_on": {"en": "I'll hold still.", "de": "Ich halte still."},
    "still_off": {"en": "I can move again.", "de": "Ich bewege mich wieder."},
    "follow_failed": {"en": "I couldn't change that: my head is not connected.",
                      "de": "Das ging nicht: mein Kopf ist nicht verbunden."},
    "look": {"en": "I'm looking at you.", "de": "Ich schaue dich an."},
    "louder": {"en": "Is this better?", "de": "Ist es so besser?"},
    "quieter": {"en": "Is this better?", "de": "Ist es so besser?"},
    "help": {
        "en": "You can say: stop, privacy on, follow me, stop following, look at me, louder, quieter, "
        "what's the weather, the weather tomorrow, how's the air, what time is it, "
        "set a timer for 10 minutes, "
        "wake me at 7, remind me at 8 pm to take my tablets, what are my reminders, "
        "calibrate the radar, where am I, remember that, and forget that.",
        "de": "Du kannst sagen: stopp, Privatsphäre an, folge mir, nicht folgen, schau mich an, lauter, "
        "leiser, wie ist das Wetter, das Wetter morgen, wie ist die Luft, wie spät ist es, "
        "Timer auf 10 Minuten, weck mich um 7, erinnere mich um 20 Uhr an meine Tabletten, "
        "meine Erinnerungen, "
        "Radar kalibrieren, wo bin ich, merk dir, und vergiss.",
    },
    "thanks": {"en": "You're welcome.", "de": "Gern geschehen."},
    "remember": {"en": "Okay, I'll remember that.", "de": "Okay, das merke ich mir."},
    "remembered": {"en": "I know that already.", "de": "Das weiß ich schon."},
    "forget": {"en": "Okay, I've forgotten that.", "de": "Okay, das habe ich vergessen."},
    "no_note": {"en": "I have no note like that.", "de": "So eine Notiz habe ich nicht."},
    "done": {"en": "Okay.", "de": "Okay."},
    "snooze": {"en": "Okay, again in 10 minutes.", "de": "Okay, in 10 Minuten noch einmal."},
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
        case "remember" | "forget":
            return await _note(m, lang, ctx)
        case "time":
            if ctx.show_clock is not None:
                await ctx.show_clock(lang)
            return clock_spoken(time.localtime(), lang)
        case "thanks":
            # Something ringing is answered; otherwise only while a card the Pi drew is up ("thanks" is
            # ordinary talk then).
            if await _answer(ctx):
                return SPOKEN["thanks"][lang]
            if ctx.dismiss_card is None or not await ctx.dismiss_card():
                return None
        case "stop":
            if ctx.stop_speaking:
                await ctx.stop_speaking()
            await _answer(ctx)  # an alarm: "stop"
            return ""  # silence is the answer
        case "done":
            if not await _answer(ctx):
                return None  # nothing rings: ordinary talk
        case "snooze":
            if ctx.schedule is None or not ctx.schedule.ringing():
                return None
            ctx.schedule.snooze()
            if ctx.answered is not None:
                await ctx.answered()  # the card goes (nothing rings now)
        case "schedule":
            if ctx.schedule is None:
                return None
            return ctx.schedule.voice(m.kind, m.text or "", lang)  # None: Claude takes it
        case "timer_left":
            if ctx.schedule is None:
                return None
            return ctx.schedule.left_text(lang)
        case "schedule_list":
            if ctx.schedule is None:
                return None
            if ctx.show_reminders is not None:
                await ctx.show_reminders(lang)
            return ctx.schedule.spoken_list(lang)
        case "camera_what" | "camera_scan" | "camera_see":
            if ctx.look is None:
                return None  # no camera: ordinary talk
            kind = {"camera_what": "what", "camera_scan": "scan", "camera_see": "see"}[m.intent]
            await ctx.look(kind, lang)
            return ""  # it says the answer itself
        case "weather" | "weather_tomorrow" | "air":
            if ctx.weather is None:
                return None
            kind = {"weather": "today", "weather_tomorrow": "tomorrow", "air": "air"}[m.intent]
            return await ctx.weather(kind, lang)
        case "radar_where":
            if ctx.radar_where is None:
                return None
            return ctx.radar_where(lang)
        case "privacy":
            if ctx.privacy_on is None:
                return None
            reply = SPOKEN["privacy"][lang]
            await ctx.privacy_on()
            return reply
        case "follow_on" | "look":
            if ctx.run:
                done = await ctx.run("track on")
                await ctx.run("auto")
                if not done.startswith("ok"):  # say what really happened (2026-12-07)
                    log.info("voice: follow on: %s", done)
                    return SPOKEN["follow_failed"][lang]
        case "still_on" | "still_off":
            if ctx.run:
                done = await ctx.run("still on" if m.intent == "still_on" else "still off")
                if not done.startswith("ok"):
                    log.info("voice: %s: %s", m.intent, done)
                    return SPOKEN["follow_failed"][lang]
        case "follow_off":
            if ctx.run:
                done = await ctx.run("track off")
                if not done.startswith("ok"):
                    log.info("voice: follow off: %s", done)
                    return SPOKEN["follow_failed"][lang]
        case "louder" | "quieter":
            now = ctx.volume() if ctx.volume else None
            if ctx.run is None or now is None:
                return None
            new = max(10, min(100, now + (15 if m.intent == "louder" else -15)))
            await ctx.run(f"volume {new}")
    return SPOKEN.get(m.intent, {}).get(lang, "")


async def _answer(ctx: CommandContext) -> bool:
    """Whatever rings is answered ("done", "thanks", "stop"); False if nothing rings."""
    if ctx.schedule is None or not ctx.schedule.ringing():
        return False
    ctx.schedule.done()
    if ctx.answered is not None:
        await ctx.answered()
    return True


async def _note(m: Match, lang: str, ctx: CommandContext) -> str | None:
    if ctx.profile is None or not m.text:
        return None
    if m.intent == "remember":
        text, reply = m.text, SPOKEN["remember"][lang]
        tidied = await ctx.tidy(m.text, lang) if ctx.tidy else None
        if tidied:
            text, reply = tidied
        result = ctx.profile.add_note(text)
        if result.startswith("refused"):
            return None  # e.g. full: let it be ordinary talk
        if result == "already noted":
            return SPOKEN["remembered"][lang]
        if ctx.noted:
            ctx.noted(f"Noted: {text}", lang)
        return reply
    if not meaningful_words(m.text):
        return None  # "forget about it": ordinary talk
    gone = ctx.profile.forget_matching(m.text)
    if gone is None:
        return SPOKEN["no_note"][lang]
    if ctx.noted:
        ctx.noted(f"Forgotten: {gone['text']}", lang)
    return SPOKEN["forget"][lang]
