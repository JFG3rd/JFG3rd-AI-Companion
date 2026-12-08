"""The weather tool Claude can call (M6, T2): Open-Meteo, free and without a key.

Only the place's name (to find it) and its coordinates (for the forecast) go to Open-Meteo.
The last result is kept for the weather card on the body (T3). Since 2026-12-08 also the air
quality and pollen (Open-Meteo's air-quality API, Europe), and ``spoken()``: the weather said by
the robot itself, without Claude ("what's the weather?").
"""

from __future__ import annotations

import asyncio
import contextlib
import json
import logging
import time
import urllib.parse
import urllib.request
from collections.abc import Callable
from pathlib import Path
from typing import Any

log = logging.getLogger(__name__)

GEO_URL = "https://geocoding-api.open-meteo.com/v1/search"
FORECAST_URL = "https://api.open-meteo.com/v1/forecast"
AIR_URL = "https://air-quality-api.open-meteo.com/v1/air-quality"
TIMEOUT_S = 8.0
# A forecast is reused this long (user, 2026-12-02: 30 minutes; 2026-12-08: "at least an hour, adjustable").
KEEP_MIN = 60
KEEP_RANGE = (5, 360)
POLLEN = ("alder", "birch", "grass", "mugwort", "ragweed")
POLLEN_DE = {"alder": "Erle", "birch": "Birke", "grass": "Gräser", "mugwort": "Beifuß", "ragweed": "Ambrosia"}
# grains/m³ from which a pollen count is "high" (grass pollen bothers at lower counts) and "moderate"
POLLEN_HIGH = {"grass": 50.0}
POLLEN_HIGH_DEFAULT = 100.0
POLLEN_MODERATE = 20.0
AQI_LEVELS = (
    (20, "good", "gut"), (40, "fair", "ordentlich"), (60, "moderate", "mäßig"), (80, "poor", "schlecht"),
    (100, "very poor", "sehr schlecht"), (10**9, "extremely poor", "extrem schlecht"),
)  # fmt: skip

# WMO weather codes (Open-Meteo's weather_code).
CODES = {
    0: "clear sky", 1: "mainly clear", 2: "partly cloudy", 3: "overcast", 45: "fog", 48: "freezing fog",
    51: "light drizzle", 53: "drizzle", 55: "heavy drizzle", 56: "freezing drizzle",
    57: "heavy freezing drizzle",
    61: "light rain", 63: "rain", 65: "heavy rain", 66: "freezing rain", 67: "heavy freezing rain",
    71: "light snow", 73: "snow", 75: "heavy snow", 77: "snow grains", 80: "light showers", 81: "showers",
    82: "heavy showers", 85: "snow showers", 86: "heavy snow showers", 95: "thunderstorm",
    96: "thunderstorm with hail", 99: "thunderstorm with heavy hail",
}  # fmt: skip

TOOL = {
    "name": "get_weather",
    "description": (
        "The current weather and the forecast (next hours and days) for a place. Use it whenever the person "
        "asks about the weather, the temperature, rain, snow, wind, or what to wear outside. Without a place "
        "it gives the weather where the robot is now. Temperatures are in degrees Celsius and wind in km/h; "
        "convert if the person prefers other units."
    ),
    "input_schema": {
        "type": "object",
        "properties": {
            "place": {
                "type": "string",
                "description": "A city, optionally with its country, e.g. 'Hamburg, Germany'. Leave it out "
                "for where the robot is now.",
            },
            "days": {"type": "integer", "minimum": 1, "maximum": 7, "description": "Days of forecast (3)."},
        },
        "additionalProperties": False,
    },
    "eager_input_streaming": True,
}


class WeatherError(RuntimeError):
    pass


def _get(url: str, params: dict[str, Any]) -> Any:
    full = f"{url}?{urllib.parse.urlencode(params)}"
    req = urllib.request.Request(full, headers={"User-Agent": "ai-companion-robot"})
    with urllib.request.urlopen(req, timeout=TIMEOUT_S) as r:
        return json.loads(r.read().decode())


def describe(code: Any) -> str:
    return CODES.get(int(code), f"weather code {code}") if isinstance(code, int | float) else "unknown"


