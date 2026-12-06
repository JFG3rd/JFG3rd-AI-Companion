"""The one login of the three pages (web/auth.py): passwords, tokens, tickets."""

from __future__ import annotations

import hashlib
import hmac

from companion.secret_store import SecretStore
from companion.web.auth import (
    LOCK_AFTER,
    WebAuth,
    cookie_value,
    hash_password,
    host_of,
    parse_hash,
    safe_next,
    ticket_url,
)


class Clock:
    def __init__(self) -> None:
        self.t = 1_800_000_000.0

    def __call__(self) -> float:
        return self.t


def make(password: str = "correct horse") -> tuple[WebAuth, Clock, SecretStore]:
    clock, store = Clock(), SecretStore(None)
    return WebAuth(store, password, clock), clock, store


def test_password_hash_kept_never_the_password():
    auth, _, store = make()
    stored = store.get("web_password_hash") or ""
    assert "correct horse" not in stored
    rounds, salt, digest = parse_hash(stored)
    assert rounds == 10_000 and len(salt) == 16
    assert digest == hashlib.pbkdf2_hmac("sha256", b"correct horse", salt, rounds)
    assert auth.check_password("correct horse") == "ok"
    assert auth.check_password(" correct horse\n") == "ok"
    assert auth.check_password("correct hors") == "wrong"


def test_the_stored_hash_wins_over_the_config():
    _, _, store = make("first one")
    again = WebAuth(store, "something else")
    assert again.check_password("first one") == "ok"
    assert again.check_password("something else") == "wrong"


def test_lockout_after_wrong_passwords():
    auth, _, _ = make()
    for _ in range(LOCK_AFTER):
        assert auth.check_password("nope") == "wrong"
    assert auth.check_password("correct horse") == "wait"


def test_change_password_tells_the_devices():
    auth, _, _ = make()
    told: list[int] = []
    auth.on_change = lambda: told.append(1)
    assert auth.change_password("wrong", "a long new one") == "the current password is wrong"
    assert "8" in (auth.change_password("correct horse", "short") or "")
    assert auth.change_password("correct horse", "a long new one") is None
    assert auth.check_password("a long new one") == "ok" and told == [1]


def test_sessions_expire_and_end_with_log_out_everywhere():
    auth, clock, _ = make()
    token = auth.session(3600)
    assert auth.valid_session(token)
    head, _, tag = token.rpartition(".")
    assert (
        tag
        == hmac.new(bytes.fromhex(auth.config_message({})["key"]), head.encode(), hashlib.sha256).hexdigest()[
            :32
        ]
    )
    assert not auth.valid_session(token[:-1] + ("0" if token[-1] != "0" else "1"))
    assert not auth.valid_session(None) and not auth.valid_session("s1.1.2")
    clock.t += 3601
    assert not auth.valid_session(token)
    token = auth.session()
    assert auth.rotate() == 2
    assert not auth.valid_session(token)
    assert auth.valid_session(auth.session())


def test_tickets_once_for_their_host_only():
    auth, clock, _ = make()
    ticket = auth.ticket("192.168.1.12")
    assert not auth.accept_ticket(ticket, "192.168.1.11")
    assert auth.accept_ticket(ticket, "192.168.1.12")
    assert not auth.accept_ticket(ticket, "192.168.1.12")  # once
    late = auth.ticket("h:8443")
    clock.t += 61
    assert not auth.accept_ticket(late, "h:8443")
    assert not auth.valid_session(auth.ticket("x"))  # a ticket is no session


def test_config_message_for_the_devices():
    auth, _, _ = make()
    msg = auth.config_message({"panel": "https://10.0.0.2:8443"})
    assert msg["gen"] == 1 and len(str(msg["key"])) == 64 and len(str(msg["hash"])) == 64
    assert msg["rounds"] == 10_000 and msg["now"] == 1_800_000_000
    assert "correct horse" not in str(msg)


def test_helpers():
    assert safe_next("/workspace#talk") == "/workspace#talk"
    for bad in (None, "", "https://evil", "//evil", "/\\evil", "/x\r\nSet-Cookie: a"):
        assert safe_next(bad) == "/"
    assert cookie_value("a=1; jfg_session=s1.x; b=2") == "s1.x"
    assert cookie_value(None) is None
    assert host_of("https://192.168.1.10:8443/") == "192.168.1.10:8443"
    assert ticket_url("https://h/", "t1.a", "//evil") == "https://h/sso/accept?t=t1.a&next=%2F"
    assert hash_password("x", b"\0" * 16).startswith("pbkdf2_sha256$10000$")


def test_the_same_tokens_as_the_firmware():
    """stackchan-firmware/test/test_webauth checks these very values in C (shared/firmware/WebAuth)."""
    from companion.web.auth import mac

    key = bytes(range(32))
    assert mac(key, "s1.3.1800003600.0001020304050607") == "7dcbcda2dab352dbc47039f34dac4df3"
    head = "t1.3.1800000060.0001020304050607.192.168.1.12"
    assert mac(key, head) == "ebf39b95c1c9a4d9431e556e34fbdfe2"
    digest = hashlib.pbkdf2_hmac("sha256", b"correct horse", bytes(range(16)), 10_000).hex()
    assert digest == "e515070e0353a7db013961984b87babb9edccff4aadff4d081a0cfffc316e8bf"
    store = SecretStore(None)
    store.set("web_auth_key", key.hex())
    store.set("web_auth_gen", "3")
    clock = Clock()
    clock.t = 1_800_000_000
    auth = WebAuth(store, "x", clock)
    assert auth.valid_session(
        f"s1.3.1800003600.0001020304050607.{mac(key, 's1.3.1800003600.0001020304050607')}"
    )
    assert auth.accept_ticket(f"{head}.{mac(key, head)}", "192.168.1.12")
