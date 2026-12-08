"""Official weather warnings (user, 2026-12-08: "what about severe warnings?"): the German weather
service's (DWD) warnings for where the robot is, through Bright Sky (free, no key; only the place's
coordinates are sent). Outside Germany there is no warning service ("not covered").

New warnings from the chosen level (default moderate: gales, heavy rain, thunderstorms, black ice;
not the everyday frost) are said once when someone is near (announce.py), shown as a red card and
on the body's status bar until they expire, and are part of every weather answer.
"""

from __future__ import annotations

import asyncio
import contextlib
import json
import logging
import time
import urllib.error
from collections.abc import Awaitable, Callable
from datetime import datetime, timedelta
from pathlib import Path
from typing import Any

from companion.llm.weather import _get

log = logging.getLogger(__name__)

ALERTS_URL = "https://api.brightsky.dev/alerts"
LEVELS = ("minor", "moderate", "severe", "extreme")
LEVELS_DE = {"minor": "gering", "moderate": "markant", "severe": "Unwetter", "extreme": "extremes Unwetter"}
LEVEL = "moderate"
EVERY_MIN = 10
EVERY_RANGE = (5, 60)


def _ts(iso: Any) -> float | None:
    with contextlib.suppress(TypeError, ValueError):
        return datetime.fromisoformat(str(iso)).timestamp()
    return None


def _when(ts: float | None, now: float, lang: str) -> str:
    """'18:00', 'tomorrow 04:00' / 'morgen 4 Uhr', or a weekday."""
    if ts is None:
        return ""
    t, today = datetime.fromtimestamp(ts), datetime.fromtimestamp(now).date()
    clock = f"{t.hour} Uhr" if lang == "de" and t.minute == 0 else f"{t.hour:02d}:{t.minute:02d}"
    if lang == "de" and t.minute:
        clock += " Uhr"
    if t.date() == today:
        return clock
    if t.date() == today + timedelta(days=1):
        return f"morgen {clock}" if lang == "de" else f"tomorrow {clock}"
    day = ("Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag", "Sonntag")[t.weekday()]
    if lang != "de":
        day = ("Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday")[t.weekday()]
    return f"{day} {clock}"


def normalise(raw: dict[str, Any], area: str, now: float) -> dict[str, Any]:
    """One Bright Sky alert in the form the robot uses (both languages, times as epoch seconds)."""
    event_en = str(raw.get("event_en") or "weather").lower()
    event_de = str(raw.get("event_de") or "Wetter").capitalize()
    onset, expires = _ts(raw.get("onset") or raw.get("effective")), _ts(raw.get("expires"))
    later = onset is not None and onset > now + 15 * 60
    span_en = (f"from {_when(onset, now, 'en')} " if later else "") + (
        f"until {_when(expires, now, 'en')}" if expires else ""
    )
    span_de = (f"ab {_when(onset, now, 'de')} " if later else "") + (
        f"bis {_when(expires, now, 'de')}" if expires else ""
    )
    said = area.split(" - ")[-1].strip() or area  # DWD's "Berl. - Lankwitz" said as "Lankwitz"
    return {
        "id": str(raw.get("alert_id") or raw.get("id")),
        "severity": raw.get("severity") if raw.get("severity") in LEVELS else "minor",
        "event": event_en,
        "event_de": event_de,
        "headline": raw.get("headline_en"),
        "headline_de": raw.get("headline_de"),
        "description": raw.get("description_en"),
        "description_de": raw.get("description_de"),
        "instruction": raw.get("instruction_en"),
        "instruction_de": raw.get("instruction_de"),
        "onset": raw.get("onset"),
        "expires": raw.get("expires"),
        "onset_ts": onset,
        "expires_ts": expires,
        "area": area,
        "span": {"en": span_en.strip(), "de": span_de.strip()},
        "spoken": {
            "en": f"Official weather warning for {said}: {event_en}, {span_en.strip()}.".replace(", .", "."),
            "de": f"Amtliche Wetterwarnung für {said}: {event_de}, {span_de.strip()}.".replace(", .", "."),
        },
    }


