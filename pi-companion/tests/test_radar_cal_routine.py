"""The guided radar calibration end to end: a sim head with a crooked radar, a sim person walking the line."""

from __future__ import annotations

import asyncio

import pytest

from companion.cli import CommandRunner, parse_command
from companion.radar.cal_routine import CARD_ID, MENU_CARD_ID, START_ACTION, RadarCalRoutine
from companion.radar.calibration import RadarCal


async def until(predicate, timeout: float = 5.0) -> None:
    async with asyncio.timeout(timeout):
        while not predicate():  # noqa: ASYNC110 - polling state owned by other tasks
            await asyncio.sleep(0.02)


def quick(server) -> RadarCalRoutine:
    return RadarCalRoutine(server, start_delay_s=0, still_s=0.3, find_timeout_s=3, walk_timeout_s=5)


@pytest.fixture
def crooked(fake):
    """The sim head's radar is flipped, turned 12° to the robot's left and sits left of the head;
    the person stands at the right-hand end (the robot's right) of a line 1 m in front of it."""
    fake.fake.scenario = "person"
    fake.fake.presence_hz = (20.0, 20.0)
    fake.fake.mounting = RadarCal(x_sign=-1, aim_deg=12.0, offset_x_mm=-150, offset_y_mm=40)
    fake.fake.person = (800, 1000)
    return fake.fake


async def walk_line(head, x_to: int, distance: int = 1000, seconds: float = 1.2) -> None:
    """Walk from where the person stands to x_to along the line, then stand still."""
    x_from = head.person[0]
    steps = 24
    for i in range(1, steps + 1):
        head.person = (round(x_from + (x_to - x_from) * i / steps), distance)
        await asyncio.sleep(seconds / steps)


async def run_walks(routine: RadarCalRoutine, head) -> None:
    await until(lambda: routine.status()["step"] == "walk1")
    await walk_line(head, -800)
    await until(lambda: routine.status()["step"] == "walk2")
    await walk_line(head, 800)
    await until(lambda: routine.status()["step"] == "review")


async def test_walks_from_the_console_recover_sign_and_aim(server, crooked):
    runner = CommandRunner(server, server.latency, radar_cal=quick(server))
    routine = runner.radar_cal
    spoken: list[str] = []

    async def say(text: str) -> None:
        spoken.append(text)

    routine.say = say
    await until(lambda: server.state.last_state.get("radar_cal") is not None)

    async def run(line: str) -> str:
        return await runner.run(parse_command(line))

    # The ruler values first: the walk keeps them.
    assert "saved" in await run("radar cal set x -15")
    assert "saved" in await run("radar cal set y 4")
    await until(lambda: (routine.current() or RadarCal()).offset_y_mm == 40)
    assert "1.0 m in front" in await run("radar cal start 100")
    assert "go to the start" in await run("radar cal go")
    await run_walks(routine, crooked)
    s = routine.status()
    assert s["error"] is None, s
    assert s["result"]["x_sign"] == -1
    assert s["result"]["aim_deg"] == pytest.approx(12.0, abs=1.5)
    assert (s["result"]["offset_x_mm"], s["result"]["offset_y_mm"]) == (-150, 40)
    assert "walks agree" in s["result_text"]
    assert len(s["path"]) > 10 and s["line"] is not None
    assert any("walk slowly" in t for t in spoken)  # the prompts are spoken

    assert "saved" in await run("radar cal save")
    assert crooked.radar_cal is not None and crooked.radar_cal.x_sign == -1
    # The head now reports body coordinates: the person at (600, 2000) shows up there.
    crooked.person = (600, 2000)
    await asyncio.sleep(0.2)
    t = server.state.radar.latest.list[0]
    assert (t.x_mm, t.y_mm) == (pytest.approx(600, abs=60), pytest.approx(2000, abs=60))
    assert "calibrated" in await run("radar cal")


