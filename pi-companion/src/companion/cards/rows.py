"""A card with a coloured title band, an optional large line and rows (2026-12-08): a timer, an alarm or a
reminder ringing, the list of reminders; later the news, the lists and the departures. One layout for all.
Drawn at the body's card size, like the weather card."""

from __future__ import annotations

from collections.abc import Sequence

from PIL import Image, ImageDraw

from companion.cards.warning import wrap
from companion.cards.weather import BG, LINE, MUTED, TEXT, _fit, font

BLUE = (74, 144, 217)
GREEN = (46, 160, 110)
AMBER = (232, 150, 40)
PURPLE = (140, 90, 200)


def render(
    title: str,
    colour: tuple[int, int, int],
    width: int,
    height: int,
    big: str = "",
    rows: Sequence[tuple[str, str]] = (),
    hint: str = "",
    sub: str = "",
) -> Image.Image:
    """title in the band; `big` wrapped in large letters; `sub` under it; rows of (left, right) with lines
    between; `hint` at the bottom in grey."""
    img = Image.new("RGB", (width, height), BG)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((0, 0, width - 1, height - 1), radius=16, outline=colour, width=4)
    pad = max(12, round(min(width, height) * 0.05))
    unit = min(width, height) / 100
    band = 15 * unit
    d.rounded_rectangle((4, 4, width - 5, 4 + band), radius=12, fill=colour)
    head, hf = _fit(d, title, width - 2 * pad, 8 * unit, bold=True)
    d.text((pad, 4 + band / 2), head, font=hf, fill=TEXT, anchor="lm")

    bottom = height - pad
    if hint:
        hint_line, f = _fit(d, hint, width - 2 * pad, 4.6 * unit)
        d.text((pad, bottom), hint_line, font=f, fill=MUTED, anchor="ls")
        bottom -= f.size * 1.6
    y = 4 + band + pad * 0.8
    if big:
        size = 13 * unit if not rows else 10 * unit
        while True:
            f = font(size, bold=True)
            lines = wrap(d, big, f, width - 2 * pad)
            if len(lines) * size * 1.2 <= (bottom - y) * (0.7 if rows else 0.85) or size <= 5 * unit:
                break
            size -= unit
        for line in lines:
            if y + f.size * 1.2 > bottom:
                break
            text, lf = _fit(d, line, width - 2 * pad, f.size, bold=True)
            d.text((pad, y), text, font=lf, fill=TEXT)
            y += f.size * 1.2
        y += unit
    if sub:
        text, f = _fit(d, sub, width - 2 * pad, 6 * unit)
        d.text((pad, y), text, font=f, fill=MUTED)
        y += f.size * 1.5
    if rows:
        row_h = max(7.5 * unit, min(11 * unit, (bottom - y) / max(1, len(rows))))
        size = row_h * 0.52
        for left, right in rows:
            if y + row_h > bottom + 1:
                break
            d.line((pad, y, width - pad, y), fill=LINE, width=2)
            cy = y + row_h / 2
            rf = font(size)
            right_w = d.textlength(right, font=rf) if right else 0
            if right:
                d.text((width - pad, cy), right, font=rf, fill=MUTED, anchor="rm")
            text, lf = _fit(d, left, width - 2 * pad - right_w - (pad if right else 0), size)
            d.text((pad, cy), text, font=lf, fill=TEXT, anchor="lm")
            y += row_h
    return img
