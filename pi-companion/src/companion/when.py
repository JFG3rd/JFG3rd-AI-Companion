"""Times and durations as people say them, in English and German (2026-12-08): for timers, alarms and
reminders (schedule.py). "10 minutes", "half an hour", "at 8 pm", "tomorrow at 7", "every day at 20 Uhr",
"halb acht", "viertel nach sieben", "in zwanzig Minuten", "on weekdays at 6:30"...

Whisper writes numbers as digits or as words; the words become digits first (`normalise`). What cannot
be read here goes to Claude, which has the same functions as tools.
"""

from __future__ import annotations

import re
from dataclasses import dataclass, field
from datetime import datetime, timedelta

_NUM_EN = {
    "zero": 0, "one": 1, "two": 2, "three": 3, "four": 4, "five": 5, "six": 6, "seven": 7, "eight": 8,
    "nine": 9, "ten": 10, "eleven": 11, "twelve": 12, "thirteen": 13, "fourteen": 14, "fifteen": 15,
    "sixteen": 16, "seventeen": 17, "eighteen": 18, "nineteen": 19, "twenty": 20, "thirty": 30,
    "forty": 40, "fifty": 50, "sixty": 60, "ninety": 90,
}  # fmt: skip
_NUM_DE = {
    "null": 0, "eins": 1, "zwei": 2, "zwo": 2, "drei": 3, "vier": 4, "fünf": 5, "fuenf": 5, "sechs": 6,
    "sieben": 7, "acht": 8, "neun": 9, "zehn": 10, "elf": 11, "zwölf": 12, "zwoelf": 12, "dreizehn": 13,
    "vierzehn": 14, "fünfzehn": 15, "fuenfzehn": 15, "sechzehn": 16, "siebzehn": 17, "achtzehn": 18,
    "neunzehn": 19, "zwanzig": 20, "dreißig": 30, "dreissig": 30, "vierzig": 40, "fünfzig": 50,
    "fuenfzig": 50, "sechzig": 60, "neunzig": 90,
}  # fmt: skip
_TENS_DE = {"zwanzig": 20, "dreißig": 30, "dreissig": 30, "vierzig": 40, "fünfzig": 50, "fuenfzig": 50}
_UNITS_DE = {"ein": 1, "zwei": 2, "drei": 3, "vier": 4, "fünf": 5, "fuenf": 5, "sechs": 6, "sieben": 7,
             "acht": 8, "neun": 9}  # fmt: skip
_COMPOUND_DE = re.compile(rf"\b({'|'.join(_UNITS_DE)})und({'|'.join(_TENS_DE)})\b")
_TENS_EN = {"twenty": 20, "thirty": 30, "forty": 40, "fifty": 50}
_COMPOUND_EN = re.compile(rf"\b({'|'.join(_TENS_EN)})[\s-]+(one|two|three|four|five|six|seven|eight|nine)\b")

WEEKDAYS_EN = ("monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday")
WEEKDAYS_DE = ("montag", "dienstag", "mittwoch", "donnerstag", "freitag", "samstag", "sonntag")
DAY_NAMES = {
    "en": ("Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"),
    "de": ("Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag", "Sonntag"),
}
MONTHS = {
    "en": ("January", "February", "March", "April", "May", "June", "July", "August", "September", "October",
           "November", "December"),
    "de": ("Januar", "Februar", "März", "April", "Mai", "Juni", "Juli", "August", "September", "Oktober",
           "November", "Dezember"),
}  # fmt: skip
DEFAULT_HOUR = 9  # "remind me tomorrow to ..." without a time


def normalise(text: str) -> str:
    """Lower case, number words as digits ("twenty five" -> 25, "fünfundzwanzig" -> 25), the
    punctuation that does not matter gone (":" and "." between digits stay: 7:30, 7.30)."""
    t = " " + text.lower().replace("\u2019", "'") + " "
    t = re.sub(r"(?<=\d)[.:,](?=\d)", ":", t)
    t = re.sub(r"[^\w\s':]", " ", t).replace("-", " ")
    t = _COMPOUND_EN.sub(lambda m: str(_TENS_EN[m.group(1)] + _NUM_EN[m.group(2)]), t)
    t = _COMPOUND_DE.sub(lambda m: str(_TENS_DE[m.group(2)] + _UNITS_DE[m.group(1)]), t)
    words = [str(_NUM_EN.get(w, _NUM_DE.get(w, w))) for w in t.split()]
    return " ".join(words)


