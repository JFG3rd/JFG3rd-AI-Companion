"""Interactive development console for driving the devices from the Pi.

status              link and state summary for the head and the body
devices             connected devices (role, id, firmware, round trip)
diag                full radar/link diagnostics from the StackChan
ping [head|body|all] measure round-trip latency (default: head)
look X Y            gaze target, -1..1 (x: left..right, y: down..up) -> MANUAL_GAZE
head YAW PITCH [S]  explicit head pose in degrees, speed 0..1       -> MANUAL_HEAD
auto                return head ownership to AUTO_TRACK
selftest            run the servo self-test (small, slow movements)
emotion NAME [I]    show an emotion on every device, intensity 0..1
                    (neutral happy sad surprised curious thinking sleepy excited angry;
                    angry >= 0.85 also plays the tantrum)
gesture NAME [I]    an expressive movement on every device (tantrum: the head shakes
                    and looks up at the ceiling, the body huffs; thinking: the head
                    turns toward its eyes, also played by `emotion thinking`;
                    nod shake; tilt (also `emotion curious`), recoil (also
                    `emotion surprised`), lean_in, look_away: the head only)
face color #RRGGBB  the face (skin) colour; the body's hands and neck follow it
                    (also: face background|eyes|pupils|features|hair-color|shell|accent #RRGGBB;
                    shell and accent: the robot helmet)
face shape NAME     full oval round square     face hair NAME  none short bangs long bun spiky
face nose NAME      natural none button dot triangle round (on/off too)
face nose-size PCT  the nose's size, 50..250 % (default 100)
face brows on|off   eyebrows (also: face lashes on|off, face lips #RRGGBB)
face size PCT       the face's size on the head's screen, 60..100 % (default 95);
                    face width PCT / face height PCT set one direction
face reset          the default face look
body show TEXT...   show a text card on the body display
body clear          remove the card, back to the body
body status         body display details (screen, card, privacy, speaker, keys)
body captions on|off  captions under the body: what the robot says and what it heard;
                    body captions style plain|comic (a dark strip, or a speech bubble)
body figure NAME    neutral masculine feminine robot modern   body outfit NAME  pants skirt dress
body shirt NAME     plain longsleeve shortsleeve tie turtleneck tshirt (with pants or a skirt)
body heart on|off   show the beating heart on the body's chest (default on)
body top|bottom #RRGGBB  outfit colours (a dress uses top); body look reset
body scale PCT      the body figure's size around its neck, 70..110 % (default 95)
body shift MM       landscape: the body this far left, under the real head, 0..40 mm (default 26)
body torso_length|torso_width|leg_length|leg_width|hip_width PCT  the figure's proportions in % of the
                    standard shape (default 100; torso and legs 80..120, leg_width 70..130, hip_width 80..130)
body statusbar LAYOUT  what the body's status bar shows: full standard simple clock network minimal
                    (the voice mode beside Talk always; saved on the body, also in its menu)
body rotate DEG     body orientation: 0 or 180 = landscape, 90 or 270 = portrait
                    (saved on the body, which restarts to apply it)
track on|off        the head follows the nearest person (radar); saved on the head
still on|off        hold still: no head motion at all (following, gestures, moves); saved on the head
track faces WHERE   where people's faces are: above | level | below, or cm above the
                    robot's eyes (negative = below); track shows the attention state
radar cal start [D] guided radar calibration: walk a line D cm in front of the face,
                    parallel to it (default 100); then: radar cal go|retry|save|cancel
radar cal           the head's radar calibration and the routine's step
radar where [en|de] what the radar sees, as "where am I?" says it (distance, side, raw)
radar cal set sign|aim|x|y|height V   type a value (sign +1/-1, aim in degrees,
                    x/y/height in cm: the radar seen from the head); radar cal reset
say [en|de] TEXT    speak through the body's speaker (Piper, on the Pi); voice stop
voice [list [en|de]]  the voices; voice use|try en|de NAME [SPEAKER], voice speaker|pitch|speed en|de N,
                    voice reset en|de (pitch -25..25 %, speed 70..140 %; try = hear it without switching)
volume PCT          the body's speaker volume 0..100 (saved on the body)
volume max PCT      the speaker maximum 20..100: what volume 100 plays at (default 60;
                    higher distorts on this speaker; saved on the body)
mute on|off         the body's speaker mute (saved on the body)
camera what|scan [en|de]  the body camera: Claude says what it sees / reads a document (text on the
                    Workspace page, a summary spoken); camera snap: a picture into state/recordings/;
                    camera size WxH (the photo resolution, e.g. 1920x1080), camera countdown off|1..5
camera head see|snap  the head camera (in the face): Claude says what the robot sees / a picture
vision [faces on|off]  eye contact: the Pi finds faces in the head camera while someone is near
vision fov [result]  measure the head camera's view and check the pitch degrees (sit
                    still facing the head, ~60 s; the outcome shows when done, and
                    again with `vision fov result`)
wifi head           the head's Wi-Fi access point (a mesh has several), its signal and the pin;
                    wifi head pin AA:BB:CC:DD:EE:FF|here|auto (here: the one it is on; auto: the strongest)
pair [list]         robot CA fingerprint, devices waiting to pair (with their codes), paired devices;
                    pair accept|reject|forget DEVICE_ID (as on the panel's Login & security card)
privacy on          privacy on: it stops listening (only the red key on the body switches it off)
listen              hear one sentence from the body's microphone (until you pause) and show the text;
                    listen mode tap|wake|always (how it starts listening), listen status,
                    listen log on|off (also write what is heard into the log; off by default),
                    listen followup off|SECONDS (listen on after a spoken Claude answer; 6 s by default),
                    listen phrase NAME (the wake phrase), listen touch 1..16 (the head's top sensor),
                    listen train PHRASE|stop (train a model for your own phrase, in the background),
                    listen reply off|echo|canned|claude (what it says to what it heard);
                    listen hear [en|de] TEXT answers typed text as if it had been heard
claude              Claude (M6): status; claude key KEY|remove (the Anthropic API key, kept on the Pi),
                    claude test, claude model ID (claude-opus-5-5, claude-sonnet-5-5, claude-haiku-5-5),
                    claude forget (a new conversation), claude ask [en|de] TEXT (answer as text),
                    claude search on|off (Claude may search the web), claude emotions on|off
                    (the face and head follow the answer's feelings), claude smalltalk on|off
                    (it chats and asks back, or just answers; also in the body's menu),
                    claude mode fixed|haiku|auto (always the model; Haiku and "think harder";
                    Haiku handing hard questions on itself)
archive             Claude's answers kept on the Pi (T4): status; archive on|off, archive keep DAYS,
                    archive search [TEXT] (JSON, newest first), archive more ID [TEXT], archive delete ID,
                    archive clear
cost                what Claude cost (counted by the robot at list prices): cost credit USD|off (the
                    credit on the account, again after a top-up), cost budget day|month USD|off,
                    cost limit haiku|simple (at a budget), cost warn USD (credit left), cost body
                    always|low|off (the body's status bar)
clock [full] [en|de]  the clock card on the body: the time, the date, this month (also by voice)
weather [PLACE]     the weather Claude would get (Open-Meteo; no place: where the robot is);
                    weather card [en|de] [PLACE]: the weather card on the body (weather full: full screen);
                    weather keep MIN: how long a forecast is reused (5..360, default 60);
                    weather warnings [on|off|level minor|moderate|severe|extreme|every MIN|check|test]:
                    official warnings (DWD, Germany): said once, a red card, the status bar
quiet [HH:MM HH:MM]  the quiet hours: nothing is said unasked (warnings...) between them (default 22:00 07:00)
timer [MIN [LABEL] | cancel]  a timer (it rings with a chime and a card); no arguments: what is left
remind              timers, alarms and reminders: the list; remind add reminder|alarm|timer WHEN [| TEXT]
                    (WHEN: 20:00, +20 (minutes), 2026-12-24 09:00, daily|weekdays 07:00, weekly mon 09:00,
                    or as said: tomorrow at 8); remind cancel ID|all; remind done; remind snooze;
                    remind card [en|de]; remind say TEXT (a voice command as if heard, e.g. remind say
                    remind me in 2 minutes to stretch)
profile             who the robot lives with (T1): status; profile name|languages|about [TEXT];
                    profile place add NAME | CITY, place set ID NAME | CITY, place here ID (the place
                    on this network), place remove ID; profile note add TEXT, note edit ID TEXT,
                    note remove ID (also by voice: "remember that ...", "forget ...")
listen model base|small   the speech-to-text model (whisper.cpp: base ~0.5 s per sentence, small ~1.5 s
                    and better German; faster-whisper: base ~3 s, small ~10 s); kept across restarts
listen engine auto|whisper.cpp|faster-whisper  which Whisper (auto: whisper.cpp when installed)
listen echotest [en|de]  play a sentence and measure how the robot hears itself (for barge-in)
listen bargetrace [en|de]  a long paragraph; saves raw, cleaned and reference audio (barge-in tuning)
listen bargein on|off|margin DB  talking over it stops it and is heard (margin 3..30 dB, default 10)
listen record [S]   record S seconds (default 5) from the body's microphone into state/recordings/,
                    with the levels (privacy must be off)
latency             latency summary (p50/p95) collected so far
help [WORD]         this list (also: Hilfe, ?); with a word, only the commands with it (help voice)
quit                exit
"""

from __future__ import annotations

import asyncio
import contextlib
import json
import logging
import sys
import threading
import time
import urllib.error
import urllib.request
from collections.abc import AsyncIterator
from dataclasses import dataclass
from pathlib import Path
from typing import Any, ClassVar

from companion.archive import Archive
from companion.audio.chime import chime
from companion.audio.echo import analyze as echo_analyze
from companion.audio.echo import describe_trace, trace_levels, wav_stereo
from companion.audio.hub import AudioHub
from companion.audio.lipsync import MouthTrack
from companion.audio.listen import MicRecorder, describe_recording, save_recording
from companion.audio.listening import ListenService
from companion.audio.stt import ENGINES, SttUnavailable, WhisperStt
from companion.audio.tts import VOICES, PiperTts, TtsUnavailable
from companion.audio.voices import BY_ID as VOICE_BY_ID
from companion.audio.voices import CATALOGUE, LANGS, PITCH_RANGE, SPEED_RANGE, VoiceChoice
from companion.audio.voices import find as find_voice
from companion.captions import Captions
from companion.llm.claude import ClaudeChat, ClaudeError
from companion.llm.costs import CostBook
from companion.llm.tags import EMOTION_INTENSITY, Tag, implied_gesture, split_tags
from companion.llm.weather import Weather
from companion.looks_memory import LooksMemory
from companion.profile import Profile
from companion.radar.cal_routine import RadarCalRoutine
from companion.radar.where import describe as radar_where
from companion.schedule import voice_kind
from companion.services.latency import LatencyTracker
from companion.stackchan import device_web, head_wifi
from companion.stackchan.protocol import (
    BODY_CHOICES,
    BODY_GESTURES,
    BODY_SHAPE,
    BODY_SHIFT_MAX_MM,
    EMOTIONS,
    FACE_CHOICES,
    FACE_RISE_MAX_MM,
    FACE_RISE_PRESETS,
    GESTURES,
    NOSE_SIZE,
    STATUS_LAYOUTS,
    MsgType,
    Role,
    body_style_fields,
    display_text_fields,
    emotion_fields,
    face_style_fields,
    gesture_fields,
    gesture_roles,
    head_fields,
    look_fields,
    status_bar_fields,
    track_fields,
)
from companion.stackchan.session import role_label
from companion.stackchan.websocket import DeviceServer, NotConnectedError

log = logging.getLogger(__name__)

HELP = __doc__.strip()
_HELP_HEAD = "All commands (help WORD or Hilfe WORT: only those with that word):"


def _help_entries() -> list[str]:
    """HELP split into its entries: a line at the left edge and the indented lines under it."""
    entries: list[str] = []
    for line in HELP.split("\n\n", 1)[1].splitlines():  # after the module's one-line summary
        if line.startswith(" ") and entries:
            entries[-1] += "\n" + line
        elif line.strip():
            entries.append(line)
    return entries