async def test_walks_from_the_body_with_the_radar_plot(server, crooked, fake_body):
    routine = quick(server)
    server.on_card_action = routine.on_card_action
    body = fake_body.fake
    await until(lambda: server.state.last_state.get("radar_cal") is not None)

    await body.simulate_card_action(f"{START_ACTION}_100", card_id=MENU_CARD_ID)  # the body's own menu
    await until(lambda: body.card is not None and body.card.get("id") == CARD_ID)
    assert body.card["radar"] is True  # the live radar plot beside the card
    assert [a["id"] for a in body.card["actions"]] == ["go", "cancel"]
    assert routine.status()["distance_mm"] == 1000

    await body.simulate_card_action("go")
    await until(lambda: routine.status()["step"] == "walk1")
    await walk_line(crooked, -800)
    await until(lambda: body.radar_view is not None and len(body.radar_view.get("path", [])) > 5)
    await until(lambda: routine.status()["step"] == "walk2")
    await walk_line(crooked, 800)
    await until(lambda: routine.status()["step"] == "review")
    assert "line" in body.radar_view  # the fitted line is drawn too
    await until(lambda: [a["id"] for a in body.card["actions"]] == ["save", "retry", "cancel"])
    await body.simulate_card_action("save")
    await until(lambda: routine.status()["step"] == "done")
    assert crooked.radar_cal is not None
    assert crooked.radar_cal.aim_deg == pytest.approx(12.0, abs=1.5)
    await until(lambda: body.card is not None and body.card.get("card") == "text")


async def test_nobody_at_the_line_and_cancel_changes_nothing(server, fake):
    runner = CommandRunner(server, server.latency, radar_cal=quick(server))
    fake.fake.scenario = "empty"
    fake.fake.presence_hz = (20.0, 20.0)
    await until(lambda: server.state.last_state.get("radar_cal") is not None)
    await runner.run(parse_command("radar cal start"))
    await runner.run(parse_command("radar cal go"))
    await until(lambda: runner.radar_cal.status()["step"] == "review", timeout=6)
    s = runner.radar_cal.status()
    assert "didn't see you" in s["error"]
    assert [a["id"] for a in s["actions"]] == ["retry", "cancel"]
    assert "Put a straight line" in await runner.run(parse_command("radar cal retry"))
    assert "cancelled" in await runner.run(parse_command("radar cal cancel"))
    assert fake.fake.radar_cal is None
    assert "no radar calibration running" in await runner.run(parse_command("radar cal go"))


async def test_a_short_walk_is_refused(server, crooked):
    routine = quick(server)
    await until(lambda: server.state.last_state.get("radar_cal") is not None)
    await routine.start(1000)
    await routine.action("go")
    await until(lambda: routine.status()["step"] == "walk1")
    await walk_line(crooked, 500)  # only 30 cm, then stops
    await until(lambda: routine.status()["step"] == "review", timeout=8)
    assert "followed only" in routine.status()["error"]


def test_console_parsing():
    assert parse_command("radar cal").args == ("show",)
    assert parse_command("radar cal start 120").args == ("start", 120.0)
    assert parse_command("radar cal go").args == ("go",)
    assert parse_command("radar cal set sign -1").args == ("set", "sign", -1.0)
    for bad in (
        "radar",
        "radar cal start 20",
        "radar cal set sign 0",
        "radar cal set tilt 3",
        "radar cal go 1",
        "radar cal skip",
    ):
        with pytest.raises(ValueError):
            parse_command(bad)


async def test_typed_values_and_reset(server, fake):
    runner = CommandRunner(server, server.latency)
    assert "saved" in await runner.run(parse_command("radar cal set x -15"))
    assert fake.fake.radar_cal is not None and fake.fake.radar_cal.offset_x_mm == -150
    assert "saved" in await runner.run(parse_command("radar cal set sign -1"))
    assert fake.fake.radar_cal.x_sign == -1 and fake.fake.radar_cal.offset_x_mm == -150
    assert "reset" in await runner.run(parse_command("radar cal reset"))
    assert fake.fake.radar_cal is None


