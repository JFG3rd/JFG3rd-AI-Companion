"""Timers, alarms and reminders (M11 slice 2, 2026-12-08): the time parser in English and German, ringing,
repeating, answering, surviving a restart, the voice commands, Claude's tools, the cards and the console."""

from __future__ import annotations

import asyncio
import json
from datetime import datetime, timedelta
from pathlib import Path
from typing import Any

import pytest

from companion.audio.chime import chime
from companion.audio.commands import CommandContext, match_command, run_command
from companion.cards import rows as rows_card
from companion.cards.show import short_when
from companion.cli import parse_command
from companion.llm.robot_tools import SCHEDULE_TOOLS, run_schedule_tool
from companion.schedule import RING_AGAIN_S, RINGS, Schedule, voice_kind
from companion.when import find_duration, find_when, normalise, say_duration, say_when, second_person

NOW = datetime(2026, 12, 8, 10, 0)  # a Tuesday


class Clock:
    def __init__(self, at: datetime = NOW) -> None:
        self.t = at.timestamp()

    def __call__(self) -> float:
        return self.t

    def jump(self, seconds: float) -> None:
        self.t += seconds


@pytest.mark.parametrize(
    ("said", "seconds"),
    [
        ("ten minutes", 600), ("5 minutes", 300), ("half an hour", 1800), ("an hour and a half", 5400),
        ("2 hours and 15 minutes", 8100), ("90 seconds", 90), ("zehn Minuten", 600),
        ("eine halbe Stunde", 1800),
        ("anderthalb Stunden", 5400), ("fünfundzwanzig Minuten", 1500), ("1,5 Stunden", 5400),
        ("a quarter of an hour", 900), ("eine Viertelstunde", 900), ("twenty-five minutes", 1500),
    ],
)  # fmt: skip
def test_durations(said: str, seconds: int) -> None:
    found = find_duration(normalise(said))
    assert found is not None and found[0] == seconds


@pytest.mark.parametrize(
    ("said", "prefer_am", "due", "repeat"),
    [
        ("at 8 pm", False, "2026-12-08 20:00", "none"),
        ("at 8", False, "2026-12-08 20:00", "none"),  # 8 a.m. has passed: the next 8 is 20:00
        ("at 9:30", False, "2026-12-08 21:30", "none"),
        ("tomorrow at 7", False, "2026-12-09 07:00", "none"),
        ("tomorrow at 3", False, "2026-12-09 15:00", "none"),
        ("every day at 8 pm", False, "2026-12-08 20:00", "daily"),
        ("on weekdays at 6:30", True, "2026-12-09 06:30", "weekdays"),
        ("every monday at 10", False, "2026-12-14 10:00", "weekly"),
        ("in 20 minutes", False, "2026-12-08 10:20", "none"),
        ("at noon", False, "2026-12-08 12:00", "none"),
        ("at 7:30 in the morning", False, "2026-12-09 07:30", "none"),
        ("quarter to eight", False, "2026-12-08 19:45", "none"),
        ("um 20 Uhr", False, "2026-12-08 20:00", "none"),
        ("20 Uhr", False, "2026-12-08 20:00", "none"),
        ("halb acht", False, "2026-12-08 19:30", "none"),
        ("viertel nach sieben abends", False, "2026-12-08 19:15", "none"),
        ("morgen früh um 7", False, "2026-12-09 07:00", "none"),
        ("jeden Tag um acht Uhr abends", False, "2026-12-08 20:00", "daily"),
        ("werktags um halb sieben", True, "2026-12-09 06:30", "weekdays"),
        ("in zwanzig Minuten", False, "2026-12-08 10:20", "none"),
        ("am Montag um 9", False, "2026-12-14 09:00", "none"),
        ("um 7 Uhr 30", False, "2026-12-08 19:30", "none"),
        ("10 nach 7", False, "2026-12-08 19:10", "none"),
        ("tomorrow", False, "2026-12-09 09:00", "none"),
    ],
)
def test_times(said: str, prefer_am: bool, due: str, repeat: str) -> None:
    w = find_when(normalise(said), NOW, prefer_am)
    assert w is not None, said
    assert (w.due.strftime("%Y-%m-%d %H:%M"), w.repeat) == (due, repeat)


