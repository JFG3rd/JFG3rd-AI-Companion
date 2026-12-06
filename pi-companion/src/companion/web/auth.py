"""One login for Companion Control, the head's page and the body's page (M1.4, 2026-12-05).

The Pi owns the password (only a PBKDF2-SHA256 hash is kept) and a signing key, both in
``SecretStore`` (``state/secrets.json``, mode 600). It sends them to the paired devices
(``auth_config``, over the authenticated TLS link only), so each of the three sites checks the
password and the tokens itself, with or without the Pi.

Tokens (the same format in shared/firmware/WebAuth, so any site accepts another site's):

- session cookie ``s1.<gen>.<expiry>.<nonce>.<mac>``
- ticket         ``t1.<gen>.<expiry>.<nonce>.<host>.<mac>``  (one site to another, 60 s, once)

``mac`` = the first 16 bytes (hex) of HMAC-SHA256(key, everything before the last dot).
``gen`` goes up with *Log out everywhere*, which makes a new key and so ends every session.
"""

from __future__ import annotations

import hashlib
import hmac
import logging
import secrets
import time
from collections import deque
from collections.abc import Callable
from dataclasses import dataclass
from typing import Literal
from urllib.parse import quote

from companion.secret_store import SecretStore

log = logging.getLogger(__name__)

COOKIE = "jfg_session"
SESSION_DAYS = 30
TICKET_S = 60
ROUNDS = 10_000  # the devices check it too (~0.1 s there)
MIN_PASSWORD = 8
LOCK_AFTER = 5
LOCK_S = 30.0
NONCES_KEPT = 32
MAC_HEX = 32

HASH_NAME = "web_password_hash"
KEY_NAME = "web_auth_key"
GEN_NAME = "web_auth_gen"

ROLES = ("panel", "head", "body")
_ALPHABET = "abcdefghjkmnpqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789"

Check = Literal["ok", "wrong", "wait"]


def hash_password(password: str, salt: bytes | None = None, rounds: int = ROUNDS) -> str:
    salt = salt or secrets.token_bytes(16)
    digest = hashlib.pbkdf2_hmac("sha256", password.encode(), salt, rounds)
    return f"pbkdf2_sha256${rounds}${salt.hex()}${digest.hex()}"


def parse_hash(stored: str) -> tuple[int, bytes, bytes]:
    algo, rounds, salt, digest = stored.split("$")
    if algo != "pbkdf2_sha256":
        raise ValueError(algo)
    return int(rounds), bytes.fromhex(salt), bytes.fromhex(digest)


def mac(key: bytes, text: str) -> str:
    return hmac.new(key, text.encode(), hashlib.sha256).hexdigest()[:MAC_HEX]


def safe_next(value: str | None) -> str:
    """Where to go after a login: a path on this site only (never //other or a full URL)."""
    if not value or not value.startswith("/") or value.startswith("//") or "\\" in value:
        return "/"
    if any(c in value for c in "\r\n") or len(value) > 200:
        return "/"
    return value


def cookie_value(header: str | None, name: str = COOKIE) -> str | None:
    for part in (header or "").split(";"):
        key, _, value = part.strip().partition("=")
        if key == name:
            return value
    return None


def set_cookie(token: str | None) -> str:
    if token is None:
        return f"{COOKIE}=; Path=/; Max-Age=0; HttpOnly; Secure; SameSite=Lax"
    return f"{COOKIE}={token}; Path=/; Max-Age={SESSION_DAYS * 86400}; HttpOnly; Secure; SameSite=Lax"


@dataclass
class Lockout:
    fails: int = 0
    until: float = 0.0

    def blocked(self, now: float) -> bool:
        return now < self.until

    def record(self, ok: bool, now: float) -> None:
        if ok:
            self.fails = 0
            return
        self.fails += 1
        if self.fails >= LOCK_AFTER:
            self.fails = 0
            self.until = now + LOCK_S