# ------------------------------------------------------------------ durations

_N = r"(?:\d+(?::\d+)?|an?|one|eine[mnr]?|ein)"
_U = r"(?:seconds?|secs?|minutes?|mins?|hours?|hrs?|sekunden?|minuten?|min|stunden?|std)"
_PART = rf"{_N}\s*(?:and a half\s+|einhalb\s+|1/2\s+)?{_U}"
_SPECIAL = {
    "half an hour": 1800, "half hour": 1800, "halbe stunde": 1800, "quarter of an hour": 900,
    "quarter hour": 900, "viertelstunde": 900, "viertel stunde": 900, "dreiviertelstunde": 2700,
    "dreiviertel stunde": 2700, "three quarters of an hour": 2700, "an hour and a half": 5400,
    "one and a half hours": 5400, "1 and a half hours": 5400, "anderthalb stunden": 5400,
    "eineinhalb stunden": 5400, "ein einhalb stunden": 5400,
}  # fmt: skip
_SPECIALS = "|".join(sorted((re.escape(k) for k in _SPECIAL), key=len, reverse=True))
DURATION = re.compile(
    rf"\b(?:(?:a|an|eine|einer)\s+)?(?:{_SPECIALS})\b|\b{_PART}(?:\s*(?:,|and|und)?\s*{_PART})*\b"
)
_PART_RE = re.compile(rf"(?P<n>{_N})\s*(?P<half>and a half\s+|einhalb\s+|1/2\s+)?(?P<u>{_U})")


def duration_seconds(text: str) -> int | None:
    """The seconds of a duration phrase (already `normalise`d), or None."""
    t = text.strip()
    if t in _SPECIAL:
        return _SPECIAL[t]
    t = re.sub(r"^(?:a|an|eine|einer)\s+", "", t)
    if t in _SPECIAL:
        return _SPECIAL[t]
    total = 0.0
    for m in _PART_RE.finditer(t):
        n = m.group("n")
        value = float(n.replace(":", ".")) if n[0].isdigit() else 1.0
        if m.group("half"):
            value += 0.5
        u = m.group("u")
        total += value * (3600 if u.startswith(("h", "st")) else 1 if u.startswith(("sec", "sek")) else 60)
    return round(total) or None


def find_duration(text: str) -> tuple[int, int, int] | None:
    """(seconds, start, end) of the first duration in normalised text."""
    m = DURATION.search(text)
    if m is None:
        return None
    seconds = duration_seconds(m.group(0))
    return (seconds, m.start(), m.end()) if seconds else None


def say_duration(seconds: int, lang: str) -> str:
    """ "10 minutes", "1 hour and 30 minutes"; German "10 Minuten", "eine Stunde und 30 Minuten"."""
    h, rest = divmod(int(seconds), 3600)
    m, s = divmod(rest, 60)
    de = lang == "de"
    names = (
        (("Stunde", "Stunden"), ("Minute", "Minuten"), ("Sekunde", "Sekunden"))
        if de
        else (("hour", "hours"), ("minute", "minutes"), ("second", "seconds"))
    )
    parts = []
    for value, (one, many) in zip((h, m, s), names, strict=True):
        if value:
            parts.append(f"{'eine' if de else '1'} {one}" if value == 1 else f"{value} {many}")
    if not parts:
        return "0 Sekunden" if de else "0 seconds"
    joiner = " und " if de else " and "
    return parts[0] if len(parts) == 1 else ", ".join(parts[:-1]) + joiner + parts[-1]


# ------------------------------------------------------------------ times of day, days, repeats

