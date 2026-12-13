"""The head's power, from its `state` (2026-12-06).

The head lost power twice on a USB charger, for hours, with no crash: the reset reason afterwards was
"power on". It now reports its USB input, its own battery and the StackChan base's battery (`power` in
`state`). Here the Pi:
  - writes a reading each minute to `logs/head_power.csv` (one old copy kept, `.1`, at 1 MB);
  - warns when the USB input sags or goes away, and when it comes back;
  - logs the last reading when the head drops off, so a power cut shows what the supply did just before;
  - tells you (user, 2026-12-06): USB gone for a minute -> `on_alert("lost")` (the robot says it runs on
    battery, the body's status bar shows "On battery"), the battery nearly empty -> "low", USB back after
    that -> "back". Each is said once per outage; the status bar stays while it lasts.
  - the battery running down although USB is there (2026-12-13: the charger stuck at 4.41 V, the head ran
    from 100 % to empty in three hours and went off; 12-09 the same): the base's battery giving 100 mA or
    more on average over 5 minutes -> "drain" (said, the status bar shows "Not charging"), the battery
    nearly empty -> "low" as on battery, charging again (the average under 30 mA) -> "charging". An
    average: the first version wanted every reading at 100 mA, short dips restarted it and it spoke 1.5 h
    late, at 22 %. With a working supply the base gives 100 mA in fewer than 1 reading in 3000.
"""

from __future__ import annotations

import contextlib
import logging
import time
from collections import deque
from collections.abc import Callable
from datetime import datetime
from pathlib import Path
from typing import Any

log = logging.getLogger(__name__)

CSV_EVERY_S = 60.0
CSV_MAX_BYTES = 1_000_000
CSV_HEADER = "time,usb_mv,battery_mv,battery_pct,charging,base_mv,base_ma\n"
# The USB cable goes into the StackChan base, which passes the power on to the CoreS3: from a 5.1 V
# supply the CoreS3 reads 4.5-4.7 V (2026-12-06). Hysteresis, so dips while the servos move do not
# flap: sagging below USB_LOW_MV, fine again from USB_OK_MV.
USB_LOW_MV = 4200
USB_OK_MV = 4400
USB_GONE_MV = 3000  # below this there is no USB input at all
LOST_AFTER_S = 60.0  # USB gone this long: tell the user (a plug swap or a charger renegotiating is shorter)
LOW_BATTERY_MV = 3550  # the battery nearly empty (a Li-ion cell; the head ran down from 4.19 V) ...
LOW_BATTERY_PCT = 30  # ... and its charge this low, if reported: under the servos' load the voltage alone
# fell below LOW_BATTERY_MV at 58-70 % (2026-12-13)
DRAIN_MA = 100  # the base's battery giving this much (base_ma > 0 = discharging) ...
DRAIN_AFTER_S = 300.0  # ... on average over this long, with USB there: the supply does not carry the head
CHARGING_MA = 30  # an average below this: the battery is no longer draining
# What the robot says (once each per outage).
ALERTS = {
    "lost": {
        "en": "My power is off. I'm running on battery. Please check my charger.",
        "de": "Mein Strom ist weg. Ich laufe mit dem Akku. Bitte prüf mein Ladegerät.",
    },
    "low": {
        "en": "My battery is almost empty. Please plug me in.",
        "de": "Mein Akku ist fast leer. Bitte schließ mich an.",
    },
    "back": {
        "en": "My power is back. Thank you.",
        "de": "Mein Strom ist wieder da. Danke.",
    },
    "drain": {
        "en": "My battery is running down although I'm plugged in. Please check my charger, "
        "or plug it into another socket.",
        "de": "Mein Akku wird leer, obwohl ich angeschlossen bin. Bitte prüf mein Ladegerät "
        "oder steck es woanders ein.",
    },
    "charging": {
        "en": "I'm charging again. Thank you.",
        "de": "Ich lade wieder. Danke.",
    },
}
FIELDS = ("usb_mv", "battery_mv", "battery_pct", "charging", "base_mv", "base_ma")


def _low(power: dict[str, Any]) -> bool:
    """The battery nearly empty: its voltage low, and its charge too when the head reports it."""
    mv, pct = power.get("battery_mv"), power.get("battery_pct")
    if not isinstance(mv, int) or mv >= LOW_BATTERY_MV:
        return False
    return not isinstance(pct, int) or pct <= LOW_BATTERY_PCT


def describe(power: dict[str, Any]) -> str:
    """'USB 5.01 V, battery 4.10 V 87 % charging, base 7.40 V -120 mA' (what is known)."""
    parts = []
    if isinstance(power.get("usb_mv"), int):
        parts.append(f"USB {power['usb_mv'] / 1000:.2f} V")
    if isinstance(power.get("battery_mv"), int):
        text = f"battery {power['battery_mv'] / 1000:.2f} V"
        if isinstance(power.get("battery_pct"), int):
            text += f" {power['battery_pct']} %"
        if isinstance(power.get("charging"), bool):
            text += " charging" if power["charging"] else " not charging"
        parts.append(text)
    if isinstance(power.get("base_mv"), int):
        parts.append(f"base {power['base_mv'] / 1000:.2f} V {power.get('base_ma', 0)} mA")
    return ", ".join(parts) or "no readings"