class WeatherAlerts:
    def __init__(
        self,
        weather: Any,
        settings_path: Path | None = None,
        fetch: Callable[..., Any] = _get,
        clock: Callable[[], float] = time.time,
    ) -> None:
        self._weather = weather  # llm/weather.py: where the robot is, and its coordinates
        self._path = settings_path
        self._fetch = fetch
        self._clock = clock
        self.enabled = True
        self.level = LEVEL
        self.every_min = EVERY_MIN
        self._announced: dict[str, float] = {}  # alert id -> when it expires (kept until then)
        self._all: list[dict[str, Any]] = []  # every active alert, any level
        self._handed: set[str] = set()  # handed to on_new in this run (said, or waiting to be)
        self.service = "not checked yet"
        self.checked_at: float | None = None
        with contextlib.suppress(OSError, ValueError, TypeError, AttributeError):
            if settings_path is not None:
                saved = json.loads(settings_path.read_text())
                self.enabled = bool(saved.get("enabled", True))
                if saved.get("level") in LEVELS:
                    self.level = saved["level"]
                if EVERY_RANGE[0] <= int(saved.get("every_min", EVERY_MIN)) <= EVERY_RANGE[1]:
                    self.every_min = int(saved.get("every_min", EVERY_MIN))
                self._announced = {str(k): float(v) for k, v in dict(saved.get("announced", {})).items()}

    def _save(self) -> None:
        if self._path is None:
            return
        now = self._clock()
        self._announced = {k: v for k, v in self._announced.items() if v > now}
        with contextlib.suppress(OSError):
            self._path.parent.mkdir(parents=True, exist_ok=True)
            self._path.write_text(
                json.dumps(
                    {
                        "enabled": self.enabled,
                        "level": self.level,
                        "every_min": self.every_min,
                        "announced": self._announced,
                    }
                )
            )

    # --- settings -------------------------------------------------------------------------------
    def set_enabled(self, on: bool) -> str:
        self.enabled = on
        self._save()
        return f"weather warnings {'on' if on else 'off'}"

    def set_level(self, level: str) -> str:
        if level not in LEVELS:
            return f"refused: level is one of {', '.join(LEVELS)}"
        self.level = level
        self._save()
        return f"weather warnings from level {level}"

    def set_every(self, minutes: int) -> str:
        if not EVERY_RANGE[0] <= minutes <= EVERY_RANGE[1]:
            return f"refused: {EVERY_RANGE[0]} to {EVERY_RANGE[1]} minutes"
        self.every_min = minutes
        self._save()
        return f"weather warnings checked every {minutes} minutes"

    # --- the warnings ---------------------------------------------------------------------------
    def check(self) -> list[dict[str, Any]]:
        """Fetch the warnings for where the robot is (blocking: run it in a thread)."""
        now = self._clock()
        here = self._weather._here()
        if not here:
            self.service = "the robot does not know where it is (profile places)"
            self._all = []
            return []
        place = self._weather.find(here)
        try:
            data = self._fetch(ALERTS_URL, {"lat": place["latitude"], "lon": place["longitude"]})
        except urllib.error.HTTPError as exc:
            if exc.code == 404:  # "Requested position is not covered by the DWD"
                self.service = "no warning service here (only Germany, DWD)"
                self._all = []
                return []
            raise
        area = str((data.get("location") or {}).get("name") or place.get("name") or here)
        self._all = [
            a
            for a in (normalise(raw, area, now) for raw in data.get("alerts") or [])
            if a["expires_ts"] is None or a["expires_ts"] > now
        ]
        self.service = "DWD"
        self.checked_at = now
        return self._all

    def active(self) -> list[dict[str, Any]]:
        """The active warnings at or above the chosen level, the most severe first."""
        if not self.enabled:
            return []
        now, top = self._clock(), LEVELS.index(self.level)
        found = [
            a
            for a in self._all
            if LEVELS.index(a["severity"]) >= top and (a["expires_ts"] is None or a["expires_ts"] > now)
        ]
        return sorted(found, key=lambda a: -LEVELS.index(a["severity"]))

    def pending(self) -> list[dict[str, Any]]:
        """Active warnings not said yet."""
        return [a for a in self.active() if a["id"] not in self._announced]

    def mark_announced(self, alert: dict[str, Any]) -> None:
        self._announced[alert["id"]] = float(alert.get("expires_ts") or self._clock() + 86400)
        self._save()

    def add_test(self, severity: str = "severe") -> dict[str, Any]:
        """A made-up warning for checking the announcement, the card and the status bar (30 minutes)."""
        now = self._clock()
        raw = {
            "alert_id": f"test-{int(now)}",
            "severity": severity if severity in LEVELS else "severe",
            "event_en": "storm gusts (test)",
            "event_de": "Sturmböen (Test)",
            "headline_en": "Test warning of storm gusts",
            "headline_de": "Testwarnung vor Sturmböen",
            "description_en": "This is a test. Storm gusts up to 85 km/h could occur.",
            "description_de": "Dies ist ein Test. Es können Sturmböen bis 85 km/h auftreten.",
            "instruction_en": "Nothing to do: it is only a test.",
            "instruction_de": "Nichts zu tun: es ist nur ein Test.",
            "onset": datetime.fromtimestamp(now).astimezone().isoformat(),
            "expires": datetime.fromtimestamp(now + 1800).astimezone().isoformat(),
        }
        here = self._weather._here() or "here"
        alert = normalise(raw, str(here).split(",")[0], now)
        self._all.append(alert)
        return alert

    def status_text(self, lang: str = "en") -> str | None:
        """For the body's status bar (15 characters): the most severe warning's event."""
        found = self.active()
        if not found:
            return None
        a = found[0]
        text = a["event_de"] if lang == "de" else a["event"].capitalize()
        return text[:15]

    def status(self) -> dict[str, Any]:
        return {
            "enabled": self.enabled,
            "level": self.level,
            "every_min": self.every_min,
            "service": self.service,
            "checked_at": self.checked_at,
            "active": [
                {k: a.get(k) for k in ("id", "severity", "event", "event_de", "headline", "span", "area")}
                for a in self.active()
            ],
            "all": len(self._all),
        }

    def describe(self) -> str:
        found = self.active()
        on = "on" if self.enabled else "off"
        state = f"{on}, from {self.level}, every {self.every_min} min; {self.service}"
        if not found:
            return f"weather warnings: {state}; none active at this level ({len(self._all)} in all)"
        lines = [f"- {a['severity']}: {a['event']} ({a['area']}), {a['span']['en']}" for a in found]
        return f"weather warnings: {state}\n" + "\n".join(lines)

    async def run(self, on_new: Callable[[dict[str, Any]], Awaitable[Any]]) -> None:
        """Check every few minutes; on_new(alert) for each new warning at the chosen level."""
        while True:
            if self.enabled:
                try:
                    await asyncio.to_thread(self.check)
                except Exception as exc:
                    self.service = f"cannot reach the warning service: {exc}"
                    log.info("weather warnings: %s", self.service)
                await self.deliver(on_new)
            await asyncio.sleep(self.every_min * 60)

    async def deliver(self, on_new: Callable[[dict[str, Any]], Awaitable[Any]]) -> None:
        for alert in self.pending():
            if alert["id"] in self._handed:
                continue
            self._handed.add(alert["id"])
            log.info("weather warning: %s %s (%s)", alert["severity"], alert["event"], alert["span"]["en"])
            with contextlib.suppress(Exception):
                await on_new(alert)
