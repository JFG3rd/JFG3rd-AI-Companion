"""The Pi's own calls to the head's and the body's web pages (M1.4, 2026-12-05).

A paired device (a TLS session with its certificate) serves its page over HTTPS with a certificate
from the robot's CA, and wants a login for everything but its camera routes (which take the camera
key). The Pi checks the device's certificate against the CA and signs itself a short session cookie.
A device on the old plain link (older firmware, allow_plain) is still reached over plain HTTP.

security.py configures this once at start; without it (tests, simulators) everything is plain HTTP.
"""

from __future__ import annotations

import ssl
import urllib.error
import urllib.request
from collections.abc import Callable
from typing import Any

_ssl: ssl.SSLContext | None = None
_cookie: Callable[[], str] | None = None


def configure(context: ssl.SSLContext | None, cookie: Callable[[], str] | None) -> None:
    global _ssl, _cookie
    _ssl, _cookie = context, cookie


def secure(session: Any) -> bool:
    return _ssl is not None and bool(getattr(session, "trusted", False))


def base(session: Any, plain_port: int = 80) -> str | None:
    """https://<device> for a paired device, else http://<device>:<plain_port>; None if not connected."""
    if session is None or not getattr(session, "peer", None):
        return None
    host = session.peer[0]
    return f"https://{host}" if secure(session) else f"http://{host}:{plain_port}"


def target(session: Any, plain_port: int = 80) -> tuple[str, int, ssl.SSLContext | None] | None:
    """(host, port, TLS context or None) for a raw connection (the camera's live view)."""
    if session is None or not getattr(session, "peer", None):
        return None
    if secure(session):
        return session.peer[0], 443, _ssl
    return session.peer[0], plain_port, None


def get(url: str, timeout: float, headers: dict[str, str] | None = None) -> tuple[int, bytes]:
    """Blocking GET (for asyncio.to_thread): the status code and the body; (0, b"") offline."""
    sent = dict(headers or {})
    context = None
    if url.startswith("https://"):
        context = _ssl
        if _cookie is not None:
            sent["Cookie"] = _cookie()
    try:
        request = urllib.request.Request(url, headers=sent)
        with urllib.request.urlopen(request, timeout=timeout, context=context) as resp:
            return resp.status, resp.read(4_000_000)
    except urllib.error.HTTPError as exc:
        return exc.code, b""
    except (urllib.error.URLError, OSError, TimeoutError, ssl.SSLError):
        return 0, b""


def post(url: str, data: dict[str, Any], timeout: float) -> tuple[int, bytes]:
    """Blocking JSON POST (for asyncio.to_thread): the status code and the body; (0, b"") offline."""
    import json

    sent = {"Content-Type": "application/json"}
    context = None
    if url.startswith("https://"):
        context = _ssl
        if _cookie is not None:
            sent["Cookie"] = _cookie()
    try:
        request = urllib.request.Request(url, data=json.dumps(data).encode(), headers=sent, method="POST")
        with urllib.request.urlopen(request, timeout=timeout, context=context) as resp:
            return resp.status, resp.read(100_000)
    except urllib.error.HTTPError as exc:
        return exc.code, exc.read(2_000)
    except (urllib.error.URLError, OSError, TimeoutError, ssl.SSLError):
        return 0, b""
