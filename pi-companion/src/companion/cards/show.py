"""Putting the Pi's cards on the body (T3): the weather card after a weather answer, or on request."""

from __future__ import annotations

import asyncio
import contextlib
import logging
import time
from datetime import datetime
from typing import Any

from companion.cards import clock as clock_card
from companion.cards import rows as rows_card
from companion.cards import warning as warning_card
from companion.cards.store import CardStore
from companion.cards.weather import render
from companion.stackchan.protocol import MsgType, Role, image_card_fields
from companion.stackchan.websocket import NotConnectedError
from companion.when import DAY_NAMES, say_duration, second_person

log = logging.getLogger(__name__)

WEATHER_CARD_ID = "weather"
WEATHER_TTL_S = 0  # until a tap on it or "thanks" (user, 2026-12-02)
CLOCK_CARD_ID = "time"
WARNING_CARD_ID = "warning"
RING_CARD_ID = "ring"  # a timer, an alarm or a reminder ringing (schedule.py)
REMINDERS_CARD_ID = "reminders"  # the list of them
# "thanks" (or a tap) closes them
DISMISSABLE = {WEATHER_CARD_ID, CLOCK_CARD_ID, WARNING_CARD_ID, RING_CARD_ID, REMINDERS_CARD_ID}
MEDICATION = ("tablet", "pill", "medic", "medikament", "tablette", "pille", "tropfen", "drops", "insulin",
              "inhal", "spray", "salbe", "cream")  # fmt: skip
RING_TITLE = {
    "timer": ("Timer", "Timer"), "alarm": ("Alarm", "Wecker"), "reminder": ("Reminder", "Erinnerung"),
    "medication": ("Medication", "Medikamente"),
}  # fmt: skip
RING_HINT = ('Say "done" or tap here · "snooze": 10 minutes later',
             'Sag "erledigt" oder tippe hier · "später": in 10 Minuten')  # fmt: skip
RING_COLOUR = {"timer": rows_card.BLUE, "alarm": rows_card.AMBER, "reminder": rows_card.GREEN,
               "medication": rows_card.PURPLE}  # fmt: skip


