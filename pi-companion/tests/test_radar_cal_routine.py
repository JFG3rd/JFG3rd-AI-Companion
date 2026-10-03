"""The guided radar calibration end to end: sim head with a crooked radar, sim body taps the buttons."""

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


@pytest.fixture
def crooked(fake):
    """The sim head's radar is flipped, turned 12° to the robot's left and sits left of the head."""
    fake.fake.scenario = "person"
    fake.fake.presence_hz = (20.0, 20.0)
    fake.fake.mounting = RadarCal(x_sign=-1, aim_deg=12.0, offset_x_mm=-150, offset_y_mm=40)
    fake.fake.person = (0, 1500)
    return fake.fake


async def measure(routine: RadarCalRoutine, head, spot: tuple[int, int], via) -> None:
    head.person = spot
    await asyncio.sleep(0.15)  # let a presence with the new spot arrive
    await via("next")
    await until(lambda: not routine.status()["busy"])


async def test_routine_from_the_console_recovers_the_mounting(server, crooked):
    runner = CommandRunner(
        server, server.latency, radar_cal=RadarCalRoutine(server, capture_s=0.6, settle_s=0)
    )
    routine = runner.radar_cal
    await until(lambda: server.state.last_state.get("radar_cal") is not None)

    async def run(line: str) -> str:
        return await runner.run(parse_command(line))

    text = await run("radar cal start 150")
    assert "1.5 m" in text
    for spot in ((0, 1500), (1000, 1500), (-1000, 1500)):
        await measure(routine, crooked, spot, lambda a: run(f"radar cal {a}"))
    s = routine.status()
    assert s["step"] == "review", s
    assert s["result"]["x_sign"] == -1
    assert s["result"]["aim_deg"] == pytest.approx(12.0, abs=0.3)
    assert s["result"]["offset_x_mm"] == pytest.approx(-150, abs=5)
    assert s["result"]["offset_y_mm"] == pytest.approx(40, abs=5)

    assert "saved" in await run("radar cal save")
    assert crooked.radar_cal is not None and crooked.radar_cal.x_sign == -1
    # the head now reports body coordinates: the person at (600, 2000) shows up there
    crooked.person = (600, 2000)
    await until(lambda: server.state.radar.latest and server.state.radar.latest.calibrated)
    await asyncio.sleep(0.15)
    t = server.state.radar.latest.list[0]
    assert (t.x_mm, t.y_mm) == (pytest.approx(600, abs=6), pytest.approx(2000, abs=6))
    assert "calibrated" in await run("radar cal")


async def test_routine_from_the_body_prompts_and_taps(server, crooked, fake_body):
    routine = RadarCalRoutine(server, capture_s=0.6, settle_s=0)
    server.on_card_action = routine.on_card_action
    body = fake_body.fake
    await until(lambda: server.state.last_state.get("radar_cal") is not None)

    await body.simulate_card_action(START_ACTION, card_id=MENU_CARD_ID)  # the body's own menu
    await until(lambda: body.card is not None and body.card.get("card") == "prompt")
    assert body.card["id"] == CARD_ID
    assert [a["id"] for a in body.card["actions"]] == ["next", "cancel"]

    async def tap(action: str) -> None:
        before = routine.status()["step"]
        await body.simulate_card_action(action)
        await until(lambda: routine.status()["busy"] or routine.status()["step"] != before)

    for spot in ((0, 1500), (1000, 1500)):
        await measure(routine, crooked, spot, tap)
    await body.simulate_card_action("skip")  # no room on the left
    await until(lambda: routine.status()["step"] == "review")
    await until(lambda: [a["id"] for a in body.card["actions"]] == ["save", "retry", "cancel"])
    await body.simulate_card_action("save")
    await until(lambda: routine.status()["step"] == "done")
    assert crooked.radar_cal is not None
    assert crooked.radar_cal.aim_deg == pytest.approx(12.0, abs=0.3)
    await until(lambda: body.card is not None and body.card.get("card") == "text")


async def test_routine_refuses_two_people_and_cancel_changes_nothing(server, fake):
    runner = CommandRunner(
        server, server.latency, radar_cal=RadarCalRoutine(server, capture_s=0.6, settle_s=0)
    )
    fake.fake.scenario = "walk"
    fake.fake.presence_hz = (20.0, 20.0)
    await until(lambda: server.state.last_state.get("radar_cal") is not None)
    fake.fake.targets = lambda t=None: [  # two people
        {"id": 0, "x_mm": -400, "y_mm": 920, "speed_cm_s": 0, "res_mm": 360},  # both about 1 m away:
        {"id": 1, "x_mm": 450, "y_mm": 900, "speed_cm_s": 0, "res_mm": 360},  # really ambiguous
    ]
    await runner.run(parse_command("radar cal start"))
    await runner.run(parse_command("radar cal next"))
    await until(lambda: not runner.radar_cal.status()["busy"])
    s = runner.radar_cal.status()
    assert "two people" in s["error"]
    assert [a["id"] for a in s["actions"]] == ["retry", "cancel"]
    assert "cancelled" in await runner.run(parse_command("radar cal cancel"))
    assert fake.fake.radar_cal is None
    assert "no radar calibration running" in await runner.run(parse_command("radar cal next"))


async def test_body_menu_picks_the_distance(server, crooked, fake_body):
    routine = RadarCalRoutine(server, capture_s=0.6, settle_s=0)
    server.on_card_action = routine.on_card_action
    await until(lambda: server.state.last_state.get("radar_cal") is not None)
    await fake_body.fake.simulate_card_action(f"{START_ACTION}_100", card_id=MENU_CARD_ID)
    await until(lambda: routine.status()["step"] == "front")
    assert routine.status()["distance_mm"] == 1000
    assert "1.0 m away" in routine.status()["text"]
    # a 1 m calibration with 70 cm side steps recovers the mounting too
    for spot in ((0, 1000), (700, 1000), (-700, 1000)):
        await measure(routine, crooked, spot, routine.action)
    assert routine.status()["result"]["aim_deg"] == pytest.approx(12.0, abs=0.3)


def test_side_step_scales_with_distance():
    from companion.radar.cal_routine import side_step_mm

    assert side_step_mm(1000) == 700
    assert side_step_mm(1500) == 1000
    assert side_step_mm(3000) == 1000


def test_console_parsing():
    assert parse_command("radar cal").args == ("show",)
    assert parse_command("radar cal start 120").args == ("start", 120.0)
    assert parse_command("radar cal set sign -1").args == ("set", "sign", -1.0)
    for bad in (
        "radar",
        "radar cal start 20",
        "radar cal set sign 0",
        "radar cal set tilt 3",
        "radar cal next 1",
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


async def test_countdown_before_measuring(server, crooked):
    routine = RadarCalRoutine(server, capture_s=0.6, settle_s=2)
    await until(lambda: server.state.last_state.get("radar_cal") is not None)
    await routine.start(1500)
    await routine.action("next")
    s = routine.status()
    assert s["busy"] and "Measuring in 2 s" in s["text"]
    await until(lambda: "Measuring in 1 s" in routine.status()["text"])
    await until(lambda: routine.status()["step"] == "right", timeout=6)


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
