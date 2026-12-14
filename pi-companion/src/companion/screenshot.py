"""A combined screenshot of the head and the body (user, 2026-12-12: "takes screenshots from head and body at
the same time and makes a combined image of both, to be downloaded via web").

Each device answers ``GET /api/screen.raw`` (behind the camera key, like its camera) with its screen as it
is: a 12-byte header, then the pixels in RGB565:

    b"JFGS", width (u16 LE), height (u16 LE), format (u8: 0 = RGB565 big-endian, 1 = little-endian),
    rotation (u8: quarter turns clockwise to show it upright),
    head x (u16 LE: on the body, the x in the upright picture where the head sits above the top edge, the
    neck's middle; 0 = none)

The head composes its 320 x 240 picture from the face it draws; the body copies its 1024 x 600 frame buffer.
Both are asked at once. As on the robot, the head's screen sits above the body's neck, at the two screens'
real sizes (user, 2026-12-14): the head's 2.0" panel is 40.8 mm wide, the body's 7" one has 6.68 px per mm,
so the head is drawn at 0.85 of its pixels. A device that does not answer gets a grey box saying why. The
panel serves it at ``/screenshot.png``.
"""

from __future__ import annotations

import asyncio
import io
import logging
import struct
from datetime import datetime
from typing import Any

from PIL import Image, ImageDraw

from companion.cards.weather import font
from companion.stackchan import device_web

log = logging.getLogger(__name__)

MAGIC = b"JFGS"
HEADER = struct.Struct("<4sHHBBH")
MAX_SIDE = 2048  # no screen of ours is larger: anything bigger is refused
TIMEOUT_S = 20.0  # the body's 1.2 MB through TLS takes a few seconds
BODY_PX_PER_MM = 6.68  # the body's 7" 1024 x 600 panel (BodyLayout.h kPxPerMm)
HEAD_WIDTH_MM = 40.8  # the head's 2.0" 320 x 240 panel (CoreS3), active area 40.8 x 30.6 mm
HEAD_SIZE = (320, 240)
BODY_SIZE = (1024, 600)
GAP = 6  # between the head's screen and the top of the body's
MARGIN = 24
CAPTION_H = 44
BACK = (18, 22, 28)
INK = (230, 233, 238)
DIM = (140, 148, 160)


class ScreenError(Exception):
    pass


def decode(raw: bytes) -> Image.Image:
    """The device's answer -> an upright RGB picture; ScreenError when it is not one."""
    if len(raw) < HEADER.size:
        raise ScreenError("too short")
    magic, w, h, fmt, rot, head_x = HEADER.unpack_from(raw)
    if magic != MAGIC or not (0 < w <= MAX_SIDE and 0 < h <= MAX_SIDE) or fmt not in (0, 1) or rot > 3:
        raise ScreenError("not a screen picture")
    pixels = raw[HEADER.size :]
    if len(pixels) != w * h * 2:
        raise ScreenError(f"{len(pixels)} bytes of pixels for {w} x {h}")
    # Pillow reads RGB565 as "BGR;16": 5-6-5 from the high bit down in a little-endian word.
    if fmt == 0:
        swapped = bytearray(pixels)
        swapped[0::2], swapped[1::2] = pixels[1::2], pixels[0::2]
        pixels = bytes(swapped)
    img = Image.frombuffer("RGB", (w, h), pixels, "raw", "BGR;16", 0, 1)
    img = img.rotate(-90 * rot, expand=True) if rot else img.copy()
    if 0 < head_x < img.width:
        img.info["head_x"] = head_x
    return img


async def grab(camera: Any) -> Image.Image | str:
    """One device's screen (camera: its BodyCamera, for the address and the key), or why there is none."""
    base = camera._base() if camera is not None else None
    if base is None:
        return "not connected"
    code, body = await asyncio.to_thread(
        device_web.get, f"{base}/api/screen.raw", TIMEOUT_S, {"X-Camera-Key": camera.key}
    )
    if code == 0:
        return "did not answer"
    if code == 404:
        return "firmware without screenshots"
    if code == 401:
        return "has no camera key yet"
    if code != 200:
        return f"refused (HTTP {code})"
    try:
        return decode(body)
    except ScreenError as exc:
        log.warning("screenshot: the %s sent no picture: %s", camera.name, exc)
        return "sent no picture"


def head_scale() -> float:
    """The head's pixels -> the body's, so both screens show at their real sizes."""
    return BODY_PX_PER_MM * HEAD_WIDTH_MM / HEAD_SIZE[0]


def compose(head: Image.Image | str, body: Image.Image | str, when: datetime) -> bytes:
    """The head's screen above the body's neck, both at their real sizes, a caption above; a PNG."""
    k = head_scale()
    head_px = head.size if isinstance(head, Image.Image) else HEAD_SIZE
    head_size = (round(head_px[0] * k), round(head_px[1] * k))
    if isinstance(head, Image.Image):
        head = head.resize(head_size, Image.Resampling.LANCZOS)
    body_size = body.size if isinstance(body, Image.Image) else BODY_SIZE
    # Where the head goes: above the neck (the body says where it is), else at the body's left end.
    anchor = body.info.get("head_x") if isinstance(body, Image.Image) else None
    if anchor is None:
        anchor = head_size[0] // 2
    body_x = MARGIN + max(0, head_size[0] // 2 - anchor)
    head_x = body_x + anchor - head_size[0] // 2
    width = max(body_x + body_size[0], head_x + head_size[0]) + MARGIN
    head_y = CAPTION_H
    body_y = head_y + head_size[1] + GAP
    out = Image.new("RGB", (width, body_y + body_size[1] + MARGIN), BACK)
    draw = ImageDraw.Draw(out)
    big, small = font(22, bold=True), font(16)
    draw.text((MARGIN, 12), "Head and body", font=big, fill=INK)
    stamp = when.strftime("%Y-%m-%d %H:%M:%S")
    draw.text((width - MARGIN, 14), stamp, font=small, fill=DIM, anchor="ra")
    for x, y, size, part in ((head_x, head_y, head_size, head), (body_x, body_y, body_size, body)):
        if isinstance(part, Image.Image):
            out.paste(part, (x, y))
        else:
            draw.rectangle((x, y, x + size[0] - 1, y + size[1] - 1), fill=(48, 52, 60))
            who = "Head" if size is head_size else "Body"
            draw.text(
                (x + size[0] // 2, y + size[1] // 2), f"{who}: {part}", font=small, fill=INK, anchor="mm"
            )
    buf = io.BytesIO()
    out.save(buf, "PNG", optimize=False, compress_level=6)
    return buf.getvalue()


async def capture(head_camera: Any, body_camera: Any) -> tuple[bytes, datetime]:
    """Both screens at the same moment, the head above the body's neck: (PNG, when)."""
    when = datetime.now()
    head, body = await asyncio.gather(grab(head_camera), grab(body_camera))
    log.info(
        "screenshot: head %s, body %s",
        "ok" if isinstance(head, Image.Image) else head,
        "ok" if isinstance(body, Image.Image) else body,
    )
    png = await asyncio.to_thread(compose, head, body, when)
    return png, when
