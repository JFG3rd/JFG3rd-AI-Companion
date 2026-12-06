"""The head's power, from its `state` (2026-12-06).

The head lost power twice on a USB charger, for hours, with no crash: the reset reason afterwards was
"power on". It now reports its USB input, its own battery and the StackChan base's battery (`power` in
`state`). Here the Pi:
  - writes a reading each minute to `logs/head_power.csv` (one old copy kept, `.1`, at 1 MB);
  - warns when the USB input sags or goes away, and when it comes back;
  - logs the last reading when the head drops off, so a power cut shows what the supply did just before.
"""

from __future__ import annotations

import contextlib
import logging
import time
from datetime import datetime
from pathlib import Path
from typing import Any

log = logging.getLogger(__name__)

CSV_EVERY_S = 60.0
CSV_MAX_BYTES = 1_000_000
CSV_HEADER = "time,usb_mv,battery_mv,battery_pct,charging,base_mv,base_ma\n"
# A good supply gives 4.9-5.2 V at the head; this one read 4.49-4.69 V (2026-12-06). Hysteresis, so a
# reading hovering near the line does not flap: sagging below USB_LOW_MV, fine again from USB_OK_MV.
USB_LOW_MV = 4400
USB_OK_MV = 4600
USB_GONE_MV = 3000  # below this there is no USB input at all
FIELDS = ("usb_mv", "battery_mv", "battery_pct", "charging", "base_mv", "base_ma")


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

    def on_state(self, msg: dict[str, Any]) -> None:
        power = msg.get("power")
        if not isinstance(power, dict):
            return
        now = time.time()
        self.last, self.last_at = power, now
        self._watch_usb(power)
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
