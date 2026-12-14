"""The combined screenshot (screenshot.py): raw screens decoded, the head above the body's neck."""

import io
import struct
from datetime import datetime

import pytest
from PIL import Image

from companion.screenshot import CAPTION_H, GAP, MARGIN, ScreenError, compose, decode, head_scale


def raw(w, h, fmt, rot, pixel565, head_x=0):
    """A device's answer: every pixel the same RGB565 value."""
    order = ">H" if fmt == 0 else "<H"
    return struct.pack("<4sHHBBH", b"JFGS", w, h, fmt, rot, head_x) + struct.pack(order, pixel565) * (w * h)


def test_decode_both_byte_orders():
    for fmt in (0, 1):  # the head's sprite is big-endian, the body's frame buffer little-endian
        assert decode(raw(4, 3, fmt, 0, 0xF800)).getpixel((0, 0)) == (255, 0, 0)
        assert decode(raw(4, 3, fmt, 0, 0x07E0)).getpixel((1, 1)) == (0, 255, 0)
        assert decode(raw(4, 3, fmt, 0, 0x001F)).getpixel((3, 2)) == (0, 0, 255)


def test_decode_turns_upright():
    img = decode(raw(6, 4, 1, 1, 0xFFFF))
    assert img.size == (4, 6)


@pytest.mark.parametrize(
    "bad",
    [
        b"",
        b"JFGX" + bytes(8),
        raw(4, 3, 2, 0, 0),  # no such format
        raw(4, 3, 1, 4, 0),  # no such rotation
        raw(4, 3, 1, 0, 0)[:-2],  # a pixel short
        struct.pack("<4sHHBBH", b"JFGS", 4096, 2, 1, 0, 0),  # too large
    ],
)
def test_decode_refuses(bad):
    with pytest.raises(ScreenError):
        decode(bad)


def test_head_at_real_size():
    # The head's 2.0" screen is 40.8 mm wide; the body's 7" one has 6.68 px per mm.
    assert round(320 * head_scale()) == 273


def test_compose_head_above_the_neck():
    head = decode(raw(320, 240, 0, 0, 0xF800))
    body = decode(raw(1024, 600, 1, 0, 0x001F, head_x=300))
    assert body.info["head_x"] == 300
    img = Image.open(io.BytesIO(compose(head, body, datetime(2026, 12, 13, 19, 30))))
    assert img.format == "PNG"
    hw, hh = round(320 * head_scale()), round(240 * head_scale())
    assert img.size == (MARGIN * 2 + 1024, CAPTION_H + hh + GAP + 600 + MARGIN)
    # The head's middle above the neck (x 300 on the body), the body below it.
    assert img.getpixel((MARGIN + 300, CAPTION_H + hh // 2)) == (255, 0, 0)
    assert img.getpixel((MARGIN + 300 - hw // 2 - 3, CAPTION_H + hh // 2)) != (255, 0, 0)
    assert img.getpixel((MARGIN + 300, CAPTION_H + hh + GAP + 10)) == (0, 0, 255)


def test_compose_neck_at_the_edge_and_gaps():
    head = decode(raw(320, 240, 0, 0, 0xF800))
    body = decode(raw(1024, 600, 1, 0, 0x001F, head_x=40))  # the head sticks out on the left
    img = Image.open(io.BytesIO(compose(head, body, datetime(2026, 12, 13))))
    hh = round(240 * head_scale())
    assert img.getpixel((MARGIN + 5, CAPTION_H + hh // 2)) == (255, 0, 0)
    assert img.getpixel((img.width - MARGIN - 5, img.height - MARGIN - 5)) == (0, 0, 255)
    # A device that did not answer: a grey box with the reason, the other one still shown.
    img = Image.open(io.BytesIO(compose("not connected", body, datetime(2026, 12, 13))))
    assert img.getpixel((img.width - MARGIN - 5, img.height - MARGIN - 5)) == (0, 0, 255)
    img = Image.open(io.BytesIO(compose(head, "did not answer", datetime(2026, 12, 13))))
    assert img.getpixel((MARGIN + 5, CAPTION_H + hh // 2)) == (255, 0, 0)
