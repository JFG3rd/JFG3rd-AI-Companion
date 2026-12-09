"""Timers, alarms and reminders, medication included (M11 slice 2, 2026-12-08).

Set by voice ("set a timer for 10 minutes", "wake me at 7", "remind me every day at 8 pm to take my
tablets", in German too), by Claude (its tools), on the panel or in the console. Kept in
state/schedule.json, so they survive a restart.

When one is due it rings: a chime, the words, and a card on the body. It rings again every 5 minutes, up
to 3 times, until someone says "done" / "erledigt" / "thanks" / "stop", taps the card, or "snooze"
(10 minutes). A repeating one (every day, on weekdays, every Monday) then waits for its next time.
"""

from __future__ import annotations

import asyncio
import contextlib
import json
import logging
import re
import time
import uuid
from collections.abc import Awaitable, Callable
from datetime import datetime, timedelta
from pathlib import Path
from typing import Any

from companion.profile import meaningful_words
from companion.when import (
    cut as cut_spans,
)
from companion.when import (
    find_duration,
    find_when,
    next_due,
    normalise,
    say_duration,
    say_when,
    second_person,
)

log = logging.getLogger(__name__)

KINDS = ("timer", "alarm", "reminder")
REPEATS = ("none", "daily", "weekdays", "weekly")
RING_AGAIN_S = 300  # unanswered: again after 5 minutes
RINGS = 3  # at most
SNOOZE_S = 600
MAX_ITEMS = 60
TIMER_MAX_S = 24 * 3600
MISSED_AFTER_S = 2 * 3600  # one that was due while the companion was off rings late, up to this
TEXT_MAX = 120

# What the voice commands start with (after fillers): these go to `Schedule.voice`.
_LEAD = r"^(?:(?:hey|hi|okay|ok|please|bitte|robot|roboter|stackchan|so|well|and|und|now|jetzt|mal|can you|could you|kannst du|würdest du)\s+)*"  # noqa: E501
VOICE = {
    "timer": re.compile(
        _LEAD + r"(?:(?:set|start|put on|make|stell\w*|setz\w*|start\w*|mach\w*)\s+)?(?:me\s+|mir\s+)?"
        r"(?:(?:a|an|the|my|einen|ein|den|meinen)\s+)?(?:\d+(?::\d+)?\s+\w+\s+)?(?:timer|kurzzeitwecker|eieruhr)\b"
    ),
    "alarm": re.compile(
        _LEAD
        + r"(?:wake me(?: up)?|set (?:an |the |my )?alarm(?: clock)?|alarm(?: clock)?|weck\w* mich(?: auf)?"
        r"|stell\w* (?:mir )?(?:den |einen |meinen )?wecker|wecker)\b"
    ),
    "reminder": re.compile(
        _LEAD
        + r"(?:remind me|(?:set|add|make|create)\s+(?:me\s+)?(?:a\s+|an\s+)?reminder|erinner(?:e|n)?\s+mich"
        r"|(?:stell|setz|mach|leg)\w*\s+(?:mir\s+)?(?:eine\s+)?erinnerung|neue erinnerung)\b"
    ),
    "cancel": re.compile(
        _LEAD + r"(?:(?:cancel|delete|remove|stop|clear|turn off|switch off|forget)\s+"
        r"(?:the |my |all |all my |all the |"
        r"that )?(?:timers?|alarms?|alarm clock|reminders?)\b"
        r"|(?:lösch|loesch|entfern|streich|stopp|beend|vergiss)\w*\s+"
        r"(?:die |den |meine[mn]? |alle |alle meine |"
        r"das )?(?:erinnerung(?:en)?|wecker|timer)\b"
        r"|(?:erinnerung(?:en)?|wecker|timer|alarm)\s+(?:löschen|loeschen|abbrechen|aus|stoppen|beenden|off|weg)\b"
        r"|(?:schalte?|mach)\s+(?:den |die )?(?:wecker|timer)\s+aus\b|no alarm|kein wecker)"
    ),
}
WORDS = {
    "timer": ("timer", "kurzzeitwecker", "eieruhr"),
    "alarm": ("alarm", "alarms", "wecker"),
    "reminder": ("reminder", "reminders", "erinnerung", "erinnerungen"),
}