class CardShow:
    def __init__(self, server: Any, store: CardStore, weather: Any) -> None:
        self._server = server
        self._store = store
        self._weather = weather
        self.alerts: Any = None  # WeatherAlerts (weather_alerts.py): warnings on the weather card
        self._clock: tuple[str, bool, int] | None = None  # (lang, full, minute) of the clock card shown
        self._ring: str | None = None  # the ringing card: "shown", then "seen" once the body reports it

    async def weather(
        self, lang: str = "en", place: str | None = None, ttl_s: int = WEATHER_TTL_S, full: bool = False
    ) -> str:
        """The weather card: the last forecast Claude got, or a fresh one for `place`."""
        if self._server.session(Role.BODY) is None:
            return "the body is not connected"
        forecast = self._weather.last if place is None else None
        if forecast is None:
            text, error = await self._weather.run({"place": place} if place else {})
            if error:
                return text
            forecast = self._weather.last
        if self.alerts is not None and place is None:
            forecast = {**forecast, "warnings": self.alerts.active()}
        path = self._store.add(lambda w, h: render(forecast, w, h, lang))
        title = f"Weather: {str(forecast.get('place', '')).split(',')[0]}"[:48]
        fields = image_card_fields(path, WEATHER_CARD_ID, ttl_s, title=title, full=full)
        try:
            reply = await self._server.request(MsgType.DISPLAY_SHOW, to=Role.BODY, **fields)
        except (NotConnectedError, TimeoutError) as exc:
            return f"no weather card: {exc}"
        if not reply.get("ok"):
            return f"the body refused the card: {reply.get('error')}"
        return f"weather card shown for {forecast.get('place')}"

    async def warning(self, alert: dict[str, Any], lang: str = "en", full: bool = False) -> str:
        """An official weather warning, in red, until a tap or "thanks"."""
        if self._server.session(Role.BODY) is None:
            return "the body is not connected"
        path = self._store.add(lambda w, h: warning_card.render(alert, w, h, lang))
        title = (alert.get("event_de") if lang == "de" else str(alert.get("event", "")).capitalize())[:48]
        fields = image_card_fields(path, WARNING_CARD_ID, 0, title=title, full=full)
        try:
            reply = await self._server.request(MsgType.DISPLAY_SHOW, to=Role.BODY, **fields)
        except (NotConnectedError, TimeoutError) as exc:
            return f"no warning card: {exc}"
        if not reply.get("ok"):
            return f"the body refused the card: {reply.get('error')}"
        return f"warning card shown: {alert.get('event')}"

    async def _show(self, draw: Any, card_id: str, title: str, full: bool = False) -> str | None:
        """Put a drawn card up; None when it is up, else why not."""
        if self._server.session(Role.BODY) is None:
            return "the body is not connected"
        path = self._store.add(draw)
        fields = image_card_fields(path, card_id, 0, title=title[:48], full=full)
        try:
            reply = await self._server.request(MsgType.DISPLAY_SHOW, to=Role.BODY, **fields)
        except (NotConnectedError, TimeoutError) as exc:
            return f"no {card_id} card: {exc}"
        if not reply.get("ok"):
            return f"the body refused the card: {reply.get('error')}"
        return None

    async def ring(self, item: dict[str, Any], lang: str = "en", now: datetime | None = None) -> str:
        """A timer, an alarm or a reminder ringing: until "done", a tap or "snooze"."""
        de = lang == "de"
        now = now or datetime.now()
        text = second_person(item.get("text", ""), item.get("lang", lang))
        kind = item["kind"]
        if kind == "reminder" and any(w in text.lower() for w in MEDICATION):
            kind = "medication"
        if item["kind"] == "timer":
            big = "Zeit ist um!" if de else "Time's up!"
            length = say_duration(item["seconds"], lang) if item.get("seconds") else ""
            sub = " · ".join(x for x in (text, length) if x)
        elif item["kind"] == "alarm":
            big = f"{now.hour:02d}:{now.minute:02d}" + (f" {text}" if text else "")
            sub = ("Guten Morgen!" if de else "Good morning!") if now.hour < 11 else ""
        else:
            big = text[:1].upper() + text[1:]
            sub = f"{now.hour:02d}:{now.minute:02d}"
            if item.get("repeat", "none") != "none":
                sub += " · " + short_repeat(item, lang)
        title = RING_TITLE[kind][1 if de else 0]
        why = await self._show(
            lambda w, h: rows_card.render(
                title, RING_COLOUR[kind], w, h, big=big, sub=sub, hint=RING_HINT[de]
            ),
            RING_CARD_ID,
            title,
        )
        if why:
            return why
        self._ring = "shown"
        return f"ring card shown: {kind} {text}"

    def ring_closed(self) -> bool:
        """Called every second while something rings: True once the ringing card was closed by a tap
        (another card taking its place does not count)."""
        shown = self._server.body.last_body_state.get("card_id")
        if self._ring == "shown" and shown == RING_CARD_ID:
            self._ring = "seen"
        elif self._ring == "seen" and shown != RING_CARD_ID:
            self._ring = None
            return shown is None
        return False

    async def close_ring(self) -> None:
        """Answered by voice: the ringing card goes."""
        self._ring = None
        if self._server.body.last_body_state.get("card_id") == RING_CARD_ID:
            with contextlib.suppress(NotConnectedError, TimeoutError):
                await self._server.request(MsgType.DISPLAY_CLEAR, to=Role.BODY, id=RING_CARD_ID)

    async def reminders(self, schedule: Any, lang: str = "en", full: bool = False) -> str:
        """The list of timers, alarms and reminders."""
        de = lang == "de"
        rows = []
        for item in schedule.items[:8]:
            left = second_person(item.get("text", ""), item.get("lang", lang))
            name = {"timer": "Timer", "alarm": "Wecker" if de else "Alarm"}.get(item["kind"])
            left = f"{name}: {left}" if name and left else name or left[:1].upper() + left[1:]
            rows.append((left, short_when(item, lang)))
        title = "Erinnerungen" if de else "Reminders"
        empty = "Nichts geplant." if de else "Nothing planned."
        why = await self._show(
            lambda w, h: rows_card.render(title, rows_card.GREEN, w, h, big="" if rows else empty, rows=rows),
            REMINDERS_CARD_ID,
            title,
            full,
        )
        return why or f"reminders card shown ({len(rows)})"

    async def clock(self, lang: str = "en", full: bool = False) -> str:
        """The clock card: the time, the date and this month's calendar; redrawn each minute while up."""
        if self._server.session(Role.BODY) is None:
            return "the body is not connected"
        now = time.localtime()
        path = self._store.add(lambda w, h: clock_card.render(now, w, h, lang))
        fields = image_card_fields(
            path, CLOCK_CARD_ID, 0, title=f"{now.tm_hour:02d}:{now.tm_min:02d}", full=full
        )
        try:
            reply = await self._server.request(MsgType.DISPLAY_SHOW, to=Role.BODY, **fields)
        except (NotConnectedError, TimeoutError) as exc:
            return f"no clock card: {exc}"
        if not reply.get("ok"):
            return f"the body refused the card: {reply.get('error')}"
        self._clock = (lang, full, now.tm_hour * 60 + now.tm_min)
        return "clock card shown"

    async def keep_clock_fresh(self, poll_s: float = 2.0) -> None:
        """While the clock card is up, a new one each minute (the body swaps it without a gap)."""
        while True:
            await asyncio.sleep(poll_s)
            if self._clock is None:
                continue
            if self._server.body.last_body_state.get("card_id") != CLOCK_CARD_ID:
                self._clock = None  # closed (or replaced)
                continue
            now = time.localtime()
            lang, full, minute = self._clock
            if now.tm_hour * 60 + now.tm_min != minute:
                with contextlib.suppress(Exception):
                    await self.clock(lang, full)

    def expect(self) -> str | None:
        """While a card waits for "thanks": the words to listen for (Whisper hotwords)."""
        shown = self._server.body.last_body_state.get("card_id")
        return "Thanks. Thank you. Danke. Close." if shown in DISMISSABLE else None

    async def dismiss(self) -> bool:
        """ "Thanks": close a card the Pi drew if one is up. False if none is (then it is ordinary talk)."""
        shown = self._server.body.last_body_state.get("card_id")
        if shown not in DISMISSABLE or self._server.session(Role.BODY) is None:
            return False
        with contextlib.suppress(NotConnectedError, TimeoutError):
            await self._server.request(MsgType.DISPLAY_CLEAR, to=Role.BODY, id=shown)
        log.info("card '%s' closed by voice", shown)
        return True

    def weather_soon(self, lang: str) -> None:
        """After a weather answer: the card, without holding up the speech."""

        async def go() -> None:
            with contextlib.suppress(Exception):
                log.info("%s", await self.weather(lang))

        asyncio.get_running_loop().create_task(go())