def test_not_a_time() -> None:
    for said in ("hello there", "today", "for 10 minutes", "the 5 apples"):
        assert find_when(normalise(said), NOW) is None, said


def test_saying_it() -> None:
    assert say_duration(5400, "en") == "1 hour and 30 minutes" and say_duration(60, "de") == "eine Minute"
    at8 = NOW.replace(hour=20)
    assert say_when(at8, NOW, "en") == "today at 8 p.m." and say_when(at8, NOW, "de") == "heute um 20 Uhr"
    assert say_when(at8, NOW, "de", "daily") == "jeden Tag um 20 Uhr"
    assert say_when(at8 + timedelta(days=1), NOW, "en") == "tomorrow at 8 p.m."
    assert second_person("take my tablets", "en") == "take your tablets"
    assert second_person("an meine Tabletten", "de") == "an deine Tabletten"


VOICE = [
    ("Set a timer for ten minutes", "en", "Okay, a timer for 10 minutes."),
    ("Stell einen Timer auf zehn Minuten", "de", "Okay, Timer für 10 Minuten."),
    ("timer 5 minutes for the eggs", "en", "Okay, a timer for 5 minutes, for the eggs."),
    ("Wake me at 7", "en", "Okay, I'll wake you tomorrow at 7 a.m."),
    ("Weck mich morgen um halb sieben", "de", "Okay, ich wecke dich morgen um 6 Uhr 30."),
    ("Remind me every day at 8 pm to take my tablets", "en",
     "Okay, I'll remind you every day at 8 p.m.: take your tablets."),
    ("Remind me to call Anna in 20 minutes", "en", "Okay, I'll remind you in 20 minutes: call Anna."),
    ("Erinnere mich um 20 Uhr an meine Tabletten", "de",
     "Okay, ich erinnere dich heute um 20 Uhr: deine Tabletten."),
    ("set a reminder for 8 pm to water the plants", "en",
     "Okay, I'll remind you today at 8 p.m.: water the plants."),
]  # fmt: skip


def test_voice_sets_them() -> None:
    sched = Schedule(None, clock=Clock())
    for said, lang, reply in VOICE:
        kind = voice_kind(said)
        assert kind is not None, said
        assert sched.voice(kind, said, lang) == reply
    assert len(sched.items) == len(VOICE)
    tablets = next(i for i in sched.items if i["repeat"] == "daily")
    assert tablets["text"] == "take my tablets" and tablets["at"] == "20:00"
    assert next(i for i in sched.items if "Anna" in i["text"])["text"] == "call Anna"  # as it was said


def test_what_is_not_a_schedule_command() -> None:
    for said in (
        "erinnerst du dich an morgen",
        "what's on the timer of my oven",
        "tell me about alarms in history",
    ):
        assert voice_kind(said) is None, said
    sched = Schedule(None, clock=Clock())
    assert sched.voice("reminder", "remind me about it", "en") is None  # no time: Claude takes it
    assert sched.voice("timer", "set a timer", "en") is None


def test_cancel_by_voice() -> None:
    sched = Schedule(None, clock=Clock())
    sched.voice("reminder", "remind me at 8 pm to call Anna", "en")
    sched.voice("reminder", "remind me at 9 pm to take my tablets", "en")
    sched.add_timer(600)
    sched.add_timer(60)
    assert sched.voice("cancel", "cancel the reminder about Anna", "en") == (
        "Okay, I've cancelled the reminder: call Anna."
    )
    assert sched.voice("cancel", "cancel the timer", "en") == "Okay, I've cancelled 2 timers."
    assert sched.voice("cancel", "Lösche den Wecker", "de") == "Da ist kein Wecker."
    assert [i["text"] for i in sched.items] == ["take my tablets"]