class Weather:
    def __init__(
        self,
        here: Callable[[], str | None] = lambda: None,
        fetch: Callable[..., Any] = _get,
        settings_path: Path | None = None,
    ) -> None:
        self._here = here  # the city where the robot is (profile.py)
        self._settings_path = settings_path
        self.keep_min = KEEP_MIN
        with contextlib.suppress(OSError, ValueError, TypeError, AttributeError):
            if settings_path is not None:
                keep = int(json.loads(settings_path.read_text()).get("keep_min", KEEP_MIN))
                if KEEP_RANGE[0] <= keep <= KEEP_RANGE[1]:
                    self.keep_min = keep
        self._fetch = fetch
        self.alerts: Callable[[], list[dict[str, Any]]] | None = None  # active warnings (weather_alerts.py)
        self._places: dict[str, dict[str, Any]] = {}
        self._cache: dict[tuple[str, int], tuple[float, dict[str, Any]]] = {}
        self.last: dict[str, Any] | None = None  # the last forecast, for the body's card (T3)

    def find(self, place: str) -> dict[str, Any]:
        """A place's coordinates, country and time zone (Open-Meteo's geocoding; kept in memory)."""
        key = " ".join(place.lower().split())
        if key in self._places:
            return self._places[key]
        name, _, country = (x.strip() for x in place.partition(","))
        data = self._fetch(GEO_URL, {"name": name, "count": 10, "language": "en", "format": "json"})
        results = data.get("results") or []
        if country:
            c = country.lower()
            results = [
                r
                for r in results
                if c in (str(r.get("country", "")).lower(), str(r.get("country_code", "")).lower())
            ] or results
        if not results:
            raise WeatherError(f"no place called {place!r} was found")
        r = results[0]
        found = {
            "name": r.get("name", name),
            "region": r.get("admin1"),
            "country": r.get("country"),
            "country_code": r.get("country_code"),
            "latitude": r["latitude"],
            "longitude": r["longitude"],
            "timezone": r.get("timezone"),
        }
        self._places[key] = found
        return found

    def forecast(self, place: str | None = None, days: int = 3) -> dict[str, Any]:
        where = place or self._here()
        if not where:
            raise WeatherError("the robot does not know where it is: ask the person for a city")
        days = max(1, min(7, int(days)))
        key = (" ".join(where.lower().split()), days)
        cached = self._cache.get(key)
        if cached and time.monotonic() - cached[0] < self.keep_min * 60:
            self.last = cached[1]
            return cached[1]
        p = self.find(where)
        data = self._fetch(
            FORECAST_URL,
            {
                "latitude": p["latitude"],
                "longitude": p["longitude"],
                "current": "temperature_2m,apparent_temperature,weather_code,wind_speed_10m,precipitation,"
                "relative_humidity_2m,is_day",
                "hourly": "temperature_2m,precipitation_probability,weather_code",
                "daily": "weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max,"
                "sunrise,sunset",
                "timezone": "auto",
                "forecast_days": days,
                "forecast_hours": 12,
            },
        )
        cur, hourly, daily = data.get("current", {}), data.get("hourly", {}), data.get("daily", {})
        result = {
            "place": ", ".join(x for x in (p["name"], p.get("region"), p.get("country")) if x),
            "local_time": cur.get("time"),
            "now": {
                "temperature_c": cur.get("temperature_2m"),
                "feels_like_c": cur.get("apparent_temperature"),
                "sky": describe(cur.get("weather_code")),
                "code": cur.get("weather_code"),
                "is_day": bool(cur.get("is_day", 1)),
                "wind_kmh": cur.get("wind_speed_10m"),
                "precipitation_mm": cur.get("precipitation"),
                "humidity_pct": cur.get("relative_humidity_2m"),
            },
            "next_hours": [
                {"time": t[-5:], "temperature_c": temp, "rain_chance_pct": rain, "sky": describe(code),
                 "code": code}
                for t, temp, rain, code in zip(
                    hourly.get("time", []),
                    hourly.get("temperature_2m", []),
                    hourly.get("precipitation_probability", []),
                    hourly.get("weather_code", []),
                    strict=False,
                )
            ],
            "days": [
                {"date": d, "sky": describe(code), "code": code, "min_c": lo, "max_c": hi,
                 "rain_chance_pct": rain, "sunrise": (rise or "")[-5:], "sunset": (sets or "")[-5:]}
                for d, code, lo, hi, rain, rise, sets in zip(
                    daily.get("time", []), daily.get("weather_code", []), daily.get("temperature_2m_min", []),
                    daily.get("temperature_2m_max", []), daily.get("precipitation_probability_max", []),
                    daily.get("sunrise", []), daily.get("sunset", []), strict=False,
                )
            ],
        }  # fmt: skip
        result["air"] = self._air(p)
        self._cache[key] = (time.monotonic(), result)
        self.last = result
        return result

    def _air(self, p: dict[str, Any]) -> dict[str, Any] | None:
        """The air quality index and pollen now (Europe; pollen only in season); None if unavailable."""
        try:
            data = self._fetch(
                AIR_URL,
                {
                    "latitude": p["latitude"],
                    "longitude": p["longitude"],
                    "current": "european_aqi,pm2_5," + ",".join(f"{k}_pollen" for k in POLLEN),
                    "timezone": "auto",
                },
            )
        except Exception as exc:  # the forecast is what matters: the air is extra
            log.info("weather: no air quality: %s", exc)
            return None
        cur = data.get("current") or {}
        aqi = cur.get("european_aqi")
        pollen = {
            k: float(v) for k in POLLEN if isinstance(v := cur.get(f"{k}_pollen"), int | float) and v > 0
        }
        return {
            "aqi": aqi,
            "aqi_level": aqi_level(aqi, "en"),
            "pm2_5": cur.get("pm2_5"),
            "pollen": pollen,
            "pollen_high": [k for k, v in pollen.items() if v >= POLLEN_HIGH.get(k, POLLEN_HIGH_DEFAULT)],
            "pollen_moderate": [
                k for k, v in pollen.items() if POLLEN_MODERATE <= v < POLLEN_HIGH.get(k, POLLEN_HIGH_DEFAULT)
            ],
        }

    def spoken(self, lang: str = "en", day: int = 0, air: bool = False) -> str:
        """The weather where the robot is, said without Claude: now and today (day 0) or tomorrow
        (day 1), or the air and pollen; any active warning first. Raises WeatherError."""
        w = self.forecast(None, 3)
        warnings = self.alerts() if self.alerts is not None else []
        return spoken_summary(w, lang, day, warnings, air)

    def set_keep(self, minutes: int) -> str:
        """How long a forecast is reused (minutes)."""
        if not KEEP_RANGE[0] <= minutes <= KEEP_RANGE[1]:
            return f"refused: {KEEP_RANGE[0]} to {KEEP_RANGE[1]} minutes"
        self.keep_min = minutes
        if self._settings_path is not None:
            self._settings_path.parent.mkdir(parents=True, exist_ok=True)
            self._settings_path.write_text(json.dumps({"keep_min": minutes}))
        return f"the weather is kept for {minutes} minutes"

    async def run(self, args: Any) -> tuple[str, bool]:
        """The tool call: (result text for Claude, is_error)."""
        if not isinstance(args, dict) or not set(args) <= {"place", "days"}:
            return json.dumps({"INVALID_JSON": json.dumps(args, default=str)}), True
        place, days = args.get("place"), args.get("days", 3)
        if (place is not None and not isinstance(place, str)) or not isinstance(days, int):
            return json.dumps({"INVALID_JSON": json.dumps(args, default=str)}), True
        try:
            result = await asyncio.to_thread(self.forecast, place or None, days)
        except WeatherError as exc:
            return f"Error: {exc}", True
        except Exception as exc:
            log.warning("weather: %s", exc)
            return "Error: the weather service cannot be reached right now", True
        slim = {**result, "now": {k: v for k, v in result["now"].items() if k != "code"}}
        slim["next_hours"] = [{k: v for k, v in h.items() if k != "code"} for h in result["next_hours"]]
        slim["days"] = [{k: v for k, v in d.items() if k != "code"} for d in result["days"]]
        if self.alerts is not None and place is None:
            slim["official_warnings"] = [
                {k: a.get(k) for k in ("severity", "event", "headline", "onset", "expires", "instruction")}
                for a in self.alerts()
            ]
        return json.dumps(slim, ensure_ascii=False), False