async def test_track_commands(server, fake):
    runner = CommandRunner(server, server.latency)

    async def run(line: str) -> str:
        return await runner.run(parse_command(line))

    await until(lambda: server.state.last_state.get("attention") is not None)
    assert "follow people: off" in await run("track")
    assert "follow people on" in await run("track on")
    assert fake.fake.track_enabled is True
    await until(lambda: server.state.last_state["attention"]["enabled"] is True)
    assert "follow people: on" in await run("track")
    assert "faces -35 cm" in await run("track faces below")
    assert fake.fake.face_rise_mm == -350
    assert "faces +20 cm" in await run("track faces 20")
    assert fake.fake.face_rise_mm == 200
    assert "follow people off" in await run("track off")
    assert fake.fake.track_enabled is False
    for bad in ("track maybe", "track faces sideways", "track faces 500", "track on now"):
        with pytest.raises(ValueError):
            parse_command(bad)


def test_size_commands_parse():
    assert parse_command("face size 95").args == ("size", 95.0)
    assert parse_command("face width 90").args == ("width", 90.0)
    assert parse_command("face height 85").args == ("height", 85.0)
    assert parse_command("body scale 105").args == ("scale", 105.0)
    for bad in ("face size 40", "face size big", "body scale 150", "body scale"):
        with pytest.raises(ValueError):
            parse_command(bad)


async def test_sizes_are_remembered_per_body_figure(server, fake, fake_body, tmp_path):
    from companion.looks_memory import LooksMemory

    path = tmp_path / "looks.json"
    runner = CommandRunner(server, server.latency, looks=LooksMemory(path))

    async def run(line: str) -> str:
        return await runner.run(parse_command(line))

    await until(lambda: server.body.last_body_state.get("figure") is not None)
    # Robot: a smaller face and body.
    await run("body figure robot")
    assert "face size remembered for the robot body" in await run("face size 88")
    assert "face height remembered for the robot body" in await run("face height 80")
    assert "body size 90 % remembered for the robot body" in await run("body scale 90")
    # A person: other sizes.
    await run("body figure feminine")
    assert "remembered for the feminine body" in await run("face width 97")
    # Back to the robot: its sizes come back on both devices.
    text = await run("body figure robot")
    assert "remembered sizes for the robot body: body 90 %, face 88 % wide, 80 % high" in text
    assert fake.fake.last_face == {"width": 88, "height": 80}
    assert fake_body.fake.look.get("scale") == 90
    # A face reset keeps the remembered size for the current body.
    assert "face size 88 % wide, 80 % high kept for the robot body" in await run("face reset")
    assert fake.fake.last_face == {"width": 88, "height": 80}
    # And it survives a restart of the companion.
    again = LooksMemory(path)
    assert again.sizes("robot") == {"face_width": 88, "face_height": 80, "body_scale": 90}
    assert again.sizes("feminine") == {"face_width": 97}
    # A file from before width and height: one size becomes both.
    path.write_text('{"sizes": {"robot": {"face_size": 91}}}')
    assert LooksMemory(path).sizes("robot") == {"face_width": 91, "face_height": 91}


async def test_a_pause_in_the_middle_is_not_the_start(server, crooked):
    """On the unit the person stopped in the middle of the line after tapping Start: that must not
    count as the start of the first walk (it flipped left and right)."""
    routine = quick(server)
    await until(lambda: server.state.last_state.get("radar_cal") is not None)
    crooked.person = (-150, 700)  # straight in front of the radar (the sim's radar sits 15 cm left)
    await routine.start(700)
    await routine.action("go")
    await asyncio.sleep(1.0)  # well past the still time
    assert routine.status()["step"] == "find"
    crooked.person = (700, 700)  # now at the end of the line
    await until(lambda: routine.status()["step"] == "walk1")