class WebAuth:
    def __init__(
        self, store: SecretStore, password: str | None, clock: Callable[[], float] = time.time
    ) -> None:
        self._store = store
        self._clock = clock
        self._used: deque[str] = deque(maxlen=NONCES_KEPT)
        self._lock = Lockout()
        # Told when the password or the key changes, so the devices get the new settings.
        self.on_change: Callable[[], None] | None = None
        self.generated: str | None = None  # a password made at start (no stored hash, none configured)
        if not store.get(HASH_NAME):
            if not password:
                password = self.generated = "".join(secrets.choice(_ALPHABET) for _ in range(12))
            store.set(HASH_NAME, hash_password(password.strip()))
        if not store.get(KEY_NAME):
            store.set(KEY_NAME, secrets.token_hex(32))
            store.set(GEN_NAME, "1")

    # ------------------------------------------------------------------ settings
    @property
    def gen(self) -> int:
        return int(self._store.get(GEN_NAME) or "1")

    @property
    def _key(self) -> bytes:
        return bytes.fromhex(self._store.get(KEY_NAME) or "")

    def config_message(self, peers: dict[str, str]) -> dict[str, object]:
        """``auth_config`` for a paired device (never logged)."""
        rounds, salt, digest = parse_hash(self._store.get(HASH_NAME) or "")
        return {
            "gen": self.gen,
            "key": self._key.hex(),
            "salt": salt.hex(),
            "rounds": rounds,
            "hash": digest.hex(),
            "peers": peers,
            "now": int(self._clock()),
        }

    def _changed(self) -> None:
        if self.on_change is not None:
            try:
                self.on_change()
            except Exception:
                log.exception("telling the devices about the login change failed")

    # ------------------------------------------------------------------ the password
    def check_password(self, password: str) -> Check:
        now = time.monotonic()
        if self._lock.blocked(now):
            return "wait"
        rounds, salt, digest = parse_hash(self._store.get(HASH_NAME) or "")
        got = hashlib.pbkdf2_hmac("sha256", password.strip().encode(), salt, rounds)
        ok = hmac.compare_digest(got, digest)
        self._lock.record(ok, now)
        if not ok:
            log.warning("a wrong password was entered on the control panel")
        return "ok" if ok else "wrong"

    def change_password(self, current: str, new: str) -> str | None:
        """None when changed, else why not."""
        new = new.strip()
        if len(new) < MIN_PASSWORD:
            return f"the new password needs at least {MIN_PASSWORD} characters"
        result = self.check_password(current)
        if result == "wait":
            return "too many wrong passwords; wait 30 seconds"
        if result == "wrong":
            return "the current password is wrong"
        self._store.set(HASH_NAME, hash_password(new))
        log.warning("the login password was changed")
        self._changed()
        return None

    def reset(self) -> None:
        """Back to the configured password at the next start (`companion web password reset`)."""
        self._store.remove(HASH_NAME)

    def rotate(self) -> int:
        """Log out everywhere: a new key and generation; every session on all three sites ends."""
        self._store.set(KEY_NAME, secrets.token_hex(32))
        self._store.set(GEN_NAME, str(self.gen + 1))
        self._used.clear()
        log.warning("logged out everywhere (login generation %d)", self.gen)
        self._changed()
        return self.gen

    # ------------------------------------------------------------------ tokens
    def _make(self, kind: str, life_s: int, host: str | None = None) -> str:
        head = f"{kind}.{self.gen}.{int(self._clock()) + life_s}.{secrets.token_hex(8)}"
        if host is not None:
            head += f".{host}"
        return f"{head}.{mac(self._key, head)}"

    def _check(self, token: str | None, kind: str) -> list[str] | None:
        if not token or len(token) > 300:
            return None
        head, _, tag = token.rpartition(".")
        parts = head.split(".", 4)
        if len(parts) < 4 or parts[0] != kind or not hmac.compare_digest(tag, mac(self._key, head)):
            return None
        try:
            gen, expiry = int(parts[1]), int(parts[2])
        except ValueError:
            return None
        if gen != self.gen or expiry < self._clock():
            return None
        return parts

    def session(self, life_s: int = SESSION_DAYS * 86400) -> str:
        return self._make("s1", life_s)

    def valid_session(self, token: str | None) -> bool:
        parts = self._check(token, "s1")
        return parts is not None and len(parts) == 4

    def device_cookie(self) -> str:
        """For the Pi's own calls to the devices' pages (5 minutes)."""
        return f"{COOKIE}={self.session(300)}"

    def ticket(self, host: str) -> str:
        return self._make("t1", TICKET_S, host)

    def accept_ticket(self, token: str | None, host: str) -> bool:
        parts = self._check(token, "t1")
        if parts is None or len(parts) != 5 or parts[4] != host or parts[3] in self._used:
            return False
        self._used.append(parts[3])
        return True


def ticket_url(base: str, ticket: str, next_path: str = "/") -> str:
    after = quote(safe_next(next_path), safe="")
    return f"{base.rstrip('/')}/sso/accept?t={quote(ticket, safe='')}&next={after}"


def host_of(base: str) -> str:
    """'https://192.168.1.12/' -> '192.168.1.12'; 'https://h:8443' -> 'h:8443' (as the Host header)."""
    rest = base.split("://", 1)[-1]
    return rest.split("/", 1)[0]