def aqi_level(aqi: Any, lang: str = "en") -> str | None:
    """The European air quality index in words (good ... extremely poor)."""
    if not isinstance(aqi, int | float):
        return None
    for top, en, de in AQI_LEVELS:
        if aqi < top:
            return de if lang == "de" else en
    return None


def _n(value: Any) -> str:
    return "?" if value is None else str(round(float(value)))


def _sky(text: str, lang: str) -> str:
    if lang != "de":
        return text
    from companion.cards.weather import SKY_DE  # the card's German names

    return SKY_DE.get(text, text)


def spoken_summary(
    w: dict[str, Any],
    lang: str = "en",
    day: int = 0,
    warnings: list[dict[str, Any]] | None = None,
    air: bool = False,
) -> str:
    """A few short sentences from a forecast (Weather.forecast()), English or German."""
    de = lang == "de"
    place = str(w.get("place", "")).split(",")[0]
    parts: list[str] = []
    if warnings:  # one sentence for all of them: "Weather warning: frost and icy surfaces, until ..."
        events = [str(a.get("event_de") if de else a.get("event")) for a in warnings]
        joined = (" und " if de else " and ").join(dict.fromkeys(events))
        span = (warnings[0].get("span") or {}).get("de" if de else "en", "")
        head = "Wetterwarnung" if de else "Weather warning"
        parts.append(f"{head}: {joined}" + (f", {span}." if span else "."))
    if air:
        info = w.get("air")
        if not info:
            parts.append(
                "Zur Luft habe ich gerade keine Werte." if de else "I have no air quality figures right now."
            )
            return " ".join(parts)
        level = aqi_level(info.get("aqi"), lang)
        if level:
            parts.append(f"Die Luft in {place} ist {level}." if de else f"The air in {place} is {level}.")

        def names(ks: list[str]) -> str:
            return ", ".join(POLLEN_DE[k] if de else k for k in ks)

        if info.get("pollen_high"):
            parts.append(
                f"Viel Pollen: {names(info['pollen_high'])}."
                if de
                else f"High pollen: {names(info['pollen_high'])}."
            )
        elif info.get("pollen_moderate"):
            parts.append(
                f"Etwas Pollen: {names(info['pollen_moderate'])}."
                if de
                else f"Some pollen: {names(info['pollen_moderate'])}."
            )
        else:
            parts.append("Kaum Pollen in der Luft." if de else "Hardly any pollen in the air.")
        return " ".join(parts)
    days = w.get("days") or []
    if day == 0:
        now = w.get("now") or {}
        t, feels = now.get("temperature_c"), now.get("feels_like_c")
        sky = _sky(str(now.get("sky", "")), lang)
        if de:
            line = f"In {place} sind es {_n(t)} Grad, {sky}"
            if feels is not None and abs(float(feels) - float(t or 0)) >= 2:
                line += f", gefühlt {_n(feels)}"
        else:
            line = f"In {place} it's {_n(t)} degrees and {sky}"
            if feels is not None and abs(float(feels) - float(t or 0)) >= 2:
                line += f", feels like {_n(feels)}"
        parts.append(line + ".")
    if len(days) > day:
        d = days[day]
        rain = d.get("rain_chance_pct")
        when = ("Heute" if day == 0 else "Morgen") if de else ("Today" if day == 0 else "Tomorrow")
        if de:
            line = f"{when} zwischen {_n(d.get('min_c'))} und {_n(d.get('max_c'))} Grad"
            if day == 1:
                line += f", {_sky(str(d.get('sky', '')), lang)}"
            if rain:
                line += f", Regenwahrscheinlichkeit {rain} Prozent"
        else:
            line = f"{when} between {_n(d.get('min_c'))} and {_n(d.get('max_c'))} degrees"
            if day == 1:
                line += f", {_sky(str(d.get('sky', '')), lang)}"
            if rain:
                line += f", {rain} percent chance of rain"
        parts.append(line + ".")
    info = w.get("air") or {}
    if day == 0 and info.get("pollen_high"):
        names = ", ".join(POLLEN_DE[k] if de else k for k in info["pollen_high"])
        parts.append(f"Viel Pollen: {names}." if de else f"High pollen: {names}.")
    return " ".join(parts)