def voice_kind(text: str) -> str | None:
    """Which schedule command an utterance is ("timer", "alarm", "reminder", "cancel"), or None."""
    t = normalise(text)
    if len(t.split()) > 30:
        return None
    for kind in ("cancel", "timer", "alarm", "reminder"):
        if VOICE[kind].search(t):
            return kind
    return None


class Schedule:
    def __init__(self, path: Path | None = None, clock: Callable[[], float] = time.time) -> None:
        self._path = path
        self._clock = clock
        self.items: list[dict[str, Any]] = []
        self.missed: list[dict[str, Any]] = []  # rung 3 times without an answer, for the panel
        if path is not None:
            with contextlib.suppress(OSError, ValueError, TypeError, AttributeError):
                data = json.loads(path.read_text())
                self.items = [i for i in data.get("items", []) if self._valid(i)]
        self._catch_up()

    # ---------------------------------------------------------------- storing

    @staticmethod
    def _valid(item: Any) -> bool:
        return (
            isinstance(item, dict)
            and item.get("kind") in KINDS
            and isinstance(item.get("due"), (int, float))
            and item.get("repeat", "none") in REPEATS
        )

    def _save(self) -> None:
        if self._path is None:
            return
        self._path.parent.mkdir(parents=True, exist_ok=True)
        keep = [{k: v for k, v in i.items() if k not in ("ringing", "rang", "next_ring")} for i in self.items]
        tmp = self._path.with_suffix(".tmp")
        tmp.write_text(json.dumps({"items": keep}, ensure_ascii=False, indent=1))
        tmp.replace(self._path)

    def _now(self) -> datetime:
        return datetime.fromtimestamp(self._clock())

    def _catch_up(self) -> None:
        """After a start: what was due long ago is dropped (one-off) or moved on (repeating)."""
        now = self._clock()
        for item in list(self.items):
            item.setdefault("rang", 0)
            item["ringing"] = False
            if now - item["due"] > MISSED_AFTER_S:
                log.info("schedule: missed while off: %s %s", item["kind"], item.get("text", ""))
                self._finish(item, save=False)
        self._save()

    def add(
        self,
        kind: str,
        due: datetime,
        text: str = "",
        repeat: str = "none",
        lang: str = "en",
        at: str | None = None,
        wday: int | None = None,
        seconds: int | None = None,
    ) -> dict[str, Any]:
        if kind not in KINDS or repeat not in REPEATS:
            raise ValueError(f"kind {kind!r} / repeat {repeat!r}")
        if len(self.items) >= MAX_ITEMS:
            raise ValueError(f"full ({MAX_ITEMS} items): delete some first")
        if repeat != "none" and at is None:
            at = f"{due.hour:02d}:{due.minute:02d}"
        if repeat == "weekly" and wday is None:
            wday = due.weekday()
        item: dict[str, Any] = {
            "id": uuid.uuid4().hex[:8],
            "kind": kind,
            "text": " ".join(str(text).split())[:TEXT_MAX],
            "due": due.timestamp(),
            "repeat": repeat,
            "lang": "de" if lang == "de" else "en",
            "rang": 0,
            "ringing": False,
        }
        if at is not None:
            item["at"] = at
        if wday is not None:
            item["wday"] = wday
        if seconds is not None:
            item["seconds"] = int(seconds)
        self.items.append(item)
        self.items.sort(key=lambda i: i["due"])
        self._save()
        log.info("schedule: %s %s at %s (%s)", kind, item["text"], due.strftime("%Y-%m-%d %H:%M:%S"), repeat)
        return item

    def add_timer(self, seconds: float, label: str = "", lang: str = "en") -> dict[str, Any]:
        seconds = round(seconds)
        if not 1 <= seconds <= TIMER_MAX_S:
            raise ValueError("a timer runs from 1 second to 24 hours")
        due = datetime.fromtimestamp(self._clock() + seconds)
        return self.add("timer", due, label, lang=lang, seconds=seconds)

    def remove(self, item_id: str) -> dict[str, Any] | None:
        for item in self.items:
            if item["id"] == item_id:
                self.items.remove(item)
                self._save()
                log.info("schedule: removed %s %s", item["kind"], item.get("text", ""))
                return item
        return None

    def of_kind(self, kind: str | None = None) -> list[dict[str, Any]]:
        return [i for i in self.items if kind is None or i["kind"] == kind]

    def matching(self, text: str, kind: str | None = None) -> list[dict[str, Any]]:
        """Items whose text shares a meaningful word with `text`."""
        words = meaningful_words(text)
        if not words:
            return []
        return [i for i in self.of_kind(kind) if words & meaningful_words(i.get("text", ""))]

    # ---------------------------------------------------------------- ringing

    def ringing(self) -> list[dict[str, Any]]:
        return [i for i in self.items if i.get("ringing")]

    def tick(self) -> list[dict[str, Any]]:
        """The items to ring now (first time or again); gives up on one rung RINGS times."""
        now = self._clock()
        out = []
        for item in list(self.items):
            if item.get("ringing"):
                if now < item.get("next_ring", 0):
                    continue
                if item.get("rang", 0) >= RINGS:
                    log.info("schedule: no answer, given up: %s %s", item["kind"], item.get("text", ""))
                    self.missed = [*self.missed[-9:], {**item, "missed_at": now}]
                    self._finish(item)
                    continue
            elif now < item["due"]:
                continue
            item["ringing"] = True
            item["rang"] = item.get("rang", 0) + 1
            item["next_ring"] = now + RING_AGAIN_S
            out.append(item)
        return out

    def _finish(self, item: dict[str, Any], save: bool = True) -> None:
        """Answered (or given up): a one-off goes, a repeating one waits for its next time."""
        if item.get("repeat", "none") == "none" or not item.get("at"):
            if item in self.items:
                self.items.remove(item)
        else:
            nxt = next_due(self._now(), item["at"], item["repeat"], item.get("wday"))
            item.update(due=nxt.timestamp(), ringing=False, rang=0)
            item.pop("next_ring", None)
            self.items.sort(key=lambda i: i["due"])
        if save:
            self._save()

    def done(self) -> list[dict[str, Any]]:
        """ "Done" / "thanks" / a tap: every ringing one is answered."""
        answered = self.ringing()
        for item in answered:
            log.info("schedule: answered: %s %s", item["kind"], item.get("text", ""))
            self._finish(item, save=False)
        if answered:
            self._save()
        return answered

    def snooze(self, seconds: int = SNOOZE_S) -> list[dict[str, Any]]:
        """ "Snooze" / "later": the ringing ones again in 10 minutes."""
        snoozed = self.ringing()
        for item in snoozed:
            item.update(due=self._clock() + seconds, ringing=False, rang=0)
            item.pop("next_ring", None)
        if snoozed:
            self.items.sort(key=lambda i: i["due"])
            self._save()
        return snoozed

    async def run(self, on_ring: Callable[[dict[str, Any]], Awaitable[Any]], poll_s: float = 1.0) -> None:
        while True:
            await asyncio.sleep(poll_s)
            for item in self.tick():
                try:
                    await on_ring(item)
                except Exception:
                    log.exception("schedule: ringing %s failed", item.get("kind"))

    # ---------------------------------------------------------------- what to say

    def ring_text(self, item: dict[str, Any], lang: str | None = None) -> str:
        lang = lang or item.get("lang", "en")
        de = lang == "de"
        again = item.get("rang", 1) > 1
        text = second_person(item.get("text", ""), item.get("lang", lang))
        if item["kind"] == "timer":
            length = say_duration(item.get("seconds", 0), lang) if item.get("seconds") else ""
            if text:
                said = f"Der Timer für {text} ist abgelaufen." if de else f"The timer for {text} is done."
            elif de:
                said = f"Der Timer über {length} ist abgelaufen." if length else "Der Timer ist abgelaufen."
            else:
                said = f"Your {length} timer is done." if length else "Your timer is done."
        elif item["kind"] == "alarm":
            now = self._now()
            clock = f"{now.hour} Uhr {now.minute}" if de and now.minute else f"{now.hour} Uhr" if de else ""
            if not de:
                h = now.hour % 12 or 12
                clock = f"{h}:{now.minute:02d}" if now.minute else f"{h} o'clock"
            if now.hour < 11:
                said = f"Guten Morgen! Es ist {clock}." if de else f"Good morning! It's {clock}."
            else:
                said = f"Dein Wecker: es ist {clock}." if de else f"Your alarm: it's {clock}."
            if text:
                said += f" {text}."
        else:
            said = f"Erinnerung: {text}." if de else f"Reminder: {text}."
            if not again:
                said += " Sag erledigt, wenn du es gemacht hast." if de else " Say done when you have."
        if again:
            said = ("Noch einmal: " if de else "Once more: ") + said
        return said.replace("..", ".")

    def status_text(self, lang: str = "en") -> str | None:
        """The status bar: the soonest timer ("Timer 9:41"), or a ringing one."""
        de = lang == "de"
        if any(i["kind"] == "timer" for i in self.ringing()):
            return "Timer fertig!" if de else "Timer done!"
        timers = self.of_kind("timer")
        if not timers:
            return None
        left = max(0, round(min(i["due"] for i in timers) - self._clock()))
        h, rest = divmod(left, 3600)
        m, s = divmod(rest, 60)
        return f"Timer {h}:{m:02d}:{s:02d}" if h else f"Timer {m}:{s:02d}"

    def left_text(self, lang: str) -> str:
        de = lang == "de"
        timers = self.of_kind("timer")
        if not timers:
            return "Es läuft kein Timer." if de else "No timer is running."
        parts = []
        for t in timers[:3]:
            left = max(1, round(t["due"] - self._clock()))
            if left >= 120:
                left = round(left / 60) * 60  # minutes are enough
            what = f" ({t['text']})" if t.get("text") and len(timers) > 1 else ""
            parts.append(say_duration(left, lang) + what)
        joined = ", ".join(parts)
        return f"Noch {joined}." if de else f"{joined} left."

    def spoken_list(self, lang: str) -> str:
        de = lang == "de"
        if not self.items:
            return (
                "Ich habe keine Timer, Wecker oder Erinnerungen."
                if de
                else "You have no timers, alarms or reminders."
            )
        now = self._now()
        out = []
        for i in self.items[:6]:
            due = datetime.fromtimestamp(i["due"])
            when = say_when(due, now, lang, i.get("repeat", "none"), i.get("wday"))
            if i["kind"] == "timer":
                left = say_duration(max(60, round((i["due"] - self._clock()) / 60) * 60), lang)
                out.append(f"ein Timer, noch {left}" if de else f"a timer with {left} left")
            elif i["kind"] == "alarm":
                out.append(f"ein Wecker {when}" if de else f"an alarm {when}")
            else:
                text = second_person(i.get("text", ""), i.get("lang", lang))
                out.append(f"{when}: {text}" if text else when)
        more = len(self.items) - 6
        text = "; ".join(out)
        if more > 0:
            text += f"; und {more} weitere" if de else f"; and {more} more"
        return (f"Du hast: {text}." if de else f"You have: {text}.").replace("..", ".")

    # ---------------------------------------------------------------- by voice

    def voice(self, kind: str, utterance: str, lang: str) -> str | None:
        """A schedule command as heard; what to say, or None when it cannot be read (Claude takes it)."""
        de = lang == "de"
        t = normalise(utterance)
        now = self._now()
        if kind == "timer":
            found = find_duration(t)
            if found is None:
                return None
            seconds, _, end = found
            label = ""
            if m := re.match(r"\s*(?:for|für)\s+(.+)$", t[end:]):
                label = m.group(1).strip()
            try:
                self.add_timer(seconds, label, lang)
            except ValueError:
                return None
            length = say_duration(seconds, lang)
            if de:
                return _end(f"Okay, Timer für {length}" + (f", für {label}" if label else ""))
            return _end(f"Okay, a timer for {length}" + (f", for {label}" if label else ""))
        if kind == "alarm":
            rest = VOICE["alarm"].sub("", t, count=1)
            when = find_when(rest, now, prefer_am=True)
            if when is None or (when.relative is not None and when.relative < 60):
                return None
            self.add("alarm", when.due, "", when.repeat, lang, when.at, when.wday)
            said = say_when(when.due, now, lang, when.repeat, when.wday)
            if when.relative:
                said = f"in {say_duration(when.relative, lang)}"
            return _end(f"Okay, ich wecke dich {said}" if de else f"Okay, I'll wake you {said}")
        if kind == "reminder":
            rest = VOICE["reminder"].sub("", t, count=1)
            when = find_when(rest, now)
            if when is None:
                return None
            what = cut_spans(rest, when.spans)
            what = re.sub(
                r"^(?:(?:to|about|that|of|for|i have to|i need to|an|daran|dass|mich|zu|für|um)\b[\s,]*)+",
                "",
                what,
            ).strip()
            what = re.sub(r"\s+(?:please|bitte)$", "", what)
            if not meaningful_words(what):
                return None
            # Keep how it was said (capitals, German nouns): the words of the original after the lead.
            what = _original_words(utterance, what)
            self.add("reminder", when.due, what, when.repeat, lang, when.at, when.wday)
            said = (
                f"in {say_duration(when.relative, lang)}"
                if when.relative
                else say_when(when.due, now, lang, when.repeat, when.wday)
            )
            spoken = second_person(what, lang)
            return _end(
                f"Okay, ich erinnere dich {said}: {spoken}"
                if de
                else f"Okay, I'll remind you {said}: {spoken}"
            )
        if kind == "cancel":
            return self._voice_cancel(t, lang)
        return None

    def _voice_cancel(self, t: str, lang: str) -> str:
        de = lang == "de"
        words = set(t.split())
        kind = next((k for k, names in WORDS.items() if words & set(names)), None)
        everything = bool(words & {"all", "alle", "every"})
        rest = re.sub(r"\b(?:cancel|delete|remove|stop|clear|turn|switch|off|forget|the|my|all|that|timers?|"
            r"alarms?|"
                      r"clock|reminders?|for|about|lösch\w*|loesch\w*|entfern\w*|streich\w*|stopp\w*|beend\w*|"
                      r"vergiss|die|den|das|meine[mn]?|alle|erinnerung(?:en)?|wecker|timer|an|für|abbrechen|aus|"
                      r"schalte?|mach|weg|no|kein)\b", " ", t)  # fmt: skip
        targets = self.matching(rest, kind) if meaningful_words(rest) else []
        if not targets:
            pool = self.of_kind(kind)
            if everything or kind == "timer":
                targets = pool
            elif pool:
                targets = pool[:1]  # the next one
        if not targets:
            what = {"timer": ("kein Timer", "no timer"), "alarm": ("kein Wecker", "no alarm")}.get(
                kind or "", ("keine Erinnerung", "no reminder")
            )
            return f"Da ist {what[0]}." if de else f"There is {what[1]}."
        for item in targets:
            self.remove(item["id"])
        if len(targets) > 1:
            kinds = {i["kind"] for i in targets}
            names = {
                "timer": ("Timer", "timers"),
                "alarm": ("Wecker", "alarms"),
                "reminder": ("Erinnerungen", "reminders"),
            }
            what = names[kinds.pop()] if len(kinds) == 1 else ("Einträge", "items")
            return (
                f"Okay, {len(targets)} {what[0]} gelöscht."
                if de
                else f"Okay, I've cancelled {len(targets)} {what[1]}."
            )
        item = targets[0]
        name = {"timer": ("der Timer", "the timer"), "alarm": ("der Wecker", "the alarm")}.get(
            item["kind"], ("die Erinnerung", "the reminder")
        )
        text = second_person(item.get("text", ""), item.get("lang", lang))
        extra = f": {text}" if text and item["kind"] == "reminder" else ""
        return _end(
            f"Okay, {name[0]} ist gelöscht{extra}" if de else f"Okay, I've cancelled {name[1]}{extra}"
        )

    # ---------------------------------------------------------------- panel, console, Claude

    def describe_item(self, i: dict[str, Any], lang: str = "en") -> dict[str, Any]:
        due = datetime.fromtimestamp(i["due"])
        return {
            "id": i["id"],
            "kind": i["kind"],
            "text": i.get("text", ""),
            "due": due.strftime("%Y-%m-%d %H:%M"),
            "left_s": round(i["due"] - self._clock()),
            "repeat": i.get("repeat", "none"),
            "when": say_when(due, self._now(), lang, i.get("repeat", "none"), i.get("wday")),
            "ringing": bool(i.get("ringing")),
        }

    def status(self) -> dict[str, Any]:
        return {
            "items": [self.describe_item(i) for i in self.items],
            "missed": [
                {
                    "kind": i["kind"],
                    "text": i.get("text", ""),
                    "when": time.strftime("%H:%M", time.localtime(i["missed_at"])),
                }
                for i in self.missed
            ],
        }

    def describe(self) -> str:
        if not self.items:
            return "no timers, alarms or reminders"
        lines = []
        for i in self.items:
            d = self.describe_item(i)
            extra = " RINGING" if d["ringing"] else ""
            left = f" ({say_duration(max(0, d['left_s']), 'en')} left)" if i["kind"] == "timer" else ""
            lines.append(f"{d['id']}  {d['kind']:8} {d['when']}{left}  {d['text']}{extra}")
        return "\n".join(lines)

    def add_parsed(self, kind: str, when_text: str, text: str, lang: str = "en") -> dict[str, Any]:
        """The panel's, the console's and Claude's way: "20:00", "2026-12-24 09:00", "+20" (minutes),
        "daily 20:00", "weekdays 07:00", "weekly mon 09:00", or anything `find_when` reads."""
        now = self._now()
        w = when_text.strip().lower()
        repeat, wday = "none", None
        m = re.match(r"^(daily|weekdays|weekly)\s+(?:(mon|tue|wed|thu|fri|sat|sun)\w*\s+)?(.+)$", w)
        if m:
            repeat = m.group(1)
            if repeat == "weekly":
                if not m.group(2):
                    raise ValueError("weekly needs a day: weekly mon 09:00")
                wday = ("mon", "tue", "wed", "thu", "fri", "sat", "sun").index(m.group(2))
            w = m.group(3)
        if mm := re.fullmatch(r"\+(\d+(?:\.\d+)?)", w):
            due = now + timedelta(minutes=float(mm.group(1)))
        elif mm := re.fullmatch(r"(\d{4}-\d{2}-\d{2})[ t](\d{1,2}:\d{2})", w):
            due = datetime.strptime(f"{mm.group(1)} {mm.group(2)}", "%Y-%m-%d %H:%M")
            if due <= now:
                raise ValueError("that time has passed")
        elif mm := re.fullmatch(r"(\d{1,2}):(\d{2})", w):
            at = f"{int(mm.group(1)):02d}:{mm.group(2)}"
            if int(mm.group(1)) > 23 or int(mm.group(2)) > 59:
                raise ValueError(f"not a time: {w}")
            due = next_due(now, at, repeat, wday)
        else:
            found = find_when(normalise(w), now, prefer_am=kind == "alarm")
            if found is None:
                raise ValueError(f"cannot read the time {when_text!r} (HH:MM, YYYY-MM-DD HH:MM, +MIN)")
            due, repeat, wday = found.due, found.repeat if repeat == "none" else repeat, found.wday
        if kind == "timer":
            return self.add_timer((due - now).total_seconds(), text, lang)
        if kind == "reminder" and not text.strip():
            raise ValueError("a reminder needs a text")
        return self.add(kind, due, text, repeat, lang, wday=wday)


def _end(text: str) -> str:
    """A sentence ends with one full stop ("7 a.m." stays as it is)."""
    text = text.rstrip()
    return text if text.endswith((".", "!", "?")) else text + "."


def _original_words(utterance: str, normalised_part: str) -> str:
    """The words of `utterance` that `normalised_part` came from (keeps capitals and spelling); falls back
    to the normalised text."""
    words = utterance.replace(",", " ").split()
    target = normalised_part.split()
    if not target:
        return normalised_part
    norm = [normalise(w) for w in words]
    n = len(target)
    for start in range(len(words)):
        joined = " ".join(x for x in norm[start : start + n] if x)
        if joined == " ".join(target):
            return " ".join(words[start : start + n]).strip(" .!?")
    return normalised_part