def test_ringing_repeating_and_giving_up() -> None:
    clock = Clock()
    sched = Schedule(None, clock=clock)
    item = sched.add_timer(60, "", "en")
    assert sched.tick() == [] and sched.status_text() == "Timer 1:00"
    clock.jump(60)
    assert sched.tick() == [item] and sched.ring_text(item) == "Your 1 minute timer is done."
    assert sched.status_text() == "Timer done!"
    assert sched.tick() == []  # not again at once
    clock.jump(RING_AGAIN_S)
    assert sched.tick() == [item] and sched.ring_text(item).startswith("Once more:")
    for _ in range(RINGS - 2):
        clock.jump(RING_AGAIN_S)
        assert sched.tick() == [item]
    clock.jump(RING_AGAIN_S)
    assert sched.tick() == [] and sched.items == [] and sched.missed  # given up, noted


def test_done_and_snooze_and_repeats() -> None:
    clock = Clock()
    sched = Schedule(None, clock=clock)
    pills = sched.add("reminder", NOW.replace(hour=20), "take my tablets", "daily", "en")
    work = sched.add("alarm", NOW + timedelta(days=1, hours=-3), "", "weekdays", "de")  # Wed 07:00
    clock.jump(10 * 3600)
    assert sched.tick() == [pills]
    assert sched.ring_text(pills) == "Reminder: take your tablets. Say done when you have."
    assert sched.snooze() == [pills] and not sched.ringing()
    clock.jump(600)
    assert sched.tick() == [pills]
    assert sched.done() == [pills]
    assert datetime.fromtimestamp(pills["due"]) == datetime(2026, 12, 9, 20, 0)  # tomorrow again
    clock.t = datetime(2026, 12, 9, 7, 0).timestamp()
    assert sched.tick() == [work] and sched.ring_text(work).startswith("Guten Morgen! Es ist 7 Uhr.")
    sched.done()
    assert datetime.fromtimestamp(work["due"]) == datetime(2026, 12, 10, 7, 0)
    clock.t = datetime(2026, 12, 11, 8, 0).timestamp()  # Friday: the next is Monday
    sched.tick()
    sched.done()
    assert datetime.fromtimestamp(work["due"]) == datetime(2026, 12, 14, 7, 0)


def test_kept_across_a_restart(tmp_path: Path) -> None:
    clock = Clock()
    path = tmp_path / "schedule.json"
    sched = Schedule(path, clock=clock)
    sched.add("reminder", NOW.replace(hour=20), "take my tablets", "daily")
    sched.add("reminder", NOW.replace(hour=11), "call Anna")
    sched.add("reminder", NOW.replace(hour=10, minute=30), "soon")
    clock.jump(2.75 * 3600)  # off until 12:45: 10:30 and 11:00 passed
    again = Schedule(path, clock=clock)
    assert [i["text"] for i in again.items] == ["call Anna", "take my tablets"]  # 11:00 is under 2 hours late
    assert again.tick()[0]["text"] == "call Anna"  # it rings late
    assert json.loads(path.read_text())["items"][0].get("ringing") is None  # not saved
    path.write_text("not json")
    assert Schedule(path, clock=clock).items == []