_EVENING = r"in the afternoon|in the evening|at night|tonight|pm|p m|nachmittags|abends|am abend|am nachmittag|nachts|in der nacht"  # noqa: E501
_MORNING = r"in the morning|am|a m|morgens|früh|frueh|in der früh|am morgen|vormittags|am vormittag"
_PARTOF = rf"(?P<part>{_EVENING}|{_MORNING}|o'clock|oclock|uhr)"
TIME_OF_DAY = re.compile(
    r"\b(?:(?P<pre>at|um|for|für|auf|gegen)\s+)?(?:"
    r"(?P<noon>noon|midday|mittags|mittag)|(?P<midnight>midnight|mitternacht)"
    r"|(?P<halfde>halb)\s+(?P<hh>\d{1,2})"
    r"|(?P<q>half past|quarter past|quarter after|quarter to|quarter of|viertel nach|viertel vor"
    r"|dreiviertel|viertel"
    r"|(?P<mins>\d{1,2})\s+(?:minutes?\s+)?(?:past|after|to|nach|vor))\s+(?P<hq>\d{1,2})"
    r"|(?P<h>\d{1,2})(?::(?P<m>\d{2}))?(?P<uhr>\s+uhr(?:\s+(?P<m2>\d{1,2})\b)?)?"
    rf")(?:\s+{_PARTOF})?\b"
)
_EVENING_RE = re.compile(rf"^(?:{_EVENING})$")
_REPEATS = (
    (re.compile(r"\b(?:every|each) (?:day|morning|evening|night)\b|\bdaily\b|\beveryday\b"
                r"|\bjeden (?:tag|morgen|abend)\b|\bjede nacht\b|\btäglich\b|\btaeglich\b"), "daily"),
    (re.compile(r"\b(?:on )?(?:every )?weekdays?\b|\b(?:an )?(?:werktagen|wochentagen)\b|\bwerktags\b"
                r"|\bwochentags\b|\bmontags? bis freitags?\b|\bmonday to friday\b"), "weekdays"),
)  # fmt: skip
_EVERY_DAY = re.compile(
    rf"\b(?:every|each|jeden) ({'|'.join(WEEKDAYS_EN + WEEKDAYS_DE)})\b"
    rf"|\b(?:on )?({'|'.join(d + 's' for d in WEEKDAYS_EN + WEEKDAYS_DE)})\b"
)
_PART_WORD = re.compile(r"\b(?:every|each|jeden) (morning|evening|night|morgen|abend)\b|\bjede (nacht)\b")
_DAY = re.compile(
    r"\b(?P<after>the day after tomorrow|day after tomorrow|übermorgen|uebermorgen)\b"
    r"|\b(?P<tomorrow>tomorrow|morgen)(?!s)\b(?:\s+(?P<tpart>morning|evening|night|afternoon|früh|frueh|abend|nachmittag|vormittag|nacht)\b)?"
    r"|\b(?P<tonight>tonight|this evening|heute abend|heute nacht)\b"
    r"|\b(?P<today>today|heute)\b(?:\s+(?P<todaypart>morning|afternoon|vormittag|nachmittag|früh)\b)?"
    rf"|\b(?:on |am |this |next |nächsten |naechsten )?(?P<wday>{'|'.join(WEEKDAYS_EN + WEEKDAYS_DE)})\b"
)


@dataclass
class When:
    due: datetime
    repeat: str = "none"  # none | daily | weekdays | weekly
    at: str | None = None  # "HH:MM" of a repeating one
    wday: int | None = None  # weekly: 0 = Monday
    relative: int | None = None  # "in 20 minutes": the seconds
    spans: list[tuple[int, int]] = field(default_factory=list)  # where it was in the text


def _hour(h: int, part: str | None, prefer_am: bool) -> list[int]:
    """The candidate hours of a spoken hour: "8 pm" -> [20]; "8" -> [8, 20] (whichever comes next)."""
    if h > 24:
        return []
    if h >= 13 or h == 0 or h == 24:
        return [h % 24]
    if part and _EVENING_RE.match(part):
        if part in ("nachts", "in der nacht", "at night") and h < 5:
            return [h]
        return [h % 12 + 12]
    if part and part not in ("o'clock", "oclock", "uhr"):
        return [h % 12]  # morning
    if prefer_am:
        return [h % 12] if h != 12 else [12]
    return [h] if h == 12 else [h, h + 12]


def next_due(after: datetime, at: str, repeat: str, wday: int | None = None) -> datetime:
    """The next time after `after` at "HH:MM" on a day the repeat allows."""
    hh, mm = (int(x) for x in at.split(":"))
    day = after.replace(hour=hh, minute=mm, second=0, microsecond=0)
    for _ in range(9):
        ok = (
            repeat in ("daily", "none")
            or (repeat == "weekdays" and day.weekday() < 5)
            or (repeat == "weekly" and day.weekday() == wday)
        )
        if ok and day > after:
            return day
        day += timedelta(days=1)
    return day


