"""The weather warning card (2026-12-08): an official warning in red on the body, until a tap or
"thanks". The event, the area, from when to when, what to expect and what to do."""

from __future__ import annotations

from typing import Any

from PIL import Image, ImageDraw

from companion.cards.weather import BG, MUTED, TEXT, _fit, font

RED = (214, 48, 49)
ORANGE = (240, 140, 40)
COLOURS = {"minor": (230, 190, 60), "moderate": ORANGE, "severe": RED, "extreme": (170, 30, 140)}
TITLE = {"en": "Weather warning", "de": "Wetterwarnung"}


def wrap(d: ImageDraw.ImageDraw, text: str, f: Any, width: float) -> list[str]:
    """Text broken into lines that fit `width`."""
    lines: list[str] = []
    for para in str(text or "").replace("\r", "").split("\n"):
        line = ""
        for word in para.split():
            trial = f"{line} {word}".strip()
            if d.textlength(trial, font=f) <= width or not line:
                line = trial
            else:
                lines.append(line)
                line = word
        if line:
            lines.append(line)
    return lines


def render(alert: dict[str, Any], width: int, height: int, lang: str = "en") -> Image.Image:
    de = lang == "de"
    colour = COLOURS.get(alert.get("severity"), RED)
    img = Image.new("RGB", (width, height), BG)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((0, 0, width - 1, height - 1), radius=16, outline=colour, width=4)
    pad = max(12, round(min(width, height) * 0.05))
    unit = min(width, height) / 100

    band = 15 * unit
    d.rounded_rectangle((4, 4, width - 5, 4 + band), radius=12, fill=colour)
    head, hf = _fit(d, f"⚠ {TITLE['de' if de else 'en']}", width - 2 * pad, 8 * unit, bold=True)
    d.text((pad, 4 + band / 2), head, font=hf, fill=TEXT, anchor="lm")

    y = 4 + band + pad * 0.7
    event = alert.get("event_de") if de else str(alert.get("event", "")).capitalize()
    text, f = _fit(d, str(event), width - 2 * pad, 9 * unit, bold=True)
    d.text((pad, y), text, font=f, fill=TEXT)
    y += f.size * 1.25
    for line in (alert.get("area", ""), (alert.get("span") or {}).get("de" if de else "en", "")):
        if line:
            text, f = _fit(d, str(line), width - 2 * pad, 5.6 * unit)
            d.text((pad, y), text, font=f, fill=MUTED)
            y += f.size * 1.3
    y += unit * 2
    body = font(5.0 * unit)
    for key in ("description", "instruction"):
        text = alert.get(f"{key}_de" if de else key)
        for line in wrap(d, str(text or ""), body, width - 2 * pad):
            if y + body.size * 1.3 > height - pad:
                return img
            d.text((pad, y), line, font=body, fill=TEXT if key == "description" else MUTED)
            y += body.size * 1.3
        y += unit * 1.5
    return img
