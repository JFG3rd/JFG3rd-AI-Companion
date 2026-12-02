"""The weather tool Claude can call (M6, T2): Open-Meteo, free and without a key.

Only the place's name (to find it) and its coordinates (for the forecast) go to Open-Meteo.
The last result is kept for the weather card on the body (T3).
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
TIMEOUT_S = 8.0
KEEP_MIN = 30  # a forecast is reused this long (user, 2026-12-02: 30 minutes; set on the panel)
KEEP_RANGE = (1, 180)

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
        self._cache[key] = (time.monotonic(), result)
        self.last = result
        return result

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
        return json.dumps(slim, ensure_ascii=False), False
