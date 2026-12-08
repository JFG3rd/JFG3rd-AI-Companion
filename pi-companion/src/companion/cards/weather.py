"""The weather card (T3): drawn by the Pi at the size of the body's card area.

Tall (beside the figure in landscape, 377x532) or wide (below it in portrait, 568x351, or full
screen): the place, now (an icon, the temperature, the sky, feels like, wind), the next hours
and the next days. Icons are drawn from shapes; the font is Pillow's own (scalable, Latin-1).
"""

from __future__ import annotations

import functools
import logging
import math
import os
from datetime import date
from pathlib import Path
from typing import Any

from PIL import Image, ImageDraw, ImageFont

log = logging.getLogger(__name__)

BG = (28, 37, 48)  # the body's card colours (CardView)
BORDER = (74, 144, 217)
TEXT = (255, 255, 255)
MUTED = (160, 176, 192)
LINE = (52, 66, 82)
SUN = (255, 196, 64)
CLOUD = (205, 214, 224)
DARK_CLOUD = (130, 142, 156)
RAIN = (90, 170, 255)
SNOW = (235, 245, 255)
BOLT = (255, 220, 90)
MOON = (230, 230, 200)

LABELS = {
    "en": {"feels": "feels like", "wind": "wind", "now": "Now", "rain": "rain",
           "days": ("Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"), "today": "Today",
           "air": "air", "pollen": "pollen"},
    "de": {"feels": "gefühlt", "wind": "Wind", "now": "Jetzt", "rain": "Regen",
           "days": ("Mo", "Di", "Mi", "Do", "Fr", "Sa", "So"), "today": "Heute",
           "air": "Luft", "pollen": "Pollen"},
}  # fmt: skip
SKY_DE = {
    "clear sky": "klar",
    "mainly clear": "überwiegend klar",
    "partly cloudy": "teils bewölkt",
    "overcast": "bedeckt",
    "fog": "Nebel",
    "freezing fog": "gefrierender Nebel",
    "light drizzle": "leichter Niesel",
    "drizzle": "Nieselregen",
    "heavy drizzle": "starker Niesel",
    "freezing drizzle": "gefrierender Niesel",
    "heavy freezing drizzle": "starker gefrierender Niesel",
    "light rain": "leichter Regen",
    "rain": "Regen",
    "heavy rain": "starker Regen",
    "freezing rain": "gefrierender Regen",
    "heavy freezing rain": "starker Eisregen",
    "light snow": "leichter Schnee",
    "snow": "Schnee",
    "heavy snow": "starker Schnee",
    "snow grains": "Griesel",
    "light showers": "leichte Schauer",
    "showers": "Schauer",
    "heavy showers": "starke Schauer",
    "snow showers": "Schneeschauer",
    "heavy snow showers": "starke Schneeschauer",
    "thunderstorm": "Gewitter",
    "thunderstorm with hail": "Gewitter mit Hagel",
    "thunderstorm with heavy hail": "Gewitter mit starkem Hagel",
}


# DejaVu Sans (umlauts, the degree sign): tools/get_fonts.sh puts it in state/fonts/ without root.
FONT_PLACES = (
    Path("state/fonts/DejaVuSans.ttf"),  # the companion runs in pi-companion/
    Path("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"),
)


@functools.cache
def _font_file(bold: bool = False) -> str | None:
    env = os.environ.get("COMPANION_CARD_FONT")
    for place in ((Path(env),) if env else ()) + FONT_PLACES:
        if bold:
            place = place.with_name(place.stem + "-Bold" + place.suffix)
        if place.is_file():
            return str(place)
    if not bold:
        log.warning("cards: no DejaVu Sans (tools/get_fonts.sh): umlauts will be missing")
    return None


@functools.cache
def font(size: float, bold: bool = False) -> Any:
    size = max(8, round(size))
    file = _font_file(bold) or _font_file(False)
    return ImageFont.truetype(file, size) if file else ImageFont.load_default(size)