def test_add_parsed_panel_and_console() -> None:
    sched = Schedule(None, clock=Clock())
    assert sched.describe_item(sched.add_parsed("reminder", "20:00", "tablets"))["due"] == "2026-12-08 20:00"
    assert sched.add_parsed("reminder", "daily 08:00", "pills")["repeat"] == "daily"
    weekly = sched.add_parsed("reminder", "weekly fri 09:00", "bins")
    assert weekly["wday"] == 4 and sched.describe_item(weekly)["due"] == "2026-12-11 09:00"
    assert sched.add_parsed("timer", "+5", "")["seconds"] == 300
    assert sched.add_parsed("alarm", "tomorrow at 7", "")["kind"] == "alarm"
    with pytest.raises(ValueError):
        sched.add_parsed("reminder", "20:00", "")
    with pytest.raises(ValueError):
        sched.add_parsed("reminder", "2020-01-01 10:00", "past")
    with pytest.raises(ValueError):
        sched.add_parsed("reminder", "whenever", "x")
    assert parse_command("remind add reminder daily 20:00 | take my tablets").args == (
        "add", "reminder", "daily 20:00", "take my tablets",
    )  # fmt: skip
    assert parse_command("timer 5 eggs").args == ("add", 5.0, "eggs")
    assert parse_command("remind cancel ab12cd34").args == ("cancel", "ab12cd34")


def test_voice_commands_through_the_matcher() -> None:
    clock = Clock()
    sched = Schedule(None, clock=clock)
    closed: list[str] = []

    async def answered() -> None:
        closed.append("card")

    ctx = CommandContext(schedule=sched, answered=answered)

    def run(text: str, lang: str = "en") -> str | None:
        m = match_command(text)
        assert m is not None, text
        return asyncio.run(run_command(m, lang, ctx))

    assert match_command("done") is not None and run("done") is None  # nothing rings: ordinary talk
    assert run("Hey robot, set a timer for 2 minutes.") == "Okay, a timer for 2 minutes."
    assert run("how long is left") == "2 minutes left."
    assert run("wie lange noch", "de") == "Noch 2 Minuten."
    clock.jump(120)
    sched.tick()
    assert run("erledigt", "de") == "Okay." and closed == ["card"] and sched.items == []
    assert run("what are my reminders") == "You have no timers, alarms or reminders."
    assert run("remind me later") is None  # nothing rings


def test_claude_tools() -> None:
    sched = Schedule(None, clock=Clock())
    assert {t["name"] for t in SCHEDULE_TOOLS} == {"set_reminder", "list_reminders", "cancel_reminder"}
    text, err = run_schedule_tool(
        sched, "set_reminder", {"kind": "reminder", "when": "20:00", "repeat": "daily", "text": "tablets"}
    )
    assert not err and json.loads(text)["set"]["repeat"] == "daily"
    text, err = run_schedule_tool(sched, "list_reminders", {})
    item_id = json.loads(text)["items"][0]["id"]
    assert run_schedule_tool(sched, "cancel_reminder", {"id": item_id})[1] is False and not sched.items
    assert run_schedule_tool(sched, "cancel_reminder", {"id": "nope"})[1] is True
    assert run_schedule_tool(sched, "set_reminder", {"kind": "reminder", "when": "soon"})[1] is True


def test_cards_and_chime() -> None:
    for width, height in ((377, 532), (568, 351)):
        img = rows_card.render(
            "Reminder",
            rows_card.GREEN,
            width,
            height,
            big="Take your tablets",
            sub="20:00",
            hint='Say "done"',
        )
        assert img.size == (width, height)
        rows = [("Timer", "9:41 left"), ("Take your tablets", "20:00 every day")]
        assert rows_card.render("Reminders", rows_card.GREEN, width, height, rows=rows).size == (
            width,
            height,
        )
    item: dict[str, Any] = {"kind": "reminder", "due": NOW.replace(hour=20).timestamp(), "repeat": "daily"}
    assert short_when(item, "en", NOW) == "20:00 every day"
    assert short_when({**item, "repeat": "none"}, "de", NOW) == "heute 20:00"
    pcm = chime()
    assert len(pcm) == int(1.4 * 16000) * 2 and max(abs(int.from_bytes(pcm[i : i + 2], "little", signed=True))
                                                    for i in range(0, len(pcm), 2)) < 32767  # fmt: skip
