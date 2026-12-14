"""The JSON Schemas in shared/protocol are the contract between firmware and Pi.

Every example, every Pi-generated command and every message the simulated
StackChan sends must validate against the schema for its type.
"""

import json

import pytest
from jsonschema import Draft202012Validator
from referencing import Registry, Resource

from companion.stackchan.protocol import (
    Encoder,
    MsgType,
    Role,
    body_style_fields,
    cost_fields,
    display_text_fields,
    emotion_fields,
    face_style_fields,
    gesture_fields,
    head_fields,
    look_fields,
    prompt_card_fields,
    radar_cal_fields,
    track_fields,
)
from conftest import EXAMPLE_DIR, SCHEMA_DIR

SCHEMAS = {
    p.name.removesuffix(".schema.json"): json.loads(p.read_text()) for p in SCHEMA_DIR.glob("*.schema.json")
}
REGISTRY = Registry().with_resources(
    (schema["$id"], Resource.from_contents(schema)) for schema in SCHEMAS.values()
)


def validate(msg: dict) -> None:
    schema = SCHEMAS.get(msg["type"])
    assert schema is not None, f"no schema for message type {msg['type']!r}"
    Draft202012Validator(schema, registry=REGISTRY).validate(msg)


def test_schemas_are_valid():
    for schema in SCHEMAS.values():
        Draft202012Validator.check_schema(schema)


@pytest.mark.parametrize("path", sorted(EXAMPLE_DIR.glob("*.json")), ids=lambda p: p.stem)
def test_examples_validate(path):
    validate(json.loads(path.read_text()))


def test_pi_commands_validate():
    enc = Encoder()
    for text in (
        enc.encode(MsgType.LOOK, request_id="pi-1", **look_fields(-0.35, 0.1)),
        enc.encode(MsgType.HEAD, request_id="pi-2", **head_fields(15, 8, 0.5)),
        enc.encode(MsgType.AUTO),
        enc.encode(MsgType.SELFTEST, request_id="pi-3"),
        enc.encode(MsgType.GET_DIAG, request_id="pi-4"),
        enc.encode(MsgType.PING, request_id="pi-5"),
        enc.encode(MsgType.PONG, request_id="sc-1", echo_t_ms=1234),
        enc.encode(MsgType.HELLO_ACK, accepted=True, proto=1, server="pi-companion", server_version="0.1.0"),
        enc.encode(MsgType.HELLO_ACK, accepted=True, proto=1, role="body", server="pi-companion"),
        enc.encode(MsgType.EMOTION, **emotion_fields("happy", 0.8, valence=0.6, arousal=0.4)),
        enc.encode(MsgType.EMOTION, **emotion_fields("angry", 0.9)),
        enc.encode(MsgType.GESTURE, request_id="pi-9", **gesture_fields("tantrum", 1.0)),
        enc.encode(MsgType.FACE_STYLE, request_id="pi-10", **face_style_fields(face="#F2C9A0", nose="none")),
        enc.encode(MsgType.FACE_STYLE, request_id="pi-11", **face_style_fields(reset=True)),
        enc.encode(MsgType.FACE_STYLE, request_id="pi-12", **face_style_fields(lashes=True, lips="#D0506A")),
        enc.encode(
            MsgType.BODY_STYLE, request_id="pi-13", **body_style_fields(figure="feminine", outfit="skirt")
        ),
        enc.encode(MsgType.DISPLAY_SHOW, request_id="pi-6", **display_text_fields("hi", "Title", 30, "c1")),
        enc.encode(MsgType.DISPLAY_SHOW, request_id="pi-7", **display_text_fields("ä" * 240)),
        enc.encode(MsgType.DISPLAY_CLEAR, request_id="pi-8", id="c1"),
        enc.encode(
            MsgType.DISPLAY_SHOW,
            request_id="pi-14",
            **prompt_card_fields(
                "radar-cal", "Stand in front", [("next", "Ready"), ("cancel", "Cancel")], "Radar"
            ),
        ),
        enc.encode(MsgType.RADAR_CAL, request_id="pi-15", **radar_cal_fields(x_sign=-1, aim_deg=12.34)),
        enc.encode(MsgType.RADAR_CAL, request_id="pi-16", **radar_cal_fields(reset=True)),
        enc.encode(MsgType.CARD_ACTION, card_id="body-menu", action="radar_cal_start"),
        enc.encode(MsgType.TRACK, request_id="pi-17", **track_fields(enabled=True, face_rise_mm=-350.4)),
        enc.encode(MsgType.TRACK, request_id="pi-18", **track_fields(enabled=False)),
        enc.encode(MsgType.COST, **cost_fields("$18.40", "near")),
        enc.encode(MsgType.COST, **cost_fields("")),
        enc.encode(MsgType.FACE_STYLE, request_id="pi-19", **face_style_fields(size=95)),
        enc.encode(MsgType.BODY_STYLE, request_id="pi-20", **body_style_fields(scale=95)),
        enc.encode(
            MsgType.DISPLAY_SHOW,
            radar=True,
            **prompt_card_fields("radar-cal", "Walk", [("go", "Start"), ("cancel", "Cancel")], "Radar"),
        ),
        enc.encode(MsgType.RADAR_VIEW, path=[[-650, 1010], [90, 1002]], you=[90, 1002]),
        enc.encode(MsgType.RADAR_VIEW, line=[[-700, 1012], [690, 991]]),
        enc.encode(MsgType.RADAR_VIEW),
    ):
        validate(json.loads(text))


