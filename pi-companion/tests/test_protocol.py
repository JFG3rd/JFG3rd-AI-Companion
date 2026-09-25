import json

import pytest

from companion.stackchan.protocol import (
    MAX_MESSAGE_BYTES,
    PROTOCOL_VERSION,
    Encoder,
    MsgType,
    Presence,
    ProtocolError,
    Role,
    decode,
    display_text_fields,
    emotion_fields,
    head_fields,
    look_fields,
    negotiate,
    role_from_hello,
)


def test_envelope_fields_and_sequence():
    enc = Encoder()
    first = json.loads(enc.encode(MsgType.AUTO))
    second = json.loads(enc.encode(MsgType.AUTO, request_id="pi-1"))
    assert first["v"] == PROTOCOL_VERSION
    assert first["type"] == "auto"
    assert second["seq"] == first["seq"] + 1
    assert second["request_id"] == "pi-1"
    assert "request_id" not in first  # None fields are omitted
    assert isinstance(first["t_ms"], int)


def test_decode_keeps_unknown_fields():
    msg = decode('{"v":1,"type":"presence","future":{"x":1}}')
    assert msg["future"] == {"x": 1}


@pytest.mark.parametrize("raw", ["{nope", "[1,2]", '"text"', '{"v":1}', '{"type":3}', b"\xff\xfe"])
def test_decode_rejects_malformed(raw):
    with pytest.raises(ProtocolError):
        decode(raw)


def test_decode_unknown_type_is_fine():
    assert decode('{"v":9,"type":"teleport"}')["type"] == "teleport"


def test_look_fields_clamp_and_validate():
    assert look_fields(-3, 0.25) == {"x": -1.0, "y": 0.25}
    with pytest.raises(ValueError):
        look_fields(float("nan"), 0)


def test_head_fields():
    assert head_fields(15, 8) == {"yaw_deg": 15.0, "pitch_deg": 8.0, "speed": 0.5}
    assert head_fields(15, 8, 7)["speed"] == 1.0
    with pytest.raises(ValueError):
        head_fields(float("inf"), 0)


def test_negotiate():
    assert negotiate(1, 1) == 1
    assert negotiate(1, 5) == 1
    assert negotiate(2, 3) is None


def test_presence_from_msg():
    p = Presence.from_msg(
        {
            "type": "presence",
            "targets": 2,
            "active_target": 2,
            "provisional": True,
            "list": [
                {"id": 0, "x_mm": 1200, "y_mm": 3100, "speed_cm_s": 0, "res_mm": 360},
                {"id": 2, "x_mm": -420, "y_mm": 1830, "speed_cm_s": 4, "res_mm": 360},
                "junk",
            ],
        }
    )
    assert p.targets == 2
    assert p.active is not None and p.active.x_mm == -420
    assert len(p.list) == 2
    assert Presence.from_msg({"type": "presence"}).active is None


def test_role_from_hello():
    assert role_from_hello({"type": "hello"}) is Role.HEAD  # StackChan firmware without roles
    assert role_from_hello({"type": "hello", "role": "body"}) is Role.BODY
    with pytest.raises(ProtocolError):
        role_from_hello({"type": "hello", "role": "tail"})


def test_emotion_fields():
    assert emotion_fields("HAPPY") == {"name": "happy", "intensity": 0.7}
    assert emotion_fields("sad", 3, valence=-2, arousal=0.25) == {
        "name": "sad",
        "intensity": 1.0,
        "valence": -1.0,
        "arousal": 0.25,
    }
    with pytest.raises(ValueError):
        emotion_fields("furious")
    with pytest.raises(ValueError):
        emotion_fields("happy", float("nan"))


def test_display_text_fields_limits():
    fields = display_text_fields("hello", title="Hi", ttl_s=30, card_id="c1")
    assert fields == {"card": "text", "id": "c1", "title": "Hi", "text": "hello", "ttl_s": 30}
    assert display_text_fields("ä" * 240)["text"]  # 480 bytes: exactly at the limit
    with pytest.raises(ValueError, match="480 bytes"):
        display_text_fields("ä" * 241)
    with pytest.raises(ValueError):
        display_text_fields("x", title="t" * 49)
    with pytest.raises(ValueError):
        display_text_fields("x", ttl_s=-1)
    with pytest.raises(ValueError):
        display_text_fields("x", card_id="c" * 24)


def test_encoder_refuses_messages_the_firmware_would_drop():
    enc = Encoder()
    assert len(
        enc.encode(MsgType.DISPLAY_SHOW, **display_text_fields("x" * 480, title="t" * 48)).encode()
    ) < (MAX_MESSAGE_BYTES)
    with pytest.raises(ProtocolError, match="exceeds"):
        enc.encode(MsgType.DISPLAY_SHOW, text="x" * MAX_MESSAGE_BYTES)
