"""The head's Wi-Fi access point (2026-12-07).

The home network is a mesh: several access points with one name. The head joins the strongest unless it is
pinned to one (the user: it belongs on the FRITZ!Repeater 6000); pinned, it joins that one when it is in
range, else the strongest, and goes back to it when it returns (the head's WebSocketBridge). Here the Pi
reads the head's /api/status and sets the pin (POST /api/network/ap), for `wifi head` and the panel.
"""

from __future__ import annotations

import asyncio
import json
import re
from typing import Any

from companion.stackchan import device_web

BSSID = re.compile(r"^[0-9A-Fa-f]{2}(:[0-9A-Fa-f]{2}){5}$")
Getter = Any  # device_web.get
Poster = Any  # device_web.post


async def status(base: str | None, get: Getter = device_web.get) -> dict[str, Any] | None:
    """{bssid, channel, rssi, pin} from the head, or None (not connected, no answer)."""
    if base is None:
        return None
    code, body = await asyncio.to_thread(get, f"{base}/api/status", 4.0)
    if code != 200:
        return None
    try:
        s = json.loads(body)
    except ValueError:
        return None
    return {
        "bssid": s.get("wifi_bssid") or "",
        "channel": s.get("wifi_channel") or 0,
        "rssi": s.get("rssi"),
        "pin": s.get("wifi_ap_pin"),  # None: an older firmware (no pinning)
    }


def describe(s: dict[str, Any] | None) -> str:
    if s is None:
        return "the head is not connected"
    where = f"access point {s['bssid'] or '?'} (channel {s['channel']}, {s['rssi']} dBm)"
    if s["pin"] is None:
        return f"{where}; this firmware cannot pin an access point (update the head)"
    if not s["pin"]:
        return f"{where}; not pinned: it joins the strongest"
    if s["pin"].upper() == s["bssid"].upper():
        return f"{where}; pinned to {s['pin']}, on it"
    return f"{where}; pinned to {s['pin']}, NOT on it now (it goes back when it is in range)"


async def pin(
    base: str | None, what: str, get: Getter = device_web.get, post: Poster = device_web.post
) -> str:
    """what: a BSSID, "here" (the access point it is on now) or "auto" (the strongest)."""
    if base is None:
        return "the head is not connected"
    if what == "auto":
        bssid = ""
    elif what == "here":
        s = await status(base, get)
        if s is None or not s["bssid"]:
            return "the head's access point is not known"
        bssid = s["bssid"]
    elif BSSID.match(what):
        bssid = what.upper()
    else:
        return "refused: give an access point like AA:BB:CC:DD:EE:FF, here or auto"
    code, body = await asyncio.to_thread(post, f"{base}/api/network/ap", {"bssid": bssid}, 6.0)
    if code == 404:
        return "refused: this head firmware cannot pin an access point (update it)"
    if code == 0:
        return "no answer from the head"
    if code != 200:
        return f"refused: {body.decode(errors='replace') or f'HTTP {code}'}"
    return f"pinned the head to {bssid}" if bssid else "the head joins the strongest access point"