def test_schema_rejects_out_of_range_look():
    with pytest.raises(Exception):  # noqa: B017 - any validation error
        validate({"v": 1, "type": "look", "seq": 1, "t_ms": 0, "x": 2.0, "y": 0})


async def test_simulator_traffic_validates(server, fake):
    """Everything the fake StackChan sends during a short session matches the schemas."""
    import asyncio

    sent: list[str] = []
    original = fake.fake._ws.send

    async def capture(text):
        sent.append(text)
        await original(text)

    fake.fake._ws.send = capture
    await asyncio.sleep(1.2)
    await server.request(MsgType.LOOK, **look_fields(0.2, 0.1))
    await server.request(MsgType.GET_DIAG)
    kinds = set()
    for text in sent:
        msg = json.loads(text)
        kinds.add(msg["type"])
        validate(msg)
    assert {"presence", "state", "diag", "ack"} <= kinds


def test_schema_rejects_unknown_emotion_and_role():
    with pytest.raises(Exception):  # noqa: B017 - any validation error
        validate({"v": 1, "type": "emotion", "seq": 1, "t_ms": 0, "name": "furious"})
    with pytest.raises(Exception):  # noqa: B017
        validate(
            {
                "v": 1,
                "type": "hello",
                "seq": 1,
                "t_ms": 0,
                "device_id": "x",
                "fw": "1",
                "proto_min": 1,
                "proto_max": 1,
                "role": "tail",
            }
        )


async def test_body_simulator_traffic_validates(server, fake_body):
    """Everything the fake body sends (telemetry, acks, keys, touch, privacy) matches the schemas."""
    import asyncio

    sent: list[str] = []
    original = fake_body.fake._ws.send

    async def capture(text):
        sent.append(text)
        await original(text)

    fake_body.fake._ws.send = capture
    await fake_body.fake.simulate_touch("heart")
    await fake_body.fake.simulate_button("privacy")
    await server.request(MsgType.DISPLAY_SHOW, to=Role.BODY, **display_text_fields("hello", ttl_s=5))
    await server.request(MsgType.DISPLAY_CLEAR, to=Role.BODY)
    await asyncio.sleep(0.5)
    kinds = set()
    for text in sent:
        msg = json.loads(text)
        kinds.add(msg["type"])
        validate(msg)
    assert {"body_state", "touch", "button", "privacy", "ack"} <= kinds