def kind(code: Any) -> str:
    """The icon for a WMO weather code."""
    c = int(code) if isinstance(code, int | float) else -1
    if c in (0, 1):
        return "clear"
    if c == 2:
        return "partly"
    if c == 3:
        return "cloudy"
    if c in (45, 48):
        return "fog"
    if c in (71, 73, 75, 77, 85, 86):
        return "snow"
    if c in (95, 96, 99):
        return "storm"
    if c >= 51:
        return "rain"
    return "cloudy"


def _cloud(d: ImageDraw.ImageDraw, cx: float, cy: float, s: float, color: tuple[int, int, int]) -> None:
    for dx, dy, r in ((-0.22, 0.05, 0.2), (0.0, -0.08, 0.27), (0.24, 0.04, 0.2)):
        x, y, rr = cx + dx * s, cy + dy * s, r * s
        d.ellipse((x - rr, y - rr, x + rr, y + rr), fill=color)
    d.rounded_rectangle(
        (cx - 0.42 * s, cy + 0.0 * s, cx + 0.44 * s, cy + 0.24 * s), radius=0.12 * s, fill=color
    )


def _sun(d: ImageDraw.ImageDraw, cx: float, cy: float, s: float) -> None:
    r = 0.2 * s
    for i in range(8):
        a = i * math.pi / 4
        d.line(
            (cx + math.cos(a) * r * 1.35, cy + math.sin(a) * r * 1.35, cx + math.cos(a) * r * 1.85,
             cy + math.sin(a) * r * 1.85),
            fill=SUN, width=max(2, round(s * 0.05)),
        )  # fmt: skip
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=SUN)


def _moon(d: ImageDraw.ImageDraw, cx: float, cy: float, s: float) -> None:
    r = 0.24 * s
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=MOON)
    d.ellipse((cx - r * 0.35, cy - r * 1.05, cx + r * 1.4, cy + r * 0.6), fill=BG)


def icon(img: Image.Image, what: str, cx: float, cy: float, s: float, day: bool = True) -> None:
    """A weather icon about s pixels wide, centred at (cx, cy)."""
    d = ImageDraw.Draw(img)
    w = max(2, round(s * 0.05))
    if what == "clear":
        (_sun if day else _moon)(d, cx, cy, s)
        return
    if what == "partly":
        (_sun if day else _moon)(d, cx - 0.16 * s, cy - 0.14 * s, s * 0.85)
        _cloud(d, cx + 0.06 * s, cy + 0.08 * s, s * 0.8, CLOUD)
        return
    if what == "fog":
        _cloud(d, cx, cy - 0.12 * s, s * 0.8, DARK_CLOUD)
        for i in range(3):
            y = cy + (0.18 + i * 0.12) * s
            d.line((cx - 0.38 * s + i * 0.05 * s, y, cx + 0.38 * s - i * 0.05 * s, y), fill=CLOUD, width=w)
        return
    dark = what in ("rain", "snow", "storm")
    _cloud(d, cx, cy - 0.1 * s, s, DARK_CLOUD if dark else CLOUD)
    if what == "rain":
        for i in (-1, 0, 1):
            x = cx + i * 0.2 * s
            d.line((x, cy + 0.24 * s, x - 0.07 * s, cy + 0.42 * s), fill=RAIN, width=w)
    elif what == "snow":
        for i in (-1, 0, 1):
            x, y, r = cx + i * 0.2 * s, cy + 0.34 * s + (0.04 * s if i == 0 else 0), 0.045 * s
            d.ellipse((x - r, y - r, x + r, y + r), fill=SNOW)
    elif what == "storm":
        pts = [(0.02, 0.18), (-0.1, 0.36), (0.0, 0.36), (-0.06, 0.5), (0.12, 0.3), (0.02, 0.3), (0.1, 0.18)]
        d.polygon([(cx + x * s, cy + y * s) for x, y in pts], fill=BOLT)


def _deg(t: Any) -> str:
    return "-" if t is None else f"{round(float(t))}°"