class HeadPower:
    def __init__(self, csv_path: Path | None) -> None:
        self._path = csv_path  # None: no history (tests)
        self.last: dict[str, Any] | None = None
        self.last_at: float | None = None  # time.time() of the last reading
        self._csv_at = 0.0
        self._usb_state = "unknown"  # "ok" | "low" | "gone" | "unknown"
        # Called with "lost", "low" or "back" and the reading (assistant.py: speaks, the status bar).
        self.on_alert: Callable[[str, dict[str, Any]], None] | None = None
        self._gone_since: float | None = None  # monotonic time USB went away
        self.on_battery = False  # "lost" was told and USB is not back yet (kept while the head is off)
        self._low_told = False
        self._drain_since: float | None = None  # monotonic time of the first reading in the window
        self._drain_ma: deque[tuple[float, int]] = deque()  # (monotonic, base_ma), the last DRAIN_AFTER_S
        self.draining = False  # "drain" was told: the battery runs down with USB there

    def status_text(self) -> str | None:
        """The body's status bar while the head runs on battery (at most 15 bytes), else None."""
        if self.draining and not self.on_battery:
            return "Not charging"
        if not self.on_battery:
            return None
        mv = (self.last or {}).get("battery_mv")
        return f"On battery {mv / 1000:.1f}V" if isinstance(mv, int) else "On battery"

    def on_state(self, msg: dict[str, Any]) -> None:
        power = msg.get("power")
        if not isinstance(power, dict):
            return
        now = time.time()
        self.last, self.last_at = power, now
        self._watch_usb(power)
        self._watch_battery(power)
        if now - self._csv_at >= CSV_EVERY_S:
            self._csv_at = now
            self._write(power, now)

    def on_disconnect(self) -> None:
        if self.last is None or self.last_at is None:
            return
        age = time.time() - self.last_at
        log.warning(
            "the head dropped off; its last power reading (%.0f s before): %s", age, describe(self.last)
        )
        self.last = self.last_at = None
        self._usb_state = "unknown"
        self._drain_since = None  # a new window after the head is back
        self._drain_ma.clear()

    def _watch_usb(self, power: dict[str, Any]) -> None:
        usb = power.get("usb_mv")
        if not isinstance(usb, int):
            return
        if usb < USB_GONE_MV:
            state = "gone"
        elif usb < USB_LOW_MV or (self._usb_state in ("low", "gone") and usb < USB_OK_MV):
            state = "low"
        else:
            state = "ok"
        if state == self._usb_state:
            return
        before, self._usb_state = self._usb_state, state
        if state == "gone":
            log.warning("the head's USB power is gone: %s", describe(power))
        elif state == "low":
            log.warning("the head's USB power is sagging: %s", describe(power))
        elif before != "unknown":
            log.info("the head's USB power is back: %s", describe(power))

    def _watch_battery(self, power: dict[str, Any]) -> None:
        usb = power.get("usb_mv")
        if not isinstance(usb, int):
            return
        mono = time.monotonic()
        if usb >= USB_GONE_MV:
            self._gone_since = None
            if self.on_battery:
                self.on_battery, self._low_told = False, False
                self._alert("back", power)
            self._watch_drain(power, mono)
            if self.draining and not self._low_told and _low(power):
                self._low_told = True
                self._alert("low", power)
            return
        self._drain_since = None
        self._drain_ma.clear()
        if self._gone_since is None:
            self._gone_since = mono
        if not self.on_battery and mono - self._gone_since >= LOST_AFTER_S:
            self.on_battery = True
            self._alert("lost", power)
        if self.on_battery and not self._low_told and _low(power):
            self._low_told = True
            self._alert("low", power)

    def _watch_drain(self, power: dict[str, Any], mono: float) -> None:
        """USB is there: is the battery running down all the same?"""
        ma = power.get("base_ma")
        if not isinstance(ma, int):
            return
        if self._drain_since is None:
            self._drain_since = mono
        self._drain_ma.append((mono, ma))
        while self._drain_ma and mono - self._drain_ma[0][0] > DRAIN_AFTER_S:
            self._drain_ma.popleft()
        if mono - self._drain_since < DRAIN_AFTER_S:
            return  # not a full window yet
        mean = sum(m for _, m in self._drain_ma) / len(self._drain_ma)
        if not self.draining and mean >= DRAIN_MA:
            self.draining = True
            self._alert("drain", power)
        elif self.draining and mean < CHARGING_MA:
            self.draining, self._low_told = False, False
            self._alert("charging", power)

    def _alert(self, kind: str, power: dict[str, Any]) -> None:
        log.warning("head power alert: %s (%s)", kind, describe(power))
        if self.on_alert is None:
            return
        try:
            self.on_alert(kind, power)
        except Exception:  # never take the head's session down for this
            log.exception("power alert handler failed")

    def _write(self, power: dict[str, Any], now: float) -> None:
        if self._path is None:
            return
        try:
            self._path.parent.mkdir(parents=True, exist_ok=True)
            if self._path.exists() and self._path.stat().st_size > CSV_MAX_BYTES:
                with contextlib.suppress(OSError):
                    self._path.replace(self._path.with_suffix(self._path.suffix + ".1"))
            new = not self._path.exists()
            values = []
            for name in FIELDS:
                value = power.get(name)
                if isinstance(value, bool):
                    values.append("1" if value else "0")
                elif isinstance(value, int):
                    values.append(str(value))
                else:
                    values.append("")
            stamp = datetime.fromtimestamp(now).isoformat(timespec="seconds")
            with self._path.open("a") as f:
                if new:
                    f.write(CSV_HEADER)
                f.write(f"{stamp},{','.join(values)}\n")
        except OSError as exc:
            log.warning("head power history not written: %s", exc)