def find_when(text: str, now: datetime, prefer_am: bool = False) -> When | None:
    """When the normalised text says something should happen, or None. "in 20 minutes", "at 8 pm",
    "tomorrow at 7", "every day at 20 uhr", "on weekdays at 6:30", "am montag um 9"."""
    spans: list[tuple[int, int]] = []
    for rel in re.finditer(r"\bin\s+", text):
        d = DURATION.match(text, rel.end())
        seconds = duration_seconds(d.group(0)) if d else None
        if d and seconds:
            return When(now + timedelta(seconds=seconds), relative=seconds, spans=[(rel.start(), d.end())])

    repeat, wday = "none", None
    for pattern, kind in _REPEATS:
        m = pattern.search(text)
        if m:
            repeat = kind
            spans.append(m.span())
            break
    part_hint = None
    if (m := _PART_WORD.search(text)) is not None:
        word = m.group(1) or m.group(2)
        part_hint = "pm" if word in ("evening", "night", "abend", "nacht") else "am"
    if repeat == "none" and (m := _EVERY_DAY.search(text)) is not None:
        name = (m.group(1) or m.group(2)).removesuffix("s")
        names = WEEKDAYS_EN + WEEKDAYS_DE
        if name in names:
            repeat, wday = "weekly", names.index(name) % 7
            spans.append(m.span())

    day_offset: int | None = None
    on_weekday = False
    if repeat == "none" and (m := _DAY.search(text)) is not None:
        spans.append(m.span())
        if m.group("after"):
            day_offset = 2
        elif m.group("tomorrow"):
            day_offset = 1
            tp = m.group("tpart")
            if tp:
                part_hint = "am" if tp in ("morning", "früh", "frueh", "vormittag") else "pm"
        elif m.group("tonight"):
            day_offset, part_hint = 0, "pm"
        elif m.group("today"):
            day_offset = 0
            if m.group("todaypart"):
                part_hint = "am" if m.group("todaypart") in ("morning", "vormittag", "früh") else "pm"
        elif m.group("wday"):
            names = WEEKDAYS_EN + WEEKDAYS_DE
            target = names.index(m.group("wday")) % 7
            day_offset, on_weekday = (target - now.weekday()) % 7, True

    hour = minute = None
    candidates: list[int] = []
    for m in TIME_OF_DAY.finditer(text):
        if any(a <= m.start() < b for a, b in spans):
            continue
        part = m.group("part")
        h = None
        if m.group("noon"):
            h, minute, candidates = 12, 0, [12]
        elif m.group("midnight"):
            h, minute, candidates = 0, 0, [0]
        elif m.group("halfde"):
            h, minute = int(m.group("hh")) - 1, 30
        elif m.group("q"):
            q, hq = m.group("q"), int(m.group("hq"))
            if m.group("mins"):
                mins = int(m.group("mins"))
                to = q.rstrip().endswith(("to", "vor"))
                h, minute = (hq - 1, 60 - mins) if to else (hq, mins)
            elif q in ("half past",):
                h, minute = hq, 30
            elif q in ("quarter past", "quarter after", "viertel nach"):
                h, minute = hq, 15
            elif q in ("quarter to", "quarter of", "viertel vor", "dreiviertel"):
                h, minute = hq - 1, 45
            elif q == "viertel":  # "viertel acht" (east German): 7:15
                h, minute = hq - 1, 15
        elif m.group("h"):
            # A bare number is a time only after "at"/"um", or with "uhr", "pm", "o'clock".
            marked = part or m.group("m") or m.group("uhr")
            if not (m.group("pre") in ("at", "um", "gegen") or marked):
                continue
            if m.group("pre") in ("for", "für", "auf") and not marked:
                continue
            h = int(m.group("h"))
            minute = int(m.group("m") or m.group("m2") or 0)
            if minute > 59:
                continue
        if h is None:
            continue
        if not candidates:
            candidates = _hour(h, part or part_hint, prefer_am)
        if not candidates:
            continue
        hour = candidates[0]
        spans.append(m.span())
        break

    if hour is None:
        if day_offset is None and repeat == "none":
            return None
        if part_hint == "pm":
            candidates = [18]
        elif part_hint == "am" or repeat != "none" or day_offset:
            candidates = [8 if prefer_am else DEFAULT_HOUR]
        else:
            return None  # "today" alone: no time
        hour, minute = candidates[0], 0
    minute = minute or 0

    if repeat != "none":
        best = min(next_due(now, f"{c:02d}:{minute:02d}", repeat, wday) for c in candidates)
        return When(best, repeat, at=f"{best.hour:02d}:{best.minute:02d}", wday=wday, spans=spans)
    if day_offset is not None:
        base = (now + timedelta(days=day_offset)).replace(second=0, microsecond=0)
        options = [base.replace(hour=c, minute=minute) for c in candidates]
        if day_offset == 0:
            future = [o for o in options if o > now]
            if future:
                return When(min(future), spans=spans)
            return When(min(options) + timedelta(days=7 if on_weekday else 1), spans=spans)
        # Another day: 7..11 is the morning, 1..6 the afternoon ("tomorrow at 3" = 15:00).
        if len(candidates) == 2:
            pick = candidates[0] if 7 <= candidates[0] <= 12 else candidates[1]
            options = [base.replace(hour=pick, minute=minute)]
        return When(options[0], spans=spans)
    best = min(next_due(now, f"{c:02d}:{minute:02d}", "none") for c in candidates)
    return When(best, spans=spans)


