"""Cards the Pi draws for the body (T3): kept under a random token; the body fetches each at the
size of its card area as raw RGB565 (no decoder needed on the body):

    GET /card/<token>?w=377&h=532   ->   w*h*2 bytes, LVGL RGB565, little-endian, rows top down

Served by the device server (the body's own port). A token is hard to guess and lives an hour.
"""

from __future__ import annotations

import logging
import re
import secrets
import time
from collections.abc import Callable
from typing import Any

from companion.cards.weather import rgb565

log = logging.getLogger(__name__)

PATH = re.compile(r"^/card/([A-Za-z0-9_-]{8,40})$")
MAX_SIDE = 1024
KEEP_S = 3600.0
MAX_CARDS = 16


class CardStore:
    def __init__(self) -> None:
        self._cards: dict[str, tuple[float, Callable[[int, int], Any]]] = {}
        self._cache: dict[tuple[str, int, int], bytes] = {}

    def add(self, draw: Callable[[int, int], Any]) -> str:
        """Keep a card (draw(width, height) -> a Pillow image); returns its path for display_show."""
        now = time.monotonic()
        self._cards = {t: c for t, c in self._cards.items() if now - c[0] < KEEP_S}
        while len(self._cards) >= MAX_CARDS:
            del self._cards[next(iter(self._cards))]
        token = secrets.token_urlsafe(12)
        self._cards[token] = (now, draw)
        self._cache = {k: v for k, v in self._cache.items() if k[0] in self._cards}
        return f"/card/{token}"

    def pixels(self, path: str, width: int, height: int) -> bytes | None:
        """The card at that size as RGB565, or None (unknown, expired or a bad size)."""
        m = PATH.match(path)
        if m is None or not (0 < width <= MAX_SIDE and 0 < height <= MAX_SIDE):
            return None
        token = m.group(1)
        card = self._cards.get(token)
        if card is None or time.monotonic() - card[0] >= KEEP_S:
            return None
        key = (token, width, height)
        if key not in self._cache:
            started = time.monotonic()
            self._cache[key] = rgb565(card[1](width, height))
            log.info("card %dx%d drawn in %.2f s", width, height, time.monotonic() - started)
        return self._cache[key]
