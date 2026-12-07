"""The head's Wi-Fi access point (stackchan/head_wifi.py): status, pinning, the command."""

from __future__ import annotations

import json

import pytest

from companion.cli import CommandError, parse_command
from companion.stackchan import head_wifi

STATUS = {"wifi_bssid": "02:00:00:00:00:01", "wifi_channel": 11, "rssi": -45, "wifi_ap_pin": ""}


def getter(status):
    def get(url, timeout):
        return (200, json.dumps(status).encode()) if url.endswith("/api/status") else (404, b"")

    return get


async def test_status_and_describe():
    s = await head_wifi.status("https://head", getter(STATUS))
    assert s == {"bssid": "02:00:00:00:00:01", "channel": 11, "rssi": -45, "pin": ""}
    assert "not pinned" in head_wifi.describe(s)
    assert "on it" in head_wifi.describe({**s, "pin": "02:00:00:00:00:01"})
    assert "NOT on it" in head_wifi.describe({**s, "pin": "02:00:00:00:00:02"})
    old = await head_wifi.status("https://head", getter({"wifi_bssid": "x", "wifi_channel": 1, "rssi": -50}))
    assert "update the head" in head_wifi.describe(old)
    assert head_wifi.describe(await head_wifi.status(None)) == "the head is not connected"


async def test_pin_here_auto_and_typed():
    sent = []

    def post(url, data, timeout):
        sent.append((url, data))
        return 200, b"Pinned."

    get = getter(STATUS)
    assert await head_wifi.pin("https://head", "here", get, post) == "pinned the head to 02:00:00:00:00:01"
    assert (
        await head_wifi.pin("https://head", "auto", get, post) == "the head joins the strongest access point"
    )
    await head_wifi.pin("https://head", "02:00:00:00:00:02", get, post)
    assert sent == [
        ("https://head/api/network/ap", {"bssid": "02:00:00:00:00:01"}),
        ("https://head/api/network/ap", {"bssid": ""}),
        ("https://head/api/network/ap", {"bssid": "02:00:00:00:00:02"}),
    ]
    assert (await head_wifi.pin("https://head", "nope", get, post)).startswith("refused")
    assert "update" in await head_wifi.pin("https://head", "auto", get, lambda u, d, t: (404, b""))
    assert await head_wifi.pin(None, "auto") == "the head is not connected"


def test_the_command():
    assert parse_command("wifi head").args == ("status",)
    assert parse_command("wifi head pin HERE").args == ("pin", "here")
    assert parse_command("wifi head pin 02:00:00:00:00:01").args == ("pin", "02:00:00:00:00:01")
    for bad in ("wifi", "wifi head pin", "wifi head pin 1c:ed", "wifi body"):
        with pytest.raises(CommandError):
            parse_command(bad)