def help_text(topic: str = "", panel: bool = False) -> str:
    """The console's command list; with a topic only the entries for it (the command's first word,
    else any entry mentioning it). On the panel quit is left out: it cannot run there."""
    entries = [e for e in _help_entries() if not (panel and e.split()[0] == "quit")]
    if not topic:
        return "\n".join([_HELP_HEAD, *entries])
    word = topic.lower()
    found = [e for e in entries if e.split()[0].lower() == word] or [e for e in entries if word in e.lower()]
    if not found:
        return f"no command mentions {topic!r}; help (or Hilfe) lists them all"
    return "\n".join(found)


# Commands whose arguments are all numbers: (min, max) argument count.
_NUMERIC: dict[str, tuple[int, int]] = {"look": (2, 2), "head": (2, 3)}
# Commands without arguments.
_PLAIN = {"status", "devices", "diag", "auto", "selftest", "latency", "quit"}
_PING_TARGETS = ("head", "body", "all")
_BODY_SUBCOMMANDS = (
    "show",
    "clear",
    "status",
    "rotate",
    "figure",
    "outfit",
    "shirt",
    "heart",
    "top",
    "bottom",
    "look",
    "scale",
    "captions",
    "statusbar",
    "shift",
    *BODY_SHAPE,
)
_ROTATIONS = (0, 90, 180, 270)
# The echo test's sentence: long enough (~6 s) for the delay and the filter estimate, with lows and highs.
ECHO_TEST_TEXT = {
    "en": "This is the echo test. I am talking so that I can hear how my own voice reaches my microphone, "
    "from the deep sounds to the sharp ones, like sixty-six sizzling sausages.",
    "de": "Das ist der Echotest. Ich spreche, damit ich höre, wie meine eigene Stimme mein Mikrofon "
    "erreicht, von den tiefen Tönen bis zu den scharfen, wie sechsundsechzig zischende Würstchen.",
}
# The barge-in trace's paragraph: ~25 s of speech, to talk over (or not).
BARGE_TRACE_TEXT = {
    "en": (
        "Cologne is one of the oldest cities in Germany. The Romans founded it almost two thousand "
        "years ago, on the left bank of the Rhine. In the Middle Ages it became one of the largest "
        "and richest cities in Europe, and its cathedral took more than six hundred years to "
        "finish. Much of the old town was destroyed in the Second World War, but the cathedral "
        "survived. Today the city is known for its carnival, its museums, its bridges over the "
        "Rhine, and a local beer served in small glasses."
    ),
    "de": (
        "Köln ist eine der ältesten Städte Deutschlands. Die Römer haben sie vor fast zweitausend "
        "Jahren am linken Ufer des Rheins gegründet. Im Mittelalter wurde sie zu einer der größten "
        "und reichsten Städte Europas, und am Dom wurde mehr als sechshundert Jahre gebaut. Ein "
        "großer Teil der Altstadt wurde im Zweiten Weltkrieg zerstört, aber der Dom blieb stehen. "
        "Heute ist die Stadt bekannt für den Karneval, ihre Museen, ihre Brücken über den Rhein und "
        "ein Bier, das in kleinen Gläsern serviert wird."
    ),
}
CALM_AFTER_S = 2.5  # after an answer with a feeling, the face goes back to neutral
BODY_CONSOLE_PORT = 80  # the body display's own web console (settings API)
_ALIASES = {"exit": "quit", "q": "quit", "?": "help", "hilfe": "help"}
_RADAR_CAL_ACTIONS = ("go", "next", "retry", "save", "cancel")  # "next" = "go" (older habits)
# radar cal set NAME: the radar_cal field and the console unit (cm -> mm x10)
_RADAR_CAL_SET = {
    "sign": ("x_sign", 1),
    "aim": ("aim_deg", 1),
    "x": ("offset_x_mm", 10),
    "y": ("offset_y_mm", 10),
    "height": ("height_mm", 10),
}


class CommandError(ValueError):
    pass


@dataclass(frozen=True)
class Command:
    name: str
    args: tuple[float | str, ...] = ()


def _parse_claude(line: str, raw_args: list[str]) -> Command:
    sub = raw_args[0].lower() if raw_args else "status"
    if sub in ("status", "test", "forget") and len(raw_args) <= 1:
        return Command("claude", (sub,))
    if sub == "key" and len(raw_args) == 2:
        # Case kept; never echoed or logged (redact_secret).
        return Command("claude", ("remove",) if raw_args[1].lower() == "remove" else ("key", raw_args[1]))
    if sub == "model" and len(raw_args) == 2:
        return Command("claude", ("model", raw_args[1].lower()))
    if sub == "search" and len(raw_args) == 2 and raw_args[1].lower() in ("on", "off"):
        return Command("claude", ("search", raw_args[1].lower()))
    if sub == "mode" and len(raw_args) == 2 and raw_args[1].lower() in ("fixed", "haiku", "auto"):
        return Command("claude", ("mode", raw_args[1].lower()))
    if sub in ("smalltalk", "emotions") and len(raw_args) == 2 and raw_args[1].lower() in ("on", "off"):
        return Command("claude", (sub, raw_args[1].lower()))
    if sub == "ask" and len(raw_args) >= 2:
        has_lang = len(raw_args) > 2 and raw_args[1].lower() in ("en", "de")
        words = line.strip().split(None, 3 if has_lang else 2)
        return Command("claude", ("ask", raw_args[1].lower() if has_lang else "en", words[-1]))
    raise CommandError(
        "claude [status] | key KEY|remove | test | model ID | forget | search on|off | smalltalk on|off"
        " | emotions on|off"
        " | mode fixed|haiku|auto | ask [en|de] TEXT"
    )


_PROFILE_USAGE = (
    "profile [status] | name|languages|about [TEXT] | place add NAME | CITY | place set ID NAME | CITY"
    " | place here ID | place remove ID | note add TEXT | note edit ID TEXT | note remove ID"
)


def _parse_profile(line: str, raw_args: list[str]) -> Command:
    sub = raw_args[0].lower() if raw_args else "status"
    rest = line.strip().split(None, 2)[2] if len(raw_args) >= 2 else ""
    if sub == "status" and len(raw_args) <= 1:
        return Command("profile", ("status",))
    if sub in ("name", "languages", "about"):
        return Command("profile", ("field", sub, rest))
    if sub in ("place", "note") and len(raw_args) >= 2:
        action = raw_args[1].lower()
        tail = line.strip().split(None, 3)[3] if len(raw_args) >= 3 else ""
        if sub == "place" and action == "add" and "|" in tail:
            name, city = (x.strip() for x in tail.split("|", 1))
            return Command("profile", ("place_set", "", name, city))
        if sub == "place" and action == "set" and len(raw_args) >= 3 and "|" in tail:
            pid, _, rest2 = tail.partition(" ")
            name, city = (x.strip() for x in rest2.split("|", 1))
            return Command("profile", ("place_set", pid, name, city))
        if action in ("here", "remove") and len(raw_args) == 3:
            return Command("profile", (f"{sub}_{action}", raw_args[2]))
        if sub == "note" and action == "add" and tail:
            return Command("profile", ("note_add", tail))
        if sub == "note" and action == "edit" and len(raw_args) >= 4:
            pid, _, text = tail.partition(" ")
            return Command("profile", ("note_edit", pid, text))
    raise CommandError(_PROFILE_USAGE)


def _money(text: str) -> float | None:
    if text.lower() in ("off", "none", "clear"):
        return None
    try:
        return float(text.lstrip("$").replace(",", "."))
    except ValueError:
        raise CommandError(f"cost: {text!r} is not an amount in USD") from None


def _parse_cost(raw_args: list[str]) -> Command:
    a = [x.lower() for x in raw_args]
    if not a or a == ["status"]:
        return Command("cost", ("status",))
    if a[0] == "credit" and len(a) == 2:
        return Command("cost", ("credit", _money(a[1])))
    if a[0] == "budget" and len(a) == 3 and a[1] in ("day", "month"):
        return Command("cost", ("budget", a[1], _money(a[2])))
    if a[0] == "limit" and len(a) == 2:
        return Command("cost", ("limit", a[1]))
    if a[0] == "warn" and len(a) == 2 and (v := _money(a[1])) is not None:
        return Command("cost", ("warn", v))
    if a[0] == "body" and len(a) == 2:
        return Command("cost", ("body", a[1]))
    raise CommandError(
        "cost [status] | credit USD|off | budget day|month USD|off | limit haiku|simple | warn USD"
        " | body always|low|off"
    )


def _parse_archive(line: str, raw_args: list[str]) -> Command:
    a = [x.lower() for x in raw_args]
    if not a or a == ["status"]:
        return Command("archive", ("status",))
    if a in (["on"], ["off"], ["clear"]):
        return Command("archive", (a[0],))
    if a[0] == "keep" and len(a) == 2 and a[1].isdigit():
        return Command("archive", ("keep", int(a[1])))
    if a[0] == "delete" and len(a) == 2 and a[1].isdigit():
        return Command("archive", ("delete", int(a[1])))
    if a[0] == "search":
        return Command("archive", ("search", line.strip().split(None, 2)[2] if len(a) > 1 else "", 0))
    if a[0] == "more" and len(a) >= 2 and a[1].isdigit():  # older than entry ID (the next page)
        return Command("archive", ("search", line.strip().split(None, 3)[3] if len(a) > 2 else "", int(a[1])))
    raise CommandError(
        "archive [status] | on|off | keep DAYS | search [TEXT] | more ID [TEXT] | delete ID | clear"
    )


def redact_secret(line: str) -> str:
    """A console line as it may be logged or echoed: the API key replaced, and what is said
    about the person (profile texts and notes) left out."""
    parts = line.strip().split()
    if len(parts) >= 3 and parts[0].lower() == "archive" and parts[1].lower() in ("search", "more"):
        keep = 2 if parts[1].lower() == "search" else 3  # never the words searched for
        return " ".join(parts[:keep]) + (" ****" if len(parts) > keep else "")
    if len(parts) >= 2 and parts[0].lower() == "profile":
        kind = parts[1].lower()
        action = parts[2].lower() if len(parts) >= 3 else ""
        keep = 3 if kind in ("place", "note") else 2
        if kind in ("place", "note") and action in ("here", "remove", "edit"):
            keep = 4  # only an id (of "note edit", not the text)
        hidden = len(parts) > keep
        return " ".join(parts[:keep]) + (" ****" if hidden else "")
    if (
        len(parts) >= 3
        and parts[0].lower() == "claude"
        and parts[1].lower() == "key"
        and parts[2] != "remove"
    ):
        return f"{parts[0]} {parts[1]} ****"
    return line.strip()