def cut(text: str, spans: list[tuple[int, int]]) -> str:
    """The text without the parts at `spans`."""
    for a, b in sorted(spans, reverse=True):
        text = text[:a] + " " + text[b:]
    return " ".join(text.split())


# ------------------------------------------------------------------ saying it


def say_clock(dt: datetime, lang: str) -> str:
    """ "8 p.m.", "7:30 a.m."; German "20 Uhr", "7 Uhr 30"."""
    if lang == "de":
        return f"{dt.hour} Uhr {dt.minute}" if dt.minute else f"{dt.hour} Uhr"
    hour = dt.hour % 12 or 12
    ampm = "a.m." if dt.hour < 12 else "p.m."
    return f"{hour}:{dt.minute:02d} {ampm}" if dt.minute else f"{hour} {ampm}"


def say_when(due: datetime, now: datetime, lang: str, repeat: str = "none", wday: int | None = None) -> str:
    """ "today at 8 p.m.", "tomorrow at 7 a.m.", "every day at 8 p.m.", "on Monday at 9 a.m.";
    German "heute um 20 Uhr", "morgen um 7 Uhr", "jeden Tag um 20 Uhr", "am Montag um 9 Uhr"."""
    de = lang == "de"
    clock = say_clock(due, lang)
    at = f"um {clock}" if de else f"at {clock}"
    if repeat == "daily":
        return f"jeden Tag {at}" if de else f"every day {at}"
    if repeat == "weekdays":
        return f"werktags {at}" if de else f"on weekdays {at}"
    if repeat == "weekly":
        name = DAY_NAMES[lang if de else "en"][wday if wday is not None else due.weekday()]
        return f"jeden {name} {at}" if de else f"every {name} {at}"
    days = (due.date() - now.date()).days
    if days == 0:
        return f"heute {at}" if de else f"today {at}"
    if days == 1:
        return f"morgen {at}" if de else f"tomorrow {at}"
    if days < 7:
        name = DAY_NAMES["de" if de else "en"][due.weekday()]
        return f"am {name} {at}" if de else f"on {name} {at}"
    if de:
        return f"am {due.day}. {MONTHS['de'][due.month - 1]} {at}"
    return f"on {MONTHS['en'][due.month - 1]} {due.day} {at}"


_SWAP_EN = {"my": "your", "me": "you", "i": "you", "myself": "yourself", "mine": "yours", "i'm": "you're",
            "im": "you're", "i've": "you've", "i'll": "you'll"}  # fmt: skip
_SWAP_DE = {"mein": "dein", "meine": "deine", "meinen": "deinen", "meinem": "deinem", "meiner": "deiner",
            "meines": "deines", "mich": "dich", "mir": "dir", "ich": "du"}  # fmt: skip


def second_person(text: str, lang: str) -> str:
    """ "take my tablets" -> "take your tablets"; "meine Tabletten" -> "deine Tabletten"."""
    swap = _SWAP_DE if lang == "de" else _SWAP_EN
    out = []
    for word in text.split():
        core = word.rstrip(".,!?")
        new = swap.get(core.lower())
        if new is not None:
            if core[:1].isupper() and core.lower() != "i":
                new = new.capitalize()
            word = new + word[len(core) :]
        out.append(word)
    return " ".join(out)