def _fit(d: ImageDraw.ImageDraw, text: str, width: float, size: float, bold: bool = False) -> tuple[str, Any]:
    """The text at the largest size up to `size` that fits `width` (cut with "..." at the smallest)."""
    while size > 12 and d.textlength(text, font=font(size, bold)) > width:
        size -= 1
    f = font(size, bold)
    if d.textlength(text, font=f) <= width:
        return text, f
    while text and d.textlength(text + "...", font=f) > width:
        text = text[:-1]
    return text.rstrip() + "...", f


def render(w: dict[str, Any], width: int, height: int, lang: str = "en") -> Image.Image:
    """The card for a forecast (Weather.forecast()) at width x height pixels."""
    lang = "de" if lang == "de" else "en"
    lab = LABELS[lang]

    def sky(text: str) -> str:
        return SKY_DE.get(text, text) if lang == "de" else text

    img = Image.new("RGB", (width, height), BG)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((0, 0, width - 1, height - 1), radius=16, outline=BORDER, width=2)
    pad = max(12, round(min(width, height) * 0.045))
    tall = height > width * 1.1
    unit = min(width, height * (0.75 if tall else 1.25)) / 100  # scales text and icons

    now = w.get("now", {})
    place = str(w.get("place", "")).split(",")[0]
    warnings = w.get("warnings") or []
    title_w = width - 2 * pad
    if warnings:  # an official warning: a red label at the top right (2026-12-08)
        a = warnings[0]
        label = "⚠ " + (a.get("event_de") if lang == "de" else str(a.get("event", "")).capitalize())
        label, lf = _fit(d, label, (width - 2 * pad) * 0.55, 5.6 * unit, bold=True)
        lw = d.textlength(label, font=lf) + 3 * unit
        d.rounded_rectangle(
            (width - pad - lw, pad, width - pad, pad + lf.size * 1.5), radius=8, fill=(214, 48, 49)
        )
        d.text((width - pad - lw / 2, pad + lf.size * 0.75), label, font=lf, fill=TEXT, anchor="mm")
        title_w -= lw + 2 * unit
    title, tf = _fit(d, place, title_w, 7.5 * unit)
    d.text((pad, pad), title, font=tf, fill=TEXT)
    y0 = pad + tf.size * 1.35

    # Now: the icon, the temperature, the sky, feels like and wind.
    now_w = width - 2 * pad if tall else (width - 2 * pad) * 0.45
    ic = min(28 * unit, now_w * 0.42)
    icon(img, kind(now.get("code")), pad + ic / 2, y0 + ic / 2, ic, bool(now.get("is_day", True)))
    temp, big = _fit(d, _deg(now.get("temperature_c")), now_w - ic - 3 * unit, 17 * unit)
    d.text((pad + ic + 2 * unit, y0 + ic / 2), temp, font=big, fill=TEXT, anchor="lm")
    y = y0 + ic + 2.5 * unit
    small = font(5.2 * unit)
    described = sky(str(now.get("sky", "")))
    described = described[:1].upper() + described[1:]
    for line in (
        described,
        f"{lab['feels']} {_deg(now.get('feels_like_c'))} · {lab['wind']} "
        f"{round(float(now.get('wind_kmh') or 0))} km/h",
    ):
        text, f = _fit(d, line, now_w, 5.6 * unit)
        d.text((pad, y), text, font=f, fill=TEXT if line == described else MUTED)
        y += f.size * 1.3
    air = w.get("air") or {}
    if air.get("aqi") is not None:  # the air quality and high pollen (2026-12-08)
        from companion.llm.weather import POLLEN_DE, aqi_level

        line = f"{lab['air']} {aqi_level(air.get('aqi'), lang)}"
        high = air.get("pollen_high") or []
        if high:
            names = ", ".join(POLLEN_DE[k] if lang == "de" else k for k in high)
            line += f" · {lab['pollen']}: {names}"
        text, f = _fit(d, line, now_w, min(5.0 * unit, f.size))  # no bigger than the line above
        d.text((pad, y), text, font=f, fill=MUTED)
        y += f.size * 1.3

    # The next hours (every 2nd hour) and the next days.
    if tall:
        x0, top, area_w = pad, y + 2 * unit, width - 2 * pad
    else:
        x0, top, area_w = pad + now_w + 3 * unit, y0, width - 2 * pad - now_w - 3 * unit
        d.line((x0 - 1.5 * unit, y0, x0 - 1.5 * unit, height - pad), fill=LINE, width=2)
    hours = [h for i, h in enumerate(w.get("next_hours", [])[1:]) if i % 2 == 0][:4]
    if hours:
        col = area_w / len(hours)
        hs = min(col * 0.55, 13 * unit)
        for i, h in enumerate(hours):
            cx = x0 + col * (i + 0.5)
            label, lf = _fit(d, h.get("time", ""), col * 0.92, small.size)
            d.text((cx, top), label, font=lf, fill=MUTED, anchor="mt")
            icon(img, kind(h.get("code")), cx, top + small.size * 1.3 + hs / 2, hs)
            yy = top + small.size * 1.3 + hs + unit
            t, f = _fit(d, _deg(h.get("temperature_c")), col * 0.9, 5.6 * unit)
            d.text((cx, yy), t, font=f, fill=TEXT, anchor="mt")
            rain = h.get("rain_chance_pct")
            if rain:
                d.text((cx, yy + 6.2 * unit), f"{rain} %", font=font(4.4 * unit), fill=RAIN, anchor="mt")
        top += small.size * 1.3 + hs + 13 * unit
    d.line((x0, top - 2 * unit, x0 + area_w, top - 2 * unit), fill=LINE, width=2)

    days = w.get("days", [])
    rows = max(0, min(len(days), int((height - pad - top) // (9.5 * unit))))
    row_h = (height - pad - top) / rows if rows else 0
    for i, dd in enumerate(days[:rows]):
        cy = top + row_h * (i + 0.5)
        try:
            name = lab["today"] if i == 0 else lab["days"][date.fromisoformat(dd["date"]).weekday()]
        except (KeyError, ValueError):
            name = str(dd.get("date", ""))[5:]
        name, nf = _fit(d, name, area_w * 0.26, 5.6 * unit)
        d.text((x0, cy), name, font=nf, fill=TEXT, anchor="lm")
        di = min(row_h * 0.8, 10 * unit, area_w * 0.14)
        icon(img, kind(dd.get("code")), x0 + area_w * 0.34, cy, di)
        rain = dd.get("rain_chance_pct")
        rain_text, rf = _fit(d, f"{rain} %", area_w * 0.2, 4.6 * unit) if rain else ("", None)
        if rf is not None:
            d.text((x0 + area_w, cy), rain_text, font=rf, fill=RAIN, anchor="rm")
        temps_x = x0 + area_w * 0.45
        room = area_w * (0.97 if rf is None else 0.78) - area_w * 0.45
        temps, tf = _fit(d, f"{_deg(dd.get('min_c'))} / {_deg(dd.get('max_c'))}", room, 5.6 * unit)
        d.text((temps_x, cy), temps, font=tf, fill=TEXT, anchor="lm")
    return img


def rgb565(img: Image.Image) -> bytes:
    """The image as LVGL's RGB565 (little-endian, rows top to bottom), what the body shows directly."""
    rgb = img.convert("RGB").tobytes()
    try:
        import numpy as np  # on the Pi with the voice extras: fast
    except ImportError:
        np = None
    if np is not None:
        a = np.frombuffer(rgb, dtype=np.uint8).reshape(-1, 3).astype(np.uint16)
        v = ((a[:, 0] & 0xF8) << 8) | ((a[:, 1] & 0xFC) << 3) | (a[:, 2] >> 3)
        return v.astype("<u2").tobytes()
    out = bytearray(len(rgb) // 3 * 2)
    for i in range(0, len(rgb) // 3):
        r, g, b = rgb[3 * i], rgb[3 * i + 1], rgb[3 * i + 2]
        v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
        out[2 * i] = v & 0xFF
        out[2 * i + 1] = v >> 8
    return bytes(out)