def parse_command(line: str) -> Command | None:
    """Parse one console line. Returns None for blank lines."""
    parts = line.strip().split()
    if not parts:
        return None
    name = _ALIASES.get(parts[0].lower(), parts[0].lower())
    raw_args = parts[1:]

    if name in _PLAIN:
        if raw_args:
            raise CommandError(f"{name}: expected no arguments")
        return Command(name)
    if name == "help":
        if len(raw_args) > 1:
            raise CommandError("help [WORD]")
        return Command("help", (raw_args[0],) if raw_args else ())
    if name in _NUMERIC:
        lo, hi = _NUMERIC[name]
        if not lo <= len(raw_args) <= hi:
            raise CommandError(f"{name}: expected {lo if lo == hi else f'{lo}-{hi}'} argument(s)")
        args = _numbers(name, raw_args)
        if name == "look" and not all(-1.0 <= a <= 1.0 for a in args):
            raise CommandError("look: x and y must be within -1..1")
        return Command(name, args)
    if name == "ping":
        if len(raw_args) > 1 or (raw_args and raw_args[0].lower() not in _PING_TARGETS):
            raise CommandError(f"ping: optional target is one of {', '.join(_PING_TARGETS)}")
        return Command("ping", (raw_args[0].lower(),) if raw_args else ())
    if name == "emotion":
        if not 1 <= len(raw_args) <= 2:
            raise CommandError("emotion: expected NAME [INTENSITY]")
        emotion = raw_args[0].lower()
        if emotion not in EMOTIONS:
            raise CommandError(f"emotion: one of {' '.join(EMOTIONS)}")
        intensity = _numbers(name, raw_args[1:])
        if intensity and not 0.0 <= intensity[0] <= 1.0:
            raise CommandError("emotion: intensity must be within 0..1")
        return Command("emotion", (emotion, *intensity))
    if name == "gesture":
        if not 1 <= len(raw_args) <= 2:
            raise CommandError("gesture: expected NAME [INTENSITY]")
        gesture = raw_args[0].lower()
        if gesture not in GESTURES:
            raise CommandError(f"gesture: one of {' '.join(GESTURES)}")
        intensity = _numbers(name, raw_args[1:])
        if intensity and not 0.0 <= intensity[0] <= 1.0:
            raise CommandError("gesture: intensity must be within 0..1")
        return Command("gesture", (gesture, *intensity))
    if name == "face":
        return _parse_face(raw_args)
    if name == "body":
        return _parse_body(line, raw_args)
    if name == "radar":
        return _parse_radar(raw_args)
    if name == "track":
        return _parse_track(raw_args)
    if name == "still":
        if len(raw_args) != 1 or raw_args[0].lower() not in ("on", "off"):
            raise CommandError("still on|off")
        return Command("still", (raw_args[0].lower(),))
    if name == "say":
        has_lang = len(raw_args) > 1 and raw_args[0].lower() in VOICES
        lang = raw_args[0].lower() if has_lang else "en"
        words = line.strip().split(None, 2 if has_lang else 1)
        if len(words) < (3 if has_lang else 2):
            raise CommandError("say: expected [en|de] TEXT")
        return Command("say", (lang, words[-1]))
    if name == "claude":
        return _parse_claude(line, raw_args)
    if name == "profile":
        return _parse_profile(line, raw_args)
    if name == "cost":
        return _parse_cost(raw_args)
    if name == "archive":
        return _parse_archive(line, raw_args)
    if name == "clock":
        args = [a.lower() for a in raw_args]
        if not set(args) <= {"full", "en", "de"}:
            raise CommandError("clock [full] [en|de]")
        return Command("clock", ("full" in args, "de" if "de" in args else "en"))
    if name == "timer":
        if not raw_args:
            return Command("timer", ())
        if raw_args[0].lower() == "cancel" and len(raw_args) == 1:
            return Command("timer", ("cancel",))
        try:
            minutes = float(raw_args[0].replace(",", "."))
        except ValueError:
            raise CommandError("timer [MIN [LABEL] | cancel]") from None
        return Command("timer", ("add", minutes, " ".join(line.strip().split()[2:])))
    if name == "remind":
        sub = raw_args[0].lower() if raw_args else ""
        rest = line.strip().split(None, 2)[2] if len(raw_args) > 1 else ""
        if sub in ("", "list"):
            return Command("remind", ())
        if sub in ("done", "snooze"):
            return Command("remind", (sub,))
        if sub == "card":
            return Command("remind", ("card", "de" if rest.lower() == "de" else "en"))
        if sub == "cancel" and rest:
            return Command("remind", ("cancel", rest))
        if sub == "say" and rest:
            return Command("remind", ("say", rest))
        if sub == "add" and rest:
            kind, _, spec = rest.partition(" ")
            when, _, text = spec.partition("|")
            if kind.lower() not in ("reminder", "alarm", "timer") or not when.strip():
                raise CommandError("remind add reminder|alarm|timer WHEN [| TEXT]")
            return Command("remind", ("add", kind.lower(), when.strip(), text.strip()))
        raise CommandError(
            "remind [add KIND WHEN [| TEXT] | cancel ID|all | done | snooze | card | say TEXT]"
        )
    if name == "quiet":
        if raw_args and len(raw_args) != 2:
            raise CommandError("quiet [HH:MM HH:MM] (the same twice: no quiet hours)")
        return Command("quiet", tuple(raw_args))
    if name == "weather":
        if raw_args and raw_args[0].lower() == "keep":
            if len(raw_args) != 2 or not raw_args[1].isdigit():
                raise CommandError("weather keep MINUTES (5..360)")
            return Command("weather", ("keep", int(raw_args[1])))
        if raw_args and raw_args[0].lower() in ("warnings", "warning", "alerts"):
            rest = [a.lower() for a in raw_args[1:]]
            ok = (
                rest in ([], ["on"], ["off"], ["check"], ["test"])
                or (
                    len(rest) == 2
                    and rest[0] == "level"
                    and rest[1] in ("minor", "moderate", "severe", "extreme")
                )
                or (
                    len(rest) == 2
                    and rest[0] == "test"
                    and rest[1] in ("minor", "moderate", "severe", "extreme")
                )
                or (len(rest) == 2 and rest[0] == "every" and rest[1].isdigit())
            )
            if not ok:
                raise CommandError("weather warnings [on|off|level LEVEL|every MIN|check|test [LEVEL]]")
            return Command("weather", ("warnings", *rest))
        if raw_args and raw_args[0].lower() in ("card", "full"):
            rest = raw_args[1:]
            lang = rest[0].lower() if rest and rest[0].lower() in ("en", "de") else "en"
            words = line.strip().split(None, 3 if rest and rest[0].lower() in ("en", "de") else 2)
            place = words[-1] if len(words) > (3 if rest and rest[0].lower() in ("en", "de") else 2) else ""
            return Command("weather", (raw_args[0].lower(), lang, place))
        return Command("weather", (line.strip().split(None, 1)[1],) if raw_args else ())
    if name == "listen":
        if not raw_args:
            return Command("listen", ("once",))
        if raw_args[0].lower() == "hear":
            # Typed text answered as if it had been heard (testing and demos without speaking).
            has_lang = len(raw_args) > 2 and raw_args[1].lower() in ("en", "de")
            words = line.strip().split(None, 3 if has_lang else 2)
            if len(words) < (4 if has_lang else 3):
                raise CommandError("listen hear [en|de] TEXT")
            return Command("listen", ("hear", raw_args[1].lower() if has_lang else "en", words[-1]))
        if raw_args[0].lower() == "reply":
            if len(raw_args) != 2 or raw_args[1].lower() not in ("off", "echo", "canned", "claude"):
                raise CommandError("listen reply off|echo|canned|claude")
            return Command("listen", ("reply", raw_args[1].lower()))
        if raw_args[0].lower() == "train":
            if len(raw_args) < 2:
                raise CommandError(
                    "listen train: the phrase to train, e.g. hey robot (or: listen train stop)"
                )
            return Command("listen", ("train", " ".join(raw_args[1:]).lower()))
        if raw_args[0].lower() == "phrase":
            if len(raw_args) < 2:
                raise CommandError("listen phrase: the wake phrase, e.g. hey jarvis")
            return Command("listen", ("phrase", " ".join(raw_args[1:]).lower()))
        if raw_args[0].lower() == "touch":
            (value,) = _numbers("listen touch", raw_args[1:]) if len(raw_args) == 2 else (0.0,)
            if not 1 <= value <= 16 or value != int(value):
                raise CommandError("listen touch: 1 (least) .. 16 (most sensitive)")
            return Command("listen", ("touch", int(value)))
        if raw_args[0].lower() in ("followup", "follow-up"):
            if len(raw_args) != 2:
                raise CommandError("listen followup off | SECONDS (2..20)")
            if raw_args[1].lower() in ("off", "0"):
                return Command("listen", ("followup", 0.0))
            (seconds,) = _numbers("listen followup", raw_args[1:])
            if not 2 <= seconds <= 20:
                raise CommandError("listen followup: off, or 2..20 seconds")
            return Command("listen", ("followup", seconds))
        if raw_args[0].lower() == "log":
            if len(raw_args) != 2 or raw_args[1].lower() not in ("on", "off"):
                raise CommandError("listen log: on | off")
            return Command("listen", ("log", raw_args[1].lower()))
        if raw_args[0].lower() == "status" and len(raw_args) == 1:
            return Command("listen", ("status",))
        if raw_args[0].lower() == "mode":
            if len(raw_args) != 2 or raw_args[1].lower() not in ("tap", "wake", "always"):
                raise CommandError("listen mode: tap | wake | always")
            return Command("listen", ("mode", raw_args[1].lower()))
        if raw_args[0].lower() == "model":
            if len(raw_args) != 2 or raw_args[1].lower() not in ("base", "small", "tiny", "medium"):
                raise CommandError("listen model: base | small (tiny, medium if downloaded)")
            return Command("listen", ("model", raw_args[1].lower()))
        if raw_args[0].lower() == "engine":
            if len(raw_args) != 2 or raw_args[1].lower() not in ENGINES:
                raise CommandError(f"listen engine: {' | '.join(ENGINES)}")
            return Command("listen", ("engine", raw_args[1].lower()))
        if raw_args[0].lower() in ("bargein", "barge-in", "barge"):
            rest = [w.lower() for w in raw_args[1:]]
            if rest in (["on"], ["off"]):
                return Command("listen", ("barge", rest[0] == "on", None))
            if len(rest) == 2 and rest[0] == "margin" and rest[1].isdigit() and 3 <= int(rest[1]) <= 30:
                return Command("listen", ("barge", None, int(rest[1])))
            raise CommandError("listen bargein on | off | margin 3..30")
        if raw_args[0].lower() == "bargetrace" and len(raw_args) <= 2:
            lang = raw_args[1].lower() if len(raw_args) == 2 else "en"
            if lang not in ("en", "de"):
                raise CommandError("listen bargetrace [en|de]")
            return Command("listen", ("bargetrace", lang))
        if raw_args[0].lower() == "echotest" and len(raw_args) <= 2:
            lang = raw_args[1].lower() if len(raw_args) == 2 else "en"
            if lang not in ("en", "de"):
                raise CommandError("listen echotest [en|de]")
            return Command("listen", ("echotest", lang))
        if raw_args[0].lower() != "record" or len(raw_args) > 2:
            raise CommandError("listen: expected nothing, model SIZE or record [SECONDS]")
        seconds = _numbers("listen record", raw_args[1:]) if len(raw_args) > 1 else (5.0,)
        if not 1 <= seconds[0] <= 30:
            raise CommandError("listen record: 1..30 seconds")
        return Command("listen", ("record", seconds[0]))
    if name == "camera":
        what = raw_args[0].lower() if raw_args else ""
        if what == "size" and len(raw_args) == 2:
            return Command("camera", ("size", raw_args[1].lower()))
        if what == "countdown" and len(raw_args) == 2:
            if raw_args[1].lower() in ("off", "0"):
                return Command("camera", ("countdown", 0))
            if raw_args[1].isdigit():
                return Command("camera", ("countdown", int(raw_args[1])))
            raise CommandError("camera countdown off|1..5")
        if what == "head":  # the head camera (2026-12-06)
            sub = raw_args[1].lower() if len(raw_args) > 1 else ""
            lang = raw_args[2].lower() if len(raw_args) > 2 else None
            if sub not in ("see", "snap") or len(raw_args) > 3 or lang not in (None, "en", "de"):
                raise CommandError("camera head see [en|de] | camera head snap")
            return Command("camera", ("head_" + sub, lang))
        lang = raw_args[1].lower() if len(raw_args) > 1 else None
        if what not in ("what", "scan", "snap") or len(raw_args) > 2 or lang not in (None, "en", "de"):
            raise CommandError(
                "camera what|scan [en|de], camera snap, camera size WxH, camera countdown off|1..5, "
                "camera head see|snap"
            )
        return Command("camera", (what, lang))
    if name == "pair":  # M1.4: pairing requests and paired devices (the panel's Login & security card)
        what = raw_args[0].lower() if raw_args else "list"
        if what == "list" and len(raw_args) <= 1:
            return Command("pair", ("list", ""))
        if what in ("accept", "reject", "forget") and len(raw_args) == 2:
            return Command("pair", (what, raw_args[1]))
        raise CommandError("pair [list] | pair accept|reject|forget DEVICE_ID")
    if name == "wifi":  # the head's access point (2026-12-07)
        if raw_args == ["head"] or [a.lower() for a in raw_args] == ["head"]:
            return Command("wifi", ("status",))
        if len(raw_args) == 3 and raw_args[0].lower() == "head" and raw_args[1].lower() == "pin":
            what = raw_args[2] if ":" in raw_args[2] else raw_args[2].lower()
            if what in ("here", "auto") or head_wifi.BSSID.match(what):
                return Command("wifi", ("pin", what))
        raise CommandError("wifi head | wifi head pin AA:BB:CC:DD:EE:FF|here|auto")
    if name == "vision":  # eye contact (M9 slice 2)
        if not raw_args:
            return Command("vision", ("status",))
        if len(raw_args) == 2 and raw_args[0].lower() == "faces" and raw_args[1].lower() in ("on", "off"):
            return Command("vision", (raw_args[1].lower(),))
        if len(raw_args) == 1 and raw_args[0].lower() == "fov":
            return Command("vision", ("fov",))
        if len(raw_args) == 2 and raw_args[0].lower() == "fov" and raw_args[1].lower() == "result":
            return Command("vision", ("fov_result",))
        raise CommandError("vision | vision faces on|off | vision fov [result]")
    if name == "mute":
        if len(raw_args) != 1 or raw_args[0].lower() not in ("on", "off"):
            raise CommandError("mute on|off")
        return Command("mute", (raw_args[0].lower() == "on",))
    if name == "privacy":
        if len(raw_args) != 1 or raw_args[0].lower() != "on":
            raise CommandError("privacy on (only the red key on the body switches it off)")
        return Command("privacy", (True,))
    if name == "volume":
        if len(raw_args) == 2 and raw_args[0].lower() == "max":
            (top,) = _numbers("volume max", raw_args[1:])
            if not 20 <= top <= 100:
                raise CommandError("volume max: 20..100")
            return Command("volume", ("max", int(top)))
        if len(raw_args) != 1:
            raise CommandError("volume: expected 0..100")
        (pct,) = _numbers("volume", raw_args)
        if not 0 <= pct <= 100:
            raise CommandError("volume: 0..100")
        return Command("volume", (int(pct),))
    if name == "voice":
        return _parse_voice(raw_args)
    raise CommandError(f"unknown command {parts[0]!r} (try 'help')")


