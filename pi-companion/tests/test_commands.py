"""Voice commands: strict matching, and what each one does."""

from __future__ import annotations

from typing import Any

from companion.audio.commands import CommandContext, Match, match_command, run_command


def test_only_a_whole_short_utterance_is_a_command() -> None:
    assert match_command("Stop!") == Match("stop")
    assert match_command("Hey robot, please stop.") == Match("stop")
    assert match_command("Bitte lauter.") == Match("louder")
    assert match_command("Folge mir!") == Match("follow_on")
    # "Tracking" words too (2026-12-07: "stop tracking me" had gone to Claude).
    for said in ("Stop tracking me.", "Please stop tracking", "Tracking off", "Hör auf, mich zu verfolgen!"):
        assert match_command(said) == Match("follow_off"), said
    for said in ("Start tracking", "Track me!", "Tracking an"):
        assert match_command(said) == Match("follow_on"), said
    for said in ("Hold still!", "Please stop moving", "Beweg dich nicht"):
        assert match_command(said) == Match("still_on"), said
    for said in ("You can move again.", "Du darfst dich wieder bewegen"):
        assert match_command(said) == Match("still_off"), said
    assert match_command("Privacy on.") == Match("privacy")
    assert match_command("Save.") == Match("cal_save") and match_command("Safe.") == Match("cal_save")
    assert match_command("Noch einmal.") == Match("cal_retry")
    assert match_command("Calibrate the radar at 70 centimeters.") == Match("cal_start", 700.0)
    assert match_command("Radar kalibrieren bei 1,5 Meter") == Match("cal_start", 1500.0)
    # Ordinary talk is no command, even with a command word in it.
    assert match_command("Don't stop the music, I like it.") is None
    assert match_command("We should save money this year.") is None
    assert match_command("Start at 70 cm") is None
    assert match_command("") is None


class FakeCal:
    def __init__(self, actions: list[str]) -> None:
        self.active = bool(actions)
        self.actions = actions
        self.done: list[str] = []
        self.started: list[Any] = []

    def status(self) -> dict[str, Any]:
        return {"actions": [{"id": a, "label": a} for a in self.actions]}

    async def action(self, name: str) -> str:
        self.done.append(name)
        return name

    async def start(self, distance_mm: Any = None) -> str:
        self.started.append(distance_mm)
        self.active = True
        return "started"


async def test_commands_act_and_answer() -> None:
    lines: list[str] = []
    stopped: list[bool] = []
    privacy: list[bool] = []

    async def run(line: str) -> str:
        lines.append(line)
        return "ok: done"

    async def stop() -> None:
        stopped.append(True)

    async def priv() -> None:
        privacy.append(True)

    ctx = CommandContext(
        radar_cal=FakeCal([]), stop_speaking=stop, run=run, privacy_on=priv, volume=lambda: 60
    )
    assert await run_command(Match("stop"), "en", ctx) == "" and stopped == [True]
    assert (await run_command(Match("privacy"), "de", ctx)).startswith("Privatsphäre an") and privacy == [
        True
    ]
    assert await run_command(Match("follow_on"), "en", ctx) == "I'll follow you."
    assert lines[-2:] == ["track on", "auto"]
    assert await run_command(Match("follow_off"), "en", ctx) == "I'll stop following."

    async def offline(line: str) -> str:
        return "the head is not connected"

    said = await run_command(Match("follow_off"), "en", CommandContext(run=offline))
    assert "not connected" in said  # never "I'll stop" when nothing changed
    await run_command(Match("louder"), "en", ctx)
    assert lines[-1] == "volume 75"
    await run_command(Match("quieter"), "en", CommandContext(run=run, volume=lambda: 15))
    assert lines[-1] == "volume 10"  # never silent
    assert "calibrate the radar" in await run_command(Match("help"), "en", ctx)
    # "start" with no calibration running is ordinary talk
    assert await run_command(Match("cal_go"), "en", ctx) is None


async def test_calibration_answers_only_what_it_asks() -> None:
    cal = FakeCal(["save", "retry", "cancel"])
    ctx = CommandContext(radar_cal=cal)
    assert await run_command(Match("cal_go"), "en", ctx) is None  # "start" is not a choice now
    assert await run_command(Match("cal_save"), "en", ctx) == ""
    assert cal.done == ["save"]
    idle = FakeCal([])
    assert await run_command(Match("cal_start", 700.0), "en", CommandContext(radar_cal=idle)) == ""
    assert idle.started == [700.0]