def short_repeat(item: dict[str, Any], lang: str) -> str:
    de = lang == "de"
    repeat = item.get("repeat", "none")
    if repeat == "daily":
        return "täglich" if de else "every day"
    if repeat == "weekdays":
        return "werktags" if de else "weekdays"
    if repeat == "weekly":
        day = DAY_NAMES["de" if de else "en"][int(item.get("wday", 0))]
        return f"{day}s" if not de else f"{day.lower()}s"
    return ""


def short_when(item: dict[str, Any], lang: str, now: datetime | None = None) -> str:
    """ "20:00 every day", "tomorrow 07:00", "Fri 09:00", "24.12. 09:00", a timer's "9:41 left"."""
    de = lang == "de"
    now = now or datetime.now()
    due = datetime.fromtimestamp(item["due"])
    if item["kind"] == "timer":
        left = max(0, round(item["due"] - now.timestamp()))
        h, rest = divmod(left, 3600)
        clock = f"{h}:{rest // 60:02d}:{rest % 60:02d}" if h else f"{rest // 60}:{rest % 60:02d}"
        return f"noch {clock}" if de else f"{clock} left"
    hhmm = f"{due.hour:02d}:{due.minute:02d}"
    if item.get("repeat", "none") != "none":
        return f"{hhmm} {short_repeat(item, lang)}"
    days = (due.date() - now.date()).days
    if days == 0:
        return f"{'heute' if de else 'today'} {hhmm}"
    if days == 1:
        return f"{'morgen' if de else 'tomorrow'} {hhmm}"
    if days < 7:
        return f"{DAY_NAMES['de' if de else 'en'][due.weekday()][: 2 if de else 3]} {hhmm}"
    return f"{due.day}.{due.month}. {hhmm}" if de else f"{due.day}/{due.month} {hhmm}"
