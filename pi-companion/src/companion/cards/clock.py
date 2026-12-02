"""The clock card (user, 2026-12-02): the time in large bold digits, the date, and this month's
calendar with today marked. Drawn at the body's card size, like the weather card."""

from __future__ import annotations

import calendar
import time

from PIL import Image, ImageDraw

from companion.cards.weather import BG, BORDER, LINE, MUTED, TEXT, _fit, font

MONTHS = {
    "en": ("January", "February", "March", "April", "May", "June", "July", "August", "September", "October",
           "November", "December"),
    "de": ("Januar", "Februar", "März", "April", "Mai", "Juni", "Juli", "August", "September", "Oktober",
           "November", "Dezember"),
}  # fmt: skip
WEEKDAYS = {
    "en": ("Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"),
    "de": ("Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag", "Sonntag"),
}
SHORT = {"en": ("Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"), "de": ("Mo", "Di", "Mi", "Do", "Fr", "Sa", "So")}
WEEKEND = (150, 170, 190)


def render(now: time.struct_time, width: int, height: int, lang: str = "en") -> Image.Image:
    lang = "de" if lang == "de" else "en"
    img = Image.new("RGB", (width, height), BG)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((0, 0, width - 1, height - 1), radius=16, outline=BORDER, width=2)
    pad = max(12, round(min(width, height) * 0.045))
    tall = height > width * 1.1
    inner_w = width - 2 * pad

    clock = f"{now.tm_hour:02d}:{now.tm_min:02d}"
    if lang == "de":
        date_line = (
            f"{WEEKDAYS['de'][now.tm_wday]}, {now.tm_mday}. {MONTHS['de'][now.tm_mon - 1]} {now.tm_year}"
        )
    else:
        date_line = (
            f"{WEEKDAYS['en'][now.tm_wday]}, {MONTHS['en'][now.tm_mon - 1]} {now.tm_mday}, {now.tm_year}"
        )

    # The time and the date: on top (tall) or on the left (wide).
    clock_w = inner_w if tall else inner_w * 0.48
    clock_h = height * (0.34 if tall else 0.6)
    text, big = _fit(d, clock, clock_w, clock_h * 0.8, bold=True)
    d.text((pad + clock_w / 2, pad + clock_h * 0.48), text, font=big, fill=TEXT, anchor="mm")
    line, f = _fit(d, date_line, clock_w, min(clock_h * 0.16, 30))
    d.text((pad + clock_w / 2, pad + clock_h + f.size * 0.2), line, font=f, fill=MUTED, anchor="mt")

    # This month's calendar, Monday first, today marked.
    if tall:
        x0, y0, cal_w = pad, pad + clock_h + f.size * 1.6 + pad * 0.6, inner_w
        d.line((pad, y0 - pad * 0.5, width - pad, y0 - pad * 0.5), fill=LINE, width=2)
    else:
        x0, y0, cal_w = pad + clock_w + pad, pad, inner_w - clock_w - pad
        d.line((x0 - pad * 0.5, pad, x0 - pad * 0.5, height - pad), fill=LINE, width=2)
    cal_h = height - pad - y0
    weeks = calendar.Calendar(firstweekday=0).monthdayscalendar(now.tm_year, now.tm_mon)
    rows = len(weeks) + 2  # the month's name, the weekday names, the weeks
    cell_w, cell_h = cal_w / 7, cal_h / rows
    size = min(cell_h * 0.55, cell_w * 0.45)
    title, tf = _fit(d, f"{MONTHS[lang][now.tm_mon - 1]} {now.tm_year}", cal_w, size * 1.15, bold=True)
    d.text((x0 + cal_w / 2, y0 + cell_h / 2), title, font=tf, fill=TEXT, anchor="mm")
    small = font(size * 0.85)
    for i, name in enumerate(SHORT[lang]):
        color = WEEKEND if i >= 5 else MUTED
        d.text((x0 + cell_w * (i + 0.5), y0 + cell_h * 1.5), name, font=small, fill=color, anchor="mm")
    num = font(size)
    for r, week in enumerate(weeks):
        cy = y0 + cell_h * (r + 2.5)
        for i, day in enumerate(week):
            if not day:
                continue
            cx = x0 + cell_w * (i + 0.5)
            if day == now.tm_mday:
                rad = min(cell_w, cell_h) * 0.46
                d.ellipse((cx - rad, cy - rad, cx + rad, cy + rad), fill=BORDER)
                d.text((cx, cy), str(day), font=font(size, bold=True), fill=TEXT, anchor="mm")
            else:
                d.text((cx, cy), str(day), font=num, fill=WEEKEND if i >= 5 else TEXT, anchor="mm")
    return img


def spoken(now: time.struct_time, lang: str) -> str:
    """What the robot says: the time, then the date."""
    if lang == "de":
        return (f"Es ist {now.tm_hour} Uhr {now.tm_min}." if now.tm_min else f"Es ist {now.tm_hour} Uhr.") + (
            f" Heute ist {WEEKDAYS['de'][now.tm_wday]}, der {now.tm_mday}. {MONTHS['de'][now.tm_mon - 1]}."
        )
    hour = now.tm_hour % 12 or 12
    ampm = "a.m." if now.tm_hour < 12 else "p.m."
    clock = f"{hour}:{now.tm_min:02d} {ampm}" if now.tm_min else f"{hour} {ampm}"
    return (
        f"It's {clock} Today is {WEEKDAYS['en'][now.tm_wday]}, {MONTHS['en'][now.tm_mon - 1]} {now.tm_mday}."
    )