def _parse_voice(raw: list[str]) -> Command:
    usage = (
        "voice: expected stop, list [en|de], use|try LANG NAME [SPEAKER], "
        "speaker|pitch|speed LANG N, reset LANG"
    )
    if not raw:
        return Command("voice", ("show",))
    sub, rest = raw[0].lower(), raw[1:]
    if sub == "stop" and not rest:
        return Command("voice", ("stop",))
    if sub == "list" and len(rest) <= 1:
        lang = rest[0].lower() if rest else ""
        if lang and lang not in LANGS:
            raise CommandError(usage)
        return Command("voice", ("list", lang))
    if not rest or rest[0].lower() not in LANGS:
        raise CommandError(usage)
    lang = rest[0].lower()
    if sub == "reset" and len(rest) == 1:
        return Command("voice", ("reset", lang))
    if sub in ("use", "try") and len(rest) in (2, 3):
        voice = find_voice(lang, rest[1])
        if voice is None:
            raise CommandError(f"voice: no {lang} voice {rest[1]!r} (voice list {lang})")
        speaker = int(_numbers("voice", rest[2:])[0]) if len(rest) == 3 else 0
        if not 0 <= speaker < voice.speakers:
            raise CommandError(f"voice: {voice.name} has speakers 0..{voice.speakers - 1}")
        return Command("voice", (sub, lang, voice.id, speaker))
    if sub in ("speaker", "pitch", "speed") and len(rest) == 2:
        (n,) = _numbers("voice", rest[1:])
        lo, hi = {"speaker": (0, 999), "pitch": PITCH_RANGE, "speed": SPEED_RANGE}[sub]
        if not lo <= n <= hi:
            raise CommandError(f"voice {sub}: {lo}..{hi}")
        return Command("voice", (sub, lang, int(n)))
    raise CommandError(usage)


def _numbers(name: str, raw: list[str]) -> tuple[float, ...]:
    try:
        return tuple(float(a) for a in raw)
    except ValueError as exc:
        raise CommandError(f"{name}: arguments must be numbers") from exc


_FACE_COLOR_WORDS = {
    "color": "face",
    "colour": "face",
    "skin": "face",
    "background": "background",
    "eyes": "eyes",
    "pupils": "pupils",
    "features": "features",
    "hair-color": "hair_color",
    "hair-colour": "hair_color",
    "lips": "lips",
    "shell": "shell",
    "accent": "accent",
}


def _parse_face(raw_args: list[str]) -> Command:
    usage = (
        "face: color|background|eyes|pupils|features|hair-color #RRGGBB, shape|hair|nose NAME, "
        "brows|lashes on|off, lips #RRGGBB, size|width|height|nose-size PCT, or reset"
    )
    if raw_args == ["reset"]:
        return Command("face", ("reset",))
    if len(raw_args) != 2:
        raise CommandError(usage)
    what, value = raw_args[0].lower(), raw_args[1]
    if what in _FACE_COLOR_WORDS:
        try:
            face_style_fields(**{_FACE_COLOR_WORDS[what]: value})
        except ValueError as exc:
            raise CommandError(f"face {what}: {exc}") from exc
        return Command("face", (_FACE_COLOR_WORDS[what], value.upper()))
    if what in ("size", "width", "height"):
        (pct,) = _numbers(f"face {what}", [value])
        if not 60 <= pct <= 100:
            raise CommandError(f"face {what}: 60..100 (%)")
        return Command("face", (what, pct))
    if what in ("nose-size", "nose_size") or (what == "nose" and value.isdigit()):
        (pct,) = _numbers("face nose-size", [value])
        if not NOSE_SIZE[0] <= pct <= NOSE_SIZE[1]:
            raise CommandError(f"face nose-size: {NOSE_SIZE[0]}..{NOSE_SIZE[1]} (%)")
        return Command("face", ("nose_size", pct))
    if what in ("brows", "lashes") and value.lower() in ("on", "off"):
        return Command("face", (what, value.lower() == "on"))
    if what == "nose" and value.lower() in ("on", "off"):
        return Command("face", ("nose", "button" if value.lower() == "on" else "none"))
    if what in FACE_CHOICES:
        choice = value.lower()
        if choice not in FACE_CHOICES[what]:
            raise CommandError(f"face {what}: one of {' '.join(FACE_CHOICES[what])}")
        return Command("face", (what, choice))
    raise CommandError(usage)


def _parse_body(line: str, raw_args: list[str]) -> Command:
    if not raw_args or raw_args[0].lower() not in _BODY_SUBCOMMANDS:
        raise CommandError(f"body: expected one of {', '.join(_BODY_SUBCOMMANDS)}")
    sub = raw_args[0].lower()
    if sub == "show":
        # Keep the text exactly as typed (inner spacing included).
        text = line.strip().split(None, 2)[2] if len(raw_args) > 1 else ""
        if not text:
            raise CommandError("body show: expected some text")
        return Command("body", ("show", text))
    if sub == "heart":
        if len(raw_args) != 2 or raw_args[1].lower() not in ("on", "off"):
            raise CommandError("body heart on|off")
        return Command("body", ("heart", raw_args[1].lower()))
    if sub in ("figure", "outfit", "shirt"):
        if len(raw_args) != 2 or raw_args[1].lower() not in BODY_CHOICES[sub]:
            raise CommandError(f"body {sub}: one of {' '.join(BODY_CHOICES[sub])}")
        return Command("body", (sub, raw_args[1].lower()))
    if sub in ("top", "bottom"):
        if len(raw_args) != 2:
            raise CommandError(f"body {sub}: expected #RRGGBB")
        try:
            body_style_fields(**{sub: raw_args[1]})
        except ValueError as exc:
            raise CommandError(f"body {sub}: {exc}") from exc
        return Command("body", (sub, raw_args[1].upper()))
    if sub == "scale":
        (pct,) = _numbers("body scale", raw_args[1:2]) if len(raw_args) == 2 else (0.0,)
        if not 70 <= pct <= 110:
            raise CommandError("body scale: 70..110 (%)")
        return Command("body", ("scale", pct))
    if sub == "shift":
        (mm,) = _numbers("body shift", raw_args[1:2]) if len(raw_args) == 2 else (-1.0,)
        if not 0 <= mm <= BODY_SHIFT_MAX_MM:
            raise CommandError(f"body shift: 0..{BODY_SHIFT_MAX_MM} (mm left, landscape; default 26)")
        return Command("body", ("shift", mm))
    if sub in BODY_SHAPE:
        lo, hi = BODY_SHAPE[sub]
        (pct,) = _numbers(f"body {sub}", raw_args[1:2]) if len(raw_args) == 2 else (-1.0,)
        if not lo <= pct <= hi:
            raise CommandError(f"body {sub}: {lo}..{hi} (% of the standard shape; default 100)")
        return Command("body", (sub, pct))
    if sub == "look":
        if raw_args[1:] != ["reset"]:
            raise CommandError("body look: expected 'reset'")
        return Command("body", ("look", "reset"))
    if sub == "captions":
        args = [a.lower() for a in raw_args[1:]]
        if args in (["on"], ["off"]):
            return Command("body", ("captions", args[0]))
        if len(args) == 2 and args[0] == "style" and args[1] in ("plain", "comic"):
            return Command("body", ("captions", "style", args[1]))
        raise CommandError("body captions on|off, body captions style plain|comic")
    if sub == "statusbar":
        if len(raw_args) != 2 or raw_args[1].lower() not in STATUS_LAYOUTS:
            raise CommandError(f"body statusbar: one of {' '.join(STATUS_LAYOUTS)}")
        return Command("body", ("statusbar", raw_args[1].lower()))
    if sub == "rotate":
        if len(raw_args) != 2 or raw_args[1] not in {str(r) for r in _ROTATIONS}:
            raise CommandError("body rotate: one of 0 90 180 270 (0/180 landscape, 90/270 portrait)")
        return Command("body", ("rotate", int(raw_args[1])))
    if len(raw_args) > 1:
        raise CommandError(f"body {sub}: expected no arguments")
    return Command("body", (sub,))


def _parse_track(raw_args: list[str]) -> Command:
    args = [a.lower() for a in raw_args]
    if not args:
        return Command("track", ("show",))
    if args in (["on"], ["off"]):
        return Command("track", (args[0],))
    if len(args) == 2 and args[0] == "faces":
        if args[1] in FACE_RISE_PRESETS:
            return Command("track", ("faces", float(FACE_RISE_PRESETS[args[1]])))
        (cm,) = _numbers("track faces", args[1:])
        if abs(cm) * 10 > FACE_RISE_MAX_MM:
            raise CommandError(f"track faces: within ±{FACE_RISE_MAX_MM // 10} cm")
        return Command("track", ("faces", cm * 10))
    raise CommandError("track: on | off | faces above|level|below|CM")


def _parse_radar(raw_args: list[str]) -> Command:
    args = [a.lower() for a in raw_args]
    if args and args[0] == "where":
        lang = args[1] if len(args) == 2 and args[1] in ("en", "de") else "en"
        if len(args) > 2 or (len(args) == 2 and args[1] not in ("en", "de")):
            raise CommandError("radar where [en|de]")
        return Command("radar", ("where", lang))
    if not args or args[0] != "cal":
        raise CommandError("radar: 'where' or 'cal' (radar cal start|go|retry|save|cancel|set|reset)")
    rest = args[1:]
    if not rest:
        return Command("radar", ("show",))
    sub = rest[0]
    if sub == "start":
        if len(rest) > 2:
            raise CommandError("radar cal start: expected an optional distance in cm")
        dist = _numbers("radar cal start", rest[1:])
        if dist and not 50 <= dist[0] <= 300:
            raise CommandError("radar cal start: the distance must be 50..300 cm")
        return Command("radar", ("start", *dist))
    if sub in (*_RADAR_CAL_ACTIONS, "reset", "show"):
        if len(rest) != 1:
            raise CommandError(f"radar cal {sub}: expected no arguments")
        return Command("radar", (sub,))
    if sub == "set":
        if len(rest) != 3 or rest[1] not in _RADAR_CAL_SET:
            raise CommandError(f"radar cal set: one of {' '.join(_RADAR_CAL_SET)} and a value")
        (value,) = _numbers("radar cal set", rest[2:])
        if rest[1] == "sign" and value not in (1.0, -1.0):
            raise CommandError("radar cal set sign: +1 or -1")
        return Command("radar", ("set", rest[1], value))
    raise CommandError("radar cal: start|go|retry|save|cancel|set|reset")