def test_status_bar_fields_validate():
    from companion.stackchan.protocol import STATUS_LAYOUTS, status_bar_fields

    enc = Encoder()
    for layout in STATUS_LAYOUTS:
        validate(
            json.loads(enc.encode(MsgType.STATUS_BAR, request_id="pi-40", **status_bar_fields(layout=layout)))
        )
    validate(json.loads(enc.encode(MsgType.STATUS_BAR, **status_bar_fields(tz="CET-1CEST,M3.5.0,M10.5.0/3"))))
    for bad in ({"layout": "huge"}, {"tz": "x; rm -rf"}, {}):
        with pytest.raises(ValueError):
            status_bar_fields(**bad)


def test_body_shift_validates():
    from companion.cli import parse_command
    from companion.stackchan.protocol import body_style_fields

    enc = Encoder()
    validate(json.loads(enc.encode(MsgType.BODY_STYLE, request_id="pi-41", **body_style_fields(shift=26))))
    with pytest.raises(ValueError):
        body_style_fields(shift=41)
    cmd = parse_command("body shift 30")
    assert cmd and cmd.args == ("shift", 30.0)


def test_body_shape_validates():
    """The proportion sliders (2026-12-12): each field in its own range, in body_style and body_state."""
    from companion.cli import CommandError, parse_command
    from companion.stackchan.protocol import BODY_SHAPE, body_style_fields

    enc = Encoder()
    for name, (lo, hi) in BODY_SHAPE.items():
        for pct in (lo, 100, hi):
            validate(json.loads(enc.encode(MsgType.BODY_STYLE, **body_style_fields(**{name: pct}))))
        for bad in (lo - 1, hi + 1):
            with pytest.raises(ValueError):
                body_style_fields(**{name: bad})
            with pytest.raises(CommandError):
                parse_command(f"body {name} {bad}")
        cmd = parse_command(f"body {name} {hi}")
        assert cmd and cmd.args == (name, float(hi))
    validate(
        json.loads(
            enc.encode(
                MsgType.BODY_STATE,
                screen="body",
                emotion="neutral",
                privacy=False,
                fps=30,
                free_heap=1,
                free_psram=1,
                uptime_ms=1,
                **dict.fromkeys(BODY_SHAPE, 100),
            )
        )
    )


def test_nose_size_validates():
    """The nose-size slider (2026-12-12): 50..250 % in face_style, from the console in two spellings."""
    from companion.cli import CommandError, parse_command
    from companion.stackchan.protocol import NOSE_SIZE, face_style_fields

    enc = Encoder()
    lo, hi = NOSE_SIZE
    for pct in (lo, 100, hi):
        validate(json.loads(enc.encode(MsgType.FACE_STYLE, **face_style_fields(nose_size=pct))))
    for bad in (lo - 1, hi + 1):
        with pytest.raises(ValueError):
            face_style_fields(nose_size=bad)
        with pytest.raises(CommandError):
            parse_command(f"face nose-size {bad}")
    for line in ("face nose-size 180", "face nose 180"):
        cmd = parse_command(line)
        assert cmd and cmd.args == ("nose_size", 180)
    cmd = parse_command("face nose natural")
    assert cmd and cmd.args == ("nose", "natural")


def test_body_shirt_and_heart_validate():
    """The shirt and the heartbeat switch (2026-12-14), in body_style; heart reported in body_state."""
    from companion.cli import CommandError, parse_command
    from companion.stackchan.protocol import BODY_CHOICES, body_style_fields

    enc = Encoder()
    for shirt in BODY_CHOICES["shirt"]:
        validate(json.loads(enc.encode(MsgType.BODY_STYLE, **body_style_fields(shirt=shirt))))
    validate(json.loads(enc.encode(MsgType.BODY_STYLE, **body_style_fields(heart=False))))
    with pytest.raises(ValueError):
        body_style_fields(shirt="vest")
    with pytest.raises(ValueError):
        body_style_fields(heart="off")
    assert parse_command("body shirt tie").args == ("shirt", "tie")
    assert parse_command("body heart off").args == ("heart", "off")
    for bad in ("body shirt vest", "body heart maybe", "body heart"):
        with pytest.raises(CommandError):
            parse_command(bad)