class CommandRunner:
    def __init__(
        self,
        server: DeviceServer,
        latency: LatencyTracker | None = None,
        body_console_port: int = BODY_CONSOLE_PORT,
        radar_cal: RadarCalRoutine | None = None,
        looks: LooksMemory | None = None,
        tts: PiperTts | None = None,
        recordings_dir: Path | None = None,
        stt: WhisperStt | None = None,
    ) -> None:
        self._server = server
        self._recordings_dir = recordings_dir or Path("state/recordings")
        self.stt = stt or WhisperStt(Path("state/stt"))
        self.listen: ListenService | None = None  # set by the assistant
        self.captions: Captions | None = None  # captions under the body figure; set by the assistant
        self.claude: ClaudeChat | None = None  # the conversation with Claude (M6); set by the assistant
        self.profile: Profile | None = None  # who it lives with, places, notes (T1); set by the assistant
        self.weather: Weather | None = None  # the get_weather tool (T2); set by the assistant
        self.cards: Any = None  # CardShow (cards/show.py): cards the Pi draws for the body (T3)
        self.alerts: Any = None  # WeatherAlerts (weather_alerts.py): official warnings (2026-12-08)
        self.on_new_warning: Any = None  # what the companion does with a new warning (card, said once)
        self.announcer: Any = None  # Announcer (announce.py): the quiet hours
        self.schedule: Any = None  # Schedule (schedule.py): timers, alarms, reminders (2026-12-08)
        self.on_answered: Any = None  # () -> awaitable: what rang is answered (the card goes)
        self.costs: CostBook | None = None  # what Claude costs (M6); set by the assistant
        self.archive: Archive | None = None  # Claude's answers kept on the Pi (T4); set by the assistant
        self.workspace: Any = None  # ConversationLog (workspace.py): the conversation the panel shows (T5)
        self.camera: Any = None  # BodyCamera (camera.py): the body camera (2026-12-04)
        self.head_camera: Any = None  # the head's camera (camera.py, role HEAD; 2026-12-06)
        self.faces: Any = None  # eye contact: the face finder (vision/faces.py)
        self.fov: Any = None  # the camera's field of view, measured (vision/fov.py)
        self.head_relay: Any = None  # the head camera's live stream (camera_live.LiveRelay)
        self._calm: asyncio.Task[None] | None = None  # back to neutral after an answer (slice C)
        self._moody = False  # an answer's tag set an emotion
        self._recorder: MicRecorder | None = None
        self.radar_cal = radar_cal or RadarCalRoutine(server)
        self.looks = looks or LooksMemory()  # sizes per body figure (in memory unless a file is given)
        self._figure_set: tuple[str, float] | None = None  # (figure, when) the Pi last set
        self.tts = tts
        self._speaking: asyncio.Task[None] | None = None
        self._latency = latency
        self._body_console_port = body_console_port

    async def run(self, cmd: Command) -> str:
        try:
            return await self._run(cmd)
        except NotConnectedError as exc:
            return str(exc)
        except TimeoutError:
            return f"{cmd.name}: no reply (timeout)"
        except ValueError as exc:
            return f"{cmd.name}: {exc}"

    async def _run(self, cmd: Command) -> str:
        server = self._server
        match cmd.name:
            case "help":
                return help_text(*cmd.args)
            case "status":
                return "\n".join(
                    [_block("head", server.state.snapshot()), _block("body", server.body.snapshot())]
                )
            case "devices":
                return self._devices()
            case "diag":
                reply = await server.request(MsgType.GET_DIAG)
                return json.dumps({k: reply[k] for k in ("radar", "link") if k in reply}, indent=2)
            case "ping":
                return await self._ping(str(cmd.args[0]) if cmd.args else "head")
            case "look":
                x, y = (float(a) for a in cmd.args)
                return _ack_text(await server.request(MsgType.LOOK, **look_fields(x, y)), "MANUAL_GAZE")
            case "head":
                yaw, pitch, *rest = (float(a) for a in cmd.args)
                fields = head_fields(yaw, pitch, rest[0] if rest else 0.5)
                return _ack_text(await server.request(MsgType.HEAD, **fields), "MANUAL_HEAD")
            case "auto":
                return _ack_text(await server.request(MsgType.AUTO), "AUTO_TRACK")
            case "selftest":
                return _ack_text(await server.request(MsgType.SELFTEST), "servo self-test running")
            case "emotion":
                name, *rest = cmd.args
                fields = emotion_fields(str(name), float(rest[0]) if rest else 0.7)
                delivered = await server.broadcast(MsgType.EMOTION, **fields)
                if not delivered:
                    return "no devices connected"
                return f"emotion {fields['name']} {fields['intensity']} sent to: {', '.join(delivered)}"
            case "gesture":
                name, *rest = cmd.args
                fields = gesture_fields(str(name), float(rest[0]) if rest else 1.0)
                delivered = await server.broadcast(
                    MsgType.GESTURE, roles=gesture_roles(fields["name"]), **fields
                )
                if not delivered:
                    return "no devices connected"
                return f"gesture {fields['name']} {fields['intensity']} sent to: {', '.join(delivered)}"
            case "face":
                return await self._face(cmd.args)
            case "body":
                return await self._body(cmd.args)
            case "radar":
                return await self._radar(cmd.args)
            case "track":
                return await self._track(cmd.args)
            case "still":
                on = cmd.args[0] == "on"
                reply = await server.request(MsgType.STILL, on=on)
                return _ack_text(reply, "the head holds still" if on else "the head may move again")
            case "say":
                return await self._say(str(cmd.args[0]), str(cmd.args[1]))
            case "claude":
                return await self._claude(cmd.args)
            case "profile":
                return self._profile(cmd.args)
            case "weather":
                return await self._weather(cmd.args)
            case "timer" | "remind":
                return await self._schedule(cmd)
            case "quiet":
                if self.announcer is None:
                    return "announcements are not set up in this companion"
                if cmd.args:
                    return self.announcer.set_quiet(str(cmd.args[0]), str(cmd.args[1]))
                start, end = self.announcer.quiet
                return f"quiet hours {start}-{end}" + (" (now)" if self.announcer.quiet_now() else "")
            case "clock":
                if self.cards is None:
                    return "cards are not set up in this companion"
                return await self.cards.clock(str(cmd.args[1]), bool(cmd.args[0]))
            case "cost":
                return self._cost(cmd.args)
            case "archive":
                return self._archive(cmd.args)
            case "listen":
                match cmd.args[0]:
                    case "hear":
                        if self.listen is None:
                            return "the listening service is not running"
                        await self.listen.hear_text(str(cmd.args[2]), str(cmd.args[1]))
                        return "answered as if heard (see the Listening card)"
                    case "record":
                        return await self._listen_record(float(cmd.args[1]))
                    case "barge":
                        if self.listen is None:
                            return "the listening service is not running"
                        return await self.listen.set_barge(cmd.args[1], cmd.args[2])
                    case "bargetrace":
                        return await self._barge_trace(str(cmd.args[1]))
                    case "echotest":
                        return await self._echo_test(str(cmd.args[1]))
                    case "mode":
                        if self.listen is None:
                            return "the listening service is not running"
                        return await self.listen.set_mode(str(cmd.args[1]))
                    case "status":
                        return (
                            self.listen.describe() if self.listen else "the listening service is not running"
                        )
                    case "followup":
                        if self.listen is None:
                            return "the listening service is not running"
                        return self.listen.set_follow_up(float(cmd.args[1]))
                    case "log":
                        if self.listen is None:
                            return "the listening service is not running"
                        return self.listen.set_log_text(cmd.args[1] == "on")
                    case "phrase":
                        if self.listen is None:
                            return "the listening service is not running"
                        return await self.listen.set_phrase(str(cmd.args[1]))
                    case "reply":
                        if self.listen is None:
                            return "the listening service is not running"
                        return self.listen.set_reply(str(cmd.args[1]))
                    case "train":
                        if self.listen is None:
                            return "the listening service is not running"
                        if cmd.args[1] == "stop":
                            return await self.listen.stop_training()
                        return await self.listen.train(str(cmd.args[1]))
                    case "touch":
                        reply = await self._server.request(MsgType.TOP_TOUCH, sensitivity=int(cmd.args[1]))
                        return _ack_text(reply, f"the head's top touch sensitivity: {int(cmd.args[1])} of 16")
                    case "model":
                        size = str(cmd.args[1])
                        if not self.stt.installed(size):
                            return f"the {size} model is not installed (tools/get_whisper_cpp.sh {size})"
                        self.stt.choose(size=size)
                        return f"speech-to-text model: {self.stt.describe()}"
                    case "engine":
                        engine = str(cmd.args[1])
                        previous = self.stt.engine
                        self.stt.choose(engine=engine)
                        if not self.stt.installed(self.stt.size):
                            self.stt.choose(engine=previous)
                            return (
                                f"{engine} has no {self.stt.size} model installed (tools/get_whisper_cpp.sh)"
                            )
                        return f"speech-to-text: {self.stt.describe()}"
                    case _:
                        return await self._listen_once()
            case "camera":
                return await self._camera(str(cmd.args[0]), cmd.args[1])
            case "vision":
                return self._vision(str(cmd.args[0]))
            case "wifi":
                base = device_web.base(self._server.session(Role.HEAD))
                if cmd.args[0] == "pin":
                    return await head_wifi.pin(base, str(cmd.args[1]))
                return head_wifi.describe(await head_wifi.status(base))
            case "pair":
                return self._pair(str(cmd.args[0]), str(cmd.args[1]))
            case "mute":
                await self._audio_hub().set_muted(bool(cmd.args[0]))
                return "the body's speaker is muted" if cmd.args[0] else "the body's speaker is on"
            case "privacy":
                reply = await self._server.request(MsgType.PRIVACY, to=Role.BODY, on=True)
                return _ack_text(reply, "privacy on: the robot stops listening (the red key switches it off)")
            case "volume":
                hub = self._audio_hub()
                if cmd.args[0] == "max":
                    await hub.set_volume_max(int(cmd.args[1]))
                    return (
                        f"speaker maximum {int(cmd.args[1])} % (saved on the body): volume 100 % plays at "
                        "that, lower volumes up to 40 dB below it"
                    )
                await hub.set_volume(int(cmd.args[0]))
                return f"volume {int(cmd.args[0])} % (saved on the body)"
            case "voice":
                return await self._voice_cmd(cmd.args)
            case "latency":
                summary = self._latency.summary() if self._latency else {}
                if not summary:
                    return "no latency samples yet"
                return "\n".join(
                    f"{name}: n={s['count']} last={s['last']:.1f} p50={s['p50']:.1f} p95={s['p95']:.1f} ms"
                    for name, s in sorted(summary.items())
                )
        raise CommandError(f"unhandled command {cmd.name}")

    async def _ping(self, target: str) -> str:
        server = self._server
        if target == "all":
            roles = [s.role for s in server.sessions()]
            if not roles:
                return "no devices connected"
            lines = []
            for role in roles:
                try:
                    lines.append(f"{role}: rtt {await server.ping(to=role):.1f} ms")
                except (NotConnectedError, TimeoutError) as exc:
                    lines.append(f"{role}: {exc or 'no reply (timeout)'}")
            return "\n".join(lines)
        role = Role(target)
        rtt = await server.ping(to=role)
        return f"rtt {rtt:.1f} ms" if role is Role.HEAD else f"{role}: rtt {rtt:.1f} ms"

    async def _face(self, args: tuple[float | str, ...]) -> str:
        """The head draws the face; the body follows the skin colour (hands, neck)."""
        server = self._server
        if args == ("reset",):
            fields = face_style_fields(reset=True)
        else:
            fields = face_style_fields(**{str(args[0]): args[1]})
        lines = []
        if server.session(Role.HEAD) is not None:
            reply = await server.request(MsgType.FACE_STYLE, **fields)
            lines.append(_ack_text(reply, "face style saved on the head"))
            if fields.get("reset") and reply.get("ok"):
                # A face reset keeps the face size remembered for this body.
                figure = self._body_figure()
                face = self._face_sizes(figure)
                if face:
                    await server.request(MsgType.FACE_STYLE, **face)
                    lines.append(f"face size {self._size_text(face)} kept for the {figure} body")
            changed = {k: fields[k] for k in ("size", "width", "height") if k in fields}
            if changed and reply.get("ok"):
                figure = self._body_figure()
                for key in ("width", "height"):
                    if key in changed or "size" in changed:
                        self.looks.remember(figure, f"face_{key}", changed.get(key, changed.get("size")))
                if figure:
                    what = " and ".join(k for k in ("size", "width", "height") if k in changed)
                    lines.append(f"face {what} remembered for the {figure} body")
        # The body follows the skin (hands, neck, legs under a skirt) and the background.
        if ({"face", "background", "reset"} & fields.keys()) and await server.broadcast(
            MsgType.FACE_STYLE, roles=(Role.BODY,), **fields
        ):
            lines.append("body follows the face")
        return "\n".join(lines) if lines else "head is not connected"

    async def _track(self, args: tuple[float | str, ...]) -> str:
        server = self._server
        match args[0]:
            case "show":
                a = server.state.last_state.get("attention")
                if not isinstance(a, dict):
                    return "the head reports no attention (not connected, or older firmware)"
                where = f", looking at x={a['x_mm']} y={a['y_mm']} mm" if "x_mm" in a else ""
                return (
                    f"follow people: {'on' if a.get('enabled') else 'off'}; {a.get('state')}{where}; "
                    f"{a.get('tracks', 0)} track(s), {a.get('ghosts', 0)} ghost spot(s); "
                    f"faces {a.get('face_rise_mm', 0) / 10:+.0f} cm from the eyes"
                )
            case "on" | "off":
                reply = await server.request(MsgType.TRACK, **track_fields(enabled=args[0] == "on"))
                return _ack_text(reply, f"follow people {args[0]}")
            case "faces":
                reply = await server.request(MsgType.TRACK, **track_fields(face_rise_mm=float(args[1])))
                return _ack_text(reply, f"faces {float(args[1]) / 10:+.0f} cm from the eyes")
        raise CommandError("unhandled track command")

    async def _radar(self, args: tuple[float | str, ...]) -> str:
        if args[0] == "where":
            return radar_where(self._server.state.radar, str(args[1]))
        routine = self.radar_cal
        match args[0]:
            case "show":
                return routine.describe()
            case "start":
                return await routine.start(float(args[1]) * 10 if len(args) > 1 else None)
            case "reset":
                return await routine.reset()
            case "set":
                field, scale = _RADAR_CAL_SET[str(args[1])]
                value = float(args[2]) * scale
                return await routine.set_values(**{field: int(value) if field == "x_sign" else value})
            case action:
                return await routine.action(str(action))

    def _audio_hub(self) -> AudioHub:
        hub = self._server.audio
        if hub is None or not hub.connected:
            raise NotConnectedError("the body's audio link is not connected")
        return hub

    PREVIEW: ClassVar[dict[str, str]] = {
        "en": "Hello! This is how I would sound. Do you like my voice?",
        "de": "Hallo! So würde ich klingen. Gefällt dir meine Stimme?",
    }

    async def _voice_cmd(self, args: tuple) -> str:
        what = args[0]
        if what == "stop":
            if self._speaking and not self._speaking.done():
                self._speaking.cancel()
                return "speech stopped"
            return "nothing is playing"
        if self.tts is None:
            return "no text-to-speech configured"
        settings = self.tts.settings
        if what == "show":
            return "\n".join(f"{lang}: {self._describe(c)}" for lang, c in settings.choice.items())
        if what == "list":
            lines = []
            for v in CATALOGUE:
                if args[1] and v.lang != args[1]:
                    continue
                mark = "*" if settings.choice[v.lang].voice == v.id else " "
                have = "" if self.tts.installed(v.id) else "  (not downloaded)"
                lines.append(f"{mark} {v.lang} {v.name:24s} {v.label}{have}")
            return "\n".join(lines)
        lang = args[1]
        if what == "reset":
            return f"{lang}: {self._describe(settings.reset(lang))}"
        if what == "try":
            choice = VoiceChoice(args[2], args[3], settings.choice[lang].pitch, settings.choice[lang].speed)
            if not self.tts.installed(choice.voice):
                return f"{choice.voice} is not downloaded (tools/get_voices.sh)"
            return await self._say(lang, self.PREVIEW[lang], choice)
        if what == "use":
            if not self.tts.installed(args[2]):
                return f"{args[2]} is not downloaded (tools/get_voices.sh)"
            c = settings.update(lang, voice=args[2], speaker=args[3])
        else:  # speaker, pitch, speed
            c = settings.update(lang, **{what: args[2]})
        return f"{lang}: {self._describe(c)}"

    @staticmethod
    def _describe(c: VoiceChoice) -> str:
        v = VOICE_BY_ID[c.voice]
        speaker = f", speaker {c.speaker}" if v.speakers > 1 else ""
        return f"{v.name}{speaker} ({v.label}); pitch {c.pitch:+d} %, speed {c.speed} %"

    async def _claude(self, args: tuple[Any, ...]) -> str:
        c = self.claude
        if c is None:
            return "Claude is not set up in this companion"
        match args[0]:
            case "key":
                return c.set_key(str(args[1]))
            case "remove":
                return c.remove_key()
            case "test":
                return await c.test()
            case "model":
                return c.set_model(str(args[1]))
            case "search":
                return c.set_web_search(args[1] == "on")
            case "smalltalk":
                return c.set_small_talk(args[1] == "on")
            case "emotions":
                return c.set_emotions(args[1] == "on")
            case "mode":
                return c.set_mode(str(args[1]))
            case "forget":
                return c.forget()
            case "ask":
                try:
                    answer = await c.reply(str(args[2]), str(args[1]))
                except ClaudeError as exc:
                    return f"no answer: {exc}"
                if self.archive is not None:
                    self.archive.add(str(args[2]), answer, str(args[1]), "console", c.last)
                return answer
        return c.describe()

    def _archive(self, args: tuple[Any, ...]) -> str:
        a = self.archive
        if a is None:
            return "the archive is not set up in this companion"
        match args[0]:
            case "on" | "off":
                return a.set_on(args[0] == "on")
            case "keep":
                return a.set_keep(int(args[1]))
            case "delete":
                return "entry deleted" if a.delete(int(args[1])) else "no such entry"
            case "clear":
                return f"archive cleared ({a.clear()} answers deleted)"
            case "search":
                # JSON for the panel's Archive card (newest first; "more" pages back from an id).
                before = int(args[2]) or None
                return json.dumps({"archive": a.search(str(args[1]), before_id=before)}, ensure_ascii=False)
        return a.describe()

    def _cost(self, args: tuple[Any, ...]) -> str:
        c = self.costs
        if c is None:
            return "costs are not counted in this companion"
        match args[0]:
            case "credit":
                return c.set_credit(args[1])  # type: ignore[arg-type]
            case "budget":
                return c.set_budget(str(args[1]), args[2])  # type: ignore[arg-type]
            case "limit":
                return c.set_limit_action(str(args[1]))
            case "warn":
                return c.set_warn_below(float(args[1]))
            case "body":
                return c.set_body(str(args[1]))
        return c.describe()

    async def _schedule(self, cmd: Command) -> str:
        sched = self.schedule
        if sched is None:
            return "timers and reminders are not set up in this companion"
        args = cmd.args
        lang = "de" if self.listen is not None and self.listen.last_lang == "de" else "en"
        try:
            if cmd.name == "timer":
                if not args:
                    return sched.left_text("en")
                if args[0] == "cancel":
                    gone = [sched.remove(i["id"]) for i in sched.of_kind("timer")]
                    return f"{len(gone)} timer(s) cancelled"
                item = sched.add_timer(float(args[1]) * 60, str(args[2]), lang)
                return f"timer {item['id']} set: {sched.describe_item(item)['when']}"
            match args:
                case ():
                    return sched.describe()
                case ("add", kind, when, text):
                    item = sched.add_parsed(str(kind), str(when), str(text), lang)
                    d = sched.describe_item(item)
                    return f"{d['kind']} {d['id']} set: {d['when']} {d['text']}".rstrip()
                case ("cancel", which):
                    if which == "all":
                        n = len(sched.items)
                        for item in list(sched.items):
                            sched.remove(item["id"])
                        return f"{n} removed"
                    return "removed" if sched.remove(str(which)) else f"no item {which}"
                case ("done",):
                    answered = sched.done()
                    if self.on_answered is not None:
                        await self.on_answered()
                    return f"{len(answered)} answered" if answered else "nothing rings"
                case ("snooze",):
                    snoozed = sched.snooze()
                    if self.on_answered is not None:
                        await self.on_answered()
                    return f"{len(snoozed)} again in 10 minutes" if snoozed else "nothing rings"
                case ("card", card_lang):
                    if self.cards is None:
                        return "cards are not set up in this companion"
                    return await self.cards.reminders(sched, str(card_lang))
                case ("say", text):
                    kind = voice_kind(str(text))
                    if kind is None:
                        return "not a timer, alarm or reminder command"
                    reply = sched.voice(kind, str(text), lang)
                    return reply or "could not read it (by voice it would go to Claude)"
        except ValueError as exc:
            return f"refused: {exc}"
        return sched.describe()

    async def _warnings(self, args: tuple[Any, ...]) -> str:
        alerts = self.alerts
        if alerts is None:
            return "weather warnings are not set up in this companion"
        match args:
            case ("on",) | ("off",):
                return alerts.set_enabled(args[0] == "on")
            case ("level", level):
                return alerts.set_level(str(level))
            case ("every", minutes):
                return alerts.set_every(int(minutes))
            case ("check",):
                try:
                    await asyncio.to_thread(alerts.check)
                except Exception as exc:
                    return f"cannot reach the warning service: {exc}"
                if self.on_new_warning is not None:
                    await alerts.deliver(self.on_new_warning)
            case ("test", *level):
                alert = alerts.add_test(str(level[0]) if level else "severe")
                if self.on_new_warning is not None:
                    await alerts.deliver(self.on_new_warning)
                return f"test warning added ({alert['severity']}, 30 minutes): {alert['spoken']['en']}"
        return alerts.describe()

    async def _weather(self, args: tuple[Any, ...]) -> str:
        if self.weather is None:
            return "the weather is not set up in this companion"
        if args and args[0] == "keep":
            return self.weather.set_keep(int(args[1]))
        if args and args[0] == "warnings":
            return await self._warnings(args[1:])
        if args and args[0] in ("card", "full"):
            if self.cards is None:
                return "cards are not set up in this companion"
            return await self.cards.weather(str(args[1]), str(args[2]) or None, full=args[0] == "full")
        text, error = await self.weather.run({"place": str(args[0])} if args else {})
        if error:
            return text
        w = json.loads(text)
        now = w["now"]
        days = "; ".join(f"{d['date'][5:]} {d['sky']} {d['min_c']}..{d['max_c']} °C" for d in w["days"])
        return f"{w['place']}: {now['temperature_c']} °C, {now['sky']}, wind {now['wind_kmh']} km/h · {days}"

    def _profile(self, args: tuple[Any, ...]) -> str:
        p = self.profile
        if p is None:
            return "the profile is not set up in this companion"
        a = [str(x) for x in args]
        match a[0]:
            case "field":
                return p.set_field(a[1], a[2])
            case "place_set":
                return p.set_place(a[2], a[3], a[1] or None)
            case "place_here":
                return p.place_here(a[1])
            case "place_remove":
                return p.remove_place(a[1])
            case "note_add":
                return p.add_note(a[1])
            case "note_edit":
                return p.edit_note(a[1], a[2])
            case "note_remove":
                return p.remove_note(a[1])
        return p.describe()

    def nod_on_yes(self) -> bool:
        """Feelings on the face are on (Claude's emotion tags, and the nod for a yes)."""
        return bool(self.claude is not None and getattr(self.claude, "emotions", False))

    async def express(self, tags: list[Tag]) -> None:
        """Show emotion and gesture tags on the head and the body (slice C); the mood goes back to
        neutral a little after the answer (calm_later)."""
        if self._calm and not self._calm.done():
            self._calm.cancel()
        for tag in tags:
            with contextlib.suppress(Exception):
                if tag.kind == "emotion":
                    await self._server.broadcast(MsgType.EMOTION, **emotion_fields(tag.name, tag.intensity))
                    self._moody = tag.name != "neutral"
                else:
                    fields = gesture_fields(tag.name, tag.intensity)
                    if tag.name in BODY_GESTURES:
                        await self._server.broadcast(MsgType.GESTURE, roles=(Role.BODY,), **fields)
                    # The head says whether it played it (it refuses while another gesture plays).
                    asyncio.get_running_loop().create_task(self._head_gesture(fields))
                log.info("express: %s %s %.1f", tag.kind, tag.name, tag.intensity)

    async def _head_gesture(self, fields: dict[str, Any]) -> None:
        try:
            reply = await self._server.request(MsgType.GESTURE, 3.0, to=Role.HEAD, **fields)
        except NotConnectedError:
            return
        except Exception as exc:  # a timeout: the head is busy or gone
            log.info("express: the head did not answer the %s (%s)", fields.get("name"), exc)
            return
        if not reply.get("ok", False):
            log.warning("express: the head refused the %s (%s)", fields.get("name"), reply.get("error"))

    def calm_later(self, delay_s: float = CALM_AFTER_S) -> None:
        """After an answer that showed a feeling: back to neutral in a moment (unless another starts)."""
        if not self._moody:
            return
        if self._calm and not self._calm.done():
            self._calm.cancel()

        async def calm() -> None:
            await asyncio.sleep(delay_s)
            self._moody = False
            with contextlib.suppress(Exception):
                await self._server.broadcast(MsgType.EMOTION, **emotion_fields("neutral", EMOTION_INTENSITY))

        self._calm = asyncio.get_running_loop().create_task(calm())

    async def stop_speaking(self) -> None:
        """Stop the speech now (a Talk tap while it speaks)."""
        if self._speaking and not self._speaking.done():
            self._speaking.cancel()
            with contextlib.suppress(asyncio.CancelledError, Exception):
                await self._speaking

    async def say(self, text: str, lang: str = "en") -> str:
        """Speak on the body (the radar calibration's prompts)."""
        return await self._say(lang, text)

    async def ring(self, text: str, lang: str = "en") -> str:
        """A chime, then the words (a timer, an alarm or a reminder; schedule.py)."""
        return await self._say(lang, text, before=chime())

    async def _say(self, lang: str, text: str, choice: VoiceChoice | None = None, before: bytes = b"") -> str:
        """Speak on the body: Piper on the Pi, streamed while it is being made."""
        hub = self._audio_hub()
        if self.tts is None:
            return "no text-to-speech configured"
        if self._speaking and not self._speaking.done():
            self._speaking.cancel()  # a new sentence replaces the one playing
        started = time.monotonic()

        async def run() -> None:
            try:
                first = True

                async def chunks():
                    nonlocal first
                    if before:
                        yield before
                    async for pcm in self.tts.speak(text, lang, choice):
                        if first:
                            first = False
                            log.info("say: first audio after %.0f ms", (time.monotonic() - started) * 1000)
                            if mouth:
                                mouth.phrase()  # the head: speech starts (slice E)
                        yield pcm

                if self.captions is not None:
                    await self.captions.robot(text)
                # The head's mouth moves with the speech (when the head is there).
                mouth = self._mouth_track()
                try:
                    seconds = await hub.play(chunks(), on_frame=mouth.add if mouth else None)
                except BaseException:
                    if mouth:
                        await mouth.stop()
                    if self.captions is not None:
                        with contextlib.suppress(Exception):
                            await self.captions.clear()
                    raise
                if mouth:
                    await mouth.finish()
                log.info("say (%s): %.1f s of speech: %s", lang, seconds, text[:60])
            except TtsUnavailable as exc:
                log.warning("say: %s", exc)

        if choice is None and not self.tts.available(lang):
            return f"voice for '{lang}' is not installed (pip install '.[voice]' and tools/get_voices.sh)"
        self._speaking = asyncio.get_running_loop().create_task(run())
        return f"speaking ({lang}): {text}"

    async def say_stream(self, sentences: AsyncIterator[str], lang: str = "en") -> bool:
        """Speak sentences as they come (Claude's answer while it is still written; slice B).

        Piper makes the next sentence while the current one plays; each sentence's caption shows as
        it starts. A Talk tap (stop_speaking) cancels it all, the text stream included. Returns once
        the speech has begun (hub.playing), so the listening waits for it; False if it cannot speak."""
        if self.tts is None or not self.tts.available(lang):
            return False
        try:
            hub = self._audio_hub()
        except NotConnectedError:
            return False
        if self._speaking and not self._speaking.done():
            self._speaking.cancel()
        started = time.monotonic()
        ready: asyncio.Queue[tuple[str, bytes, list[Tag]] | None] = asyncio.Queue(maxsize=2)

        async def make() -> None:
            """Sentences -> Piper, one ahead of the playback. Emotion tags are taken out here and
            shown when their sentence starts to play (slice C)."""
            waiting: list[Tag] = []  # a tag on its own waits for the next sentence
            first = True
            try:
                async for raw in sentences:
                    sentence, tags = split_tags(raw)
                    waiting += tags
                    if not sentence.strip(" .,!?"):
                        continue
                    tags, waiting = waiting, []
                    if first and self.nod_on_yes() and (nod := implied_gesture(sentence, tags)):
                        tags.append(nod)  # "Yes, ..." without a [nod]: nod anyway
                    first = False
                    made = time.monotonic()
                    pcm = b"".join([chunk async for chunk in self.tts.speak(sentence, lang)])
                    if ready.empty():  # the voice waits for this one: how long Piper took
                        log.info(
                            "say: Piper %.2f s for %.1f s of speech",
                            time.monotonic() - made,
                            len(pcm) / 32000,
                        )
                    await ready.put((sentence, pcm, tags))
                if waiting:  # tags after the last sentence: shown when it has been played
                    await ready.put(("", b"", waiting))
            finally:
                await ready.put(None)

        async def run() -> None:
            maker = asyncio.get_running_loop().create_task(make())
            mouth = self._mouth_track()
            spoken: list[str] = []

            async def chunks() -> AsyncIterator[bytes]:
                while (item := await ready.get()) is not None:
                    sentence, pcm, tags = item
                    if tags:
                        await self.express(tags)
                    if not pcm:
                        continue
                    if not spoken:
                        log.info("say: first sentence after %.0f ms", (time.monotonic() - started) * 1000)
                    spoken.append(sentence)
                    if mouth:
                        mouth.phrase()  # the head: a new phrase as this sentence starts playing
                    if self.captions is not None:
                        with contextlib.suppress(Exception):
                            await self.captions.robot(sentence)
                    yield pcm

            try:
                seconds = await hub.play(chunks(), on_frame=mouth.add if mouth else None)
                if mouth:
                    await mouth.finish()
                self.calm_later()
                log.info("say (%s): %.1f s of speech in %d sentences", lang, seconds, len(spoken))
            except BaseException:
                if mouth:
                    await mouth.stop()
                if self.captions is not None:
                    with contextlib.suppress(Exception):
                        await self.captions.clear()
                raise
            finally:
                maker.cancel()
                with contextlib.suppress(asyncio.CancelledError, Exception):
                    await maker

        self._speaking = asyncio.get_running_loop().create_task(run())
        for _ in range(40):  # until the hub plays (at once: it waits for the first sentence inside)
            if hub.playing or self._speaking.done():
                break
            await asyncio.sleep(0.025)
        return True

    async def _listen_once(self) -> str:
        """One sentence: listen until a pause, then speech-to-text."""
        if self.listen is not None:  # the service: the body's card, the history, the mode loop paused
            if self._speaking and not self._speaking.done():
                with contextlib.suppress(Exception):
                    await asyncio.wait_for(asyncio.shield(self._speaking), 15)
            t = await self.listen.listen_once()
            if t is None:
                return self.listen.last_error or "heard nothing (is privacy on, the red key?)"
            return t.describe()
        hub = self._audio_hub()
        if self._recorder is None:
            self._recorder = MicRecorder(hub)
        # Not while the robot speaks: its own voice would be the first thing it hears.
        if self._speaking and not self._speaking.done():
            with contextlib.suppress(Exception):
                await asyncio.wait_for(asyncio.shield(self._speaking), 15)
        for _ in range(100):  # the body plays out what is buffered
            if not hub.playing:
                break
            await asyncio.sleep(0.05)
        await asyncio.sleep(0.3)  # the room's echo
        ep = await self._recorder.utterance()
        if not ep.started:
            return "heard nothing (is privacy on, the red key?)"
        try:
            t = await asyncio.to_thread(self.stt.transcribe, ep.audio)
        except SttUnavailable as exc:
            return str(exc)
        log.info("listen: %d words heard", len(t.text.split()))
        if self._latency:
            self._latency.record("stt", (t.detect_s + t.transcribe_s) * 1000)
        cut = " (cut at the time limit)" if ep.cut else ""
        return t.describe() + cut

    async def _listen_record(self, seconds: float) -> str:
        hub = self._audio_hub()
        if self._recorder is None:
            self._recorder = MicRecorder(hub)
        pcm, frames = await self._recorder.record(seconds)
        path = save_recording(self._recordings_dir, pcm) if pcm else self._recordings_dir
        return describe_recording(seconds, pcm, frames, path)

    async def _barge_trace(self, lang: str) -> str:
        """Tuning barge-in: a long paragraph on the speaker while the body sends, per 20 ms frame, the
        loudness of its raw mic, of the mic after its echo canceller, and of the reference; saved as CSV.
        Talk over it (or not) to see what the detector sees; the body logs where it would have fired."""
        hub = self._audio_hub()
        if self.tts is None or not self.tts.available(lang):
            return "the trace needs a voice (no text-to-speech for this language)"
        got: list[bytes] = []
        hub.on_mic_ref = lambda payload: (
            got.append(payload) if len(payload) % 6 == 0 and len(payload) < 640 else None
        )
        try:
            await hub.ref_test(True, trace=True)
            await self._say(lang, BARGE_TRACE_TEXT[lang])
            if self._speaking is not None:
                with contextlib.suppress(Exception):
                    await asyncio.wait_for(asyncio.shield(self._speaking), 60)
            await asyncio.sleep(0.6)
        finally:
            hub.on_mic_ref = None
            with contextlib.suppress(Exception):
                await hub.ref_test(False)
        levels = trace_levels(b"".join(got))
        if not levels:
            return "nothing received: is barge-in off, or the body's firmware older than the trace?"
        self._recordings_dir.mkdir(parents=True, exist_ok=True)
        path = self._recordings_dir / time.strftime("trace-%Y%m%d-%H%M%S.csv")
        path.write_text("raw_dbfs,clean_dbfs,ref_dbfs\n" + "".join(f"{a},{b},{c}\n" for a, b, c in levels))
        return f"{describe_trace(levels)} -> {path}"

    def _pair(self, what: str, device_id: str) -> str:
        security = getattr(self._server, "security", None)
        if security is None:
            return "no pairing: HTTPS is off (web.tls)"
        if what == "list":
            lines = [f"robot CA SHA-256 {security.ca.fingerprint}"]
            lines += [f"waiting: {r.role} {r.device_id} ({r.name}, {r.address}) code {r.code}"
                      for r in security.pairing.pending()]  # fmt: skip
            lines += [f"paired: {p.role} {p.device_id} ({p.name})" for p in security.pairing.paired()]
            return "\n".join(lines)
        if what == "forget":
            return f"forgot {device_id}" if security.pairing.forget(device_id) else "no such paired device"
        ok = security.pairing.decide(device_id, what == "accept")
        return (
            f"{what}ed {device_id}" if ok else "no such request (it waits while the device stays connected)"
        )

    async def _camera(self, what: str, lang: Any) -> str:
        if what in ("head_see", "head_snap"):
            if self.head_camera is None:
                return "no head camera"
            if what == "head_see":
                if self.listen is None:
                    return "the listening service is not running"
                return await self.listen.look("see", lang)
            return await self._snap(self.head_camera, "head")
        if self.camera is None:
            return "no camera"
        if what == "size":
            return await self.camera.set_size(str(lang))
        if what == "countdown":
            return self.camera.set_countdown(int(lang))
        if what == "snap":
            return await self._snap(self.camera, "body")
        if self.listen is None:
            return "the listening service is not running"
        return await self.listen.look(what, lang)

    def _vision(self, what: str) -> str:
        if what in ("fov", "fov_result"):
            if self.fov is None:
                return "no camera measurement here"
            if what == "fov_result" or self.fov.running():
                return self.fov.status()
            return self.fov.start()
        if self.faces is None:
            return "no face finder"
        if what in ("on", "off"):
            return self.faces.set_enabled(what == "on")
        s = self.faces.status()
        state = "on" if s["enabled"] else "off"
        run = f"running, {s['fps']} frames/s, {s['detect_ms']} ms a frame" if s["running"] else s["why"]
        return f"eye contact {state} ({s['backend'] or 'no detector'}): {run}; faces seen {s['faces_seen']}"

    async def _snap(self, camera: Any, which: str) -> str:
        """A picture into state/recordings/ (camera-[head-]YYYYmmdd-HHMMSS.jpg)."""
        from companion.camera import CameraError

        try:
            pic = await camera.snapshot()
        except CameraError as exc:
            return f"no picture: {exc}"
        self._recordings_dir.mkdir(parents=True, exist_ok=True)
        prefix = "camera-head-" if which == "head" else "camera-"
        path = self._recordings_dir / time.strftime(f"{prefix}%Y%m%d-%H%M%S.jpg")
        path.write_bytes(pic.data)
        return f"a picture ({len(pic.data) // 1024} KB) -> {path}"

    async def _echo_test(self, lang: str) -> str:
        """Slice F, stage 0: a sentence on the speaker while the body sends its mic and its codec's echo
        reference; what the echo canceller on the body will have to deal with."""
        hub = self._audio_hub()
        if self.tts is None or not self.tts.available(lang):
            return "the echo test needs a voice (no text-to-speech for this language)"
        if self._server.body.privacy:
            return "privacy is on (the red key): the body sends no sound"
        got: list[bytes] = []
        hub.on_mic_ref = got.append
        text = ECHO_TEST_TEXT[lang]
        try:
            await hub.ref_test(True)
            await asyncio.sleep(1.0)  # the room alone first
            await self._say(lang, text)
            if self._speaking is not None:
                with contextlib.suppress(Exception):
                    await asyncio.wait_for(asyncio.shield(self._speaking), 25)
            await asyncio.sleep(0.8)  # the room's echo dies away
        finally:
            hub.on_mic_ref = None
            with contextlib.suppress(Exception):
                await hub.ref_test(False)
        stereo = b"".join(got)
        if not stereo:
            return "nothing received: is the body's firmware older than the echo test, or privacy on?"
        volume = self._server.body.last_body_state.get("volume")
        report = await asyncio.to_thread(echo_analyze, stereo, volume if isinstance(volume, int) else None)
        self._recordings_dir.mkdir(parents=True, exist_ok=True)
        path = self._recordings_dir / time.strftime("echo-%Y%m%d-%H%M%S.wav")
        path.write_bytes(wav_stereo(stereo))
        log.info("%s", report.describe())
        return f"{report.describe()} -> {path}"

    def _mouth_track(self) -> MouthTrack | None:
        """Lip-sync and the speech cues for the head (when the head is there)."""
        return MouthTrack(self._send_mouth, self._send_speech) if self._server.session(Role.HEAD) else None

    async def _send_speech(self, state: str) -> None:
        # The head nods and blinks with the phrases; the body moves its hands (talking hands, 2026-12-11).
        await self._server.broadcast(MsgType.SPEECH, roles=(Role.HEAD, Role.BODY), state=state)

    async def _send_mouth(self, level: float) -> None:
        await self._server.send(MsgType.MOUTH, to=Role.HEAD, open=level)

    def _body_figure(self) -> str | None:
        """The body's current figure, as it reports it (body_state)."""
        # The body reports its figure once a second; right after a switch, trust the switch.
        if self._figure_set and time.monotonic() - self._figure_set[1] < 3.0:
            return self._figure_set[0]
        figure = self._server.body.last_body_state.get("figure")
        return figure if isinstance(figure, str) else None

    def _face_sizes(self, figure: str | None) -> dict[str, int]:
        """face_style fields for the face width/height remembered for this figure."""
        sizes = self.looks.sizes(figure or "")
        return {k: sizes[f"face_{k}"] for k in ("width", "height") if f"face_{k}" in sizes}

    @staticmethod
    def _size_text(face: dict[str, int]) -> str:
        w, h = face.get("width"), face.get("height")
        return f"{w} %" if w == h else f"{w} % wide, {h} % high"

    async def _apply_sizes(self, figure: str) -> str:
        """After a figure change: that figure's remembered face and body sizes."""
        sizes = self.looks.sizes(figure)
        server = self._server
        notes = []
        if "body_scale" in sizes:
            reply = await server.request(
                MsgType.BODY_STYLE, to=Role.BODY, **body_style_fields(scale=sizes["body_scale"])
            )
            if reply.get("ok"):
                notes.append(f"body {sizes['body_scale']} %")
        face = self._face_sizes(figure)
        if face and server.session(Role.HEAD) is not None:
            reply = await server.request(MsgType.FACE_STYLE, **face)
            if reply.get("ok"):
                notes.append(f"face {self._size_text(face)}")
        return f"\nremembered sizes for the {figure} body: {', '.join(notes)}" if notes else ""

    async def _body(self, args: tuple[float | str, ...]) -> str:
        server = self._server
        match args[0]:
            case "show":
                fields = display_text_fields(str(args[1]))
                reply = await server.request(MsgType.DISPLAY_SHOW, to=Role.BODY, **fields)
                return _ack_text(reply, "card shown")
            case "clear":
                return _ack_text(await server.request(MsgType.DISPLAY_CLEAR, to=Role.BODY), "card cleared")
            case "status":
                return _block("body", server.body.snapshot())
            case "captions":
                if self.captions is None:
                    return "captions are not available"
                if args[1] == "style":
                    return await self.captions.set_style(str(args[2]))
                return await self.captions.set(args[1] == "on")
            case "statusbar":
                fields = status_bar_fields(layout=str(args[1]))
                reply = await server.request(MsgType.STATUS_BAR, to=Role.BODY, **fields)
                return _ack_text(reply, f"status bar: {args[1]} ({STATUS_LAYOUTS[str(args[1])]})")
            case "rotate":
                return await self._body_rotate(int(args[1]))
            case "shift":
                fields = body_style_fields(shift=args[1])
                reply = await server.request(MsgType.BODY_STYLE, to=Role.BODY, **fields)
                return _ack_text(reply, f"body {fields['shift']} mm left (landscape)")
            case name if name in BODY_SHAPE:
                fields = body_style_fields(**{str(name): args[1]})
                reply = await server.request(MsgType.BODY_STYLE, to=Role.BODY, **fields)
                return _ack_text(reply, f"body {str(name).replace('_', ' ')} {fields[str(name)]} %")
            case "heart":
                fields = body_style_fields(heart=args[1] == "on")
                reply = await server.request(MsgType.BODY_STYLE, to=Role.BODY, **fields)
                return _ack_text(reply, f"heartbeat {'shown' if fields['heart'] else 'hidden'}")
            case "figure" | "outfit" | "shirt" | "top" | "bottom" | "scale":
                fields = body_style_fields(**{str(args[0]): args[1]})
                reply = await server.request(MsgType.BODY_STYLE, to=Role.BODY, **fields)
                text = _ack_text(reply, "body look saved")
                if not reply.get("ok"):
                    return text
                if args[0] == "scale":
                    figure = self._body_figure()
                    self.looks.remember(figure, "body_scale", fields["scale"])
                    if figure:
                        text += f"\nbody size {fields['scale']} % remembered for the {figure} body"
                elif args[0] == "figure":
                    self._figure_set = (str(args[1]), time.monotonic())
                    text += await self._apply_sizes(str(args[1]))
                return text
            case "look":
                reply = await server.request(
                    MsgType.BODY_STYLE, to=Role.BODY, **body_style_fields(reset=True)
                )
                text = _ack_text(reply, "body look reset")
                if reply.get("ok"):  # back to the neutral figure, with its remembered sizes
                    self._figure_set = ("neutral", time.monotonic())
                    text += await self._apply_sizes("neutral")
                return text
        raise CommandError(f"unhandled body command {args[0]}")

    async def _body_rotate(self, degrees: int) -> str:
        """Store the rotation through the body's settings API, then restart it.

        Rotation is a body setting (NVS) that applies at boot, so this uses the
        body's own console API rather than a protocol message. The address is
        the one the body's WebSocket connected from.
        """
        session = self._server.session(Role.BODY)
        if session is None or not session.peer:
            raise NotConnectedError("body is not connected")
        base = f"http://{session.peer[0]}:{self._body_console_port}"
        save = await asyncio.to_thread(_http, "PUT", f"{base}/api/settings", {"rotation": degrees})
        if not save[0]:
            return f"refused: the body did not save the rotation ({save[1]})"
        await asyncio.to_thread(_http, "POST", f"{base}/reboot", None)
        kind = "portrait" if degrees in (90, 270) else "landscape"
        return f"ok: rotation {degrees} ({kind}) saved; the body restarts and reconnects in ~10 s"

    def _devices(self) -> str:
        lines = []
        now = time.monotonic()
        for role in Role:
            session = self._server.session(role)
            if session is None:
                lines.append(f"{role:<5} {role_label(role)} not connected")
                continue
            state = session.state
            uptime = f"{now - state.connected_at:.0f} s" if state.connected_at else "?"
            rtt = f"{state.rtt_ms:.1f} ms" if state.rtt_ms is not None else "-"
            info = session.info
            lines.append(
                f"{role:<5} {info.device_id}  fw {info.firmware}  proto v{info.protocol}  "
                f"rtt {rtt}  up {uptime}  from {session.peer[0] if session.peer else '?'}"
            )
        return "\n".join(lines)


def _http(method: str, url: str, payload: dict | None, timeout: float = 3.0) -> tuple[bool, str]:
    """Blocking HTTP call for asyncio.to_thread. Returns (ok, short reason)."""
    data = json.dumps(payload).encode() if payload is not None else b""
    req = urllib.request.Request(url, data=data, method=method, headers={"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            return True, resp.read(200).decode(errors="replace")
    except urllib.error.HTTPError as exc:
        return False, f"HTTP {exc.code}"
    except (urllib.error.URLError, OSError) as exc:
        return False, str(getattr(exc, "reason", exc))


def _block(title: str, snapshot: dict) -> str:
    return "\n".join([f"{title}:", *(f"{k:>11}: {v}" for k, v in snapshot.items())])


def _ack_text(reply: dict, ok_text: str) -> str:
    if reply.get("ok"):
        return f"ok: {ok_text}"
    return f"refused: {reply.get('error', 'unknown error')}"


async def interactive(runner: CommandRunner, stop: asyncio.Event) -> None:
    """Read commands from stdin until 'quit', EOF or `stop` is set.

    stdin is read on a daemon thread so a pending readline never blocks the
    event loop or process shutdown.
    """
    loop = asyncio.get_running_loop()
    lines: asyncio.Queue[str | None] = asyncio.Queue()

    def reader() -> None:
        for line in sys.stdin:
            loop.call_soon_threadsafe(lines.put_nowait, line)
        loop.call_soon_threadsafe(lines.put_nowait, None)

    threading.Thread(target=reader, name="cli-stdin", daemon=True).start()
    print("pi-companion console - type 'help'", flush=True)
    while not stop.is_set():
        line = await lines.get()
        if line is None:
            break
        try:
            cmd = parse_command(line)
        except CommandError as exc:
            print(exc, flush=True)
            continue
        if cmd is None:
            continue
        if cmd.name == "quit":
            break
        print(await runner.run(cmd), flush=True)
    stop.set()
