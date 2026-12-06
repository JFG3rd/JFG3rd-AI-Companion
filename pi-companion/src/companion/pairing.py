"""Pairing the head and the body with the Pi (M1.4, 2026-12-05).

A device with no certificate (new, erased or forgotten) connects to the TLS device port and sends a
certificate signing request in its ``hello``. The Pi holds the connection, sends its CA so the device
can work out the pairing code, and shows the request on the panel: "Body wants to join, code 482 913".
The same code is on the device's screen. *Accept* signs the device a certificate; the device saves it
and reconnects with it as its client certificate. Only paired devices (their public key kept here)
are sent secrets (the camera key, the login settings).

``state/paired_devices.json`` (mode 600) keeps the paired devices: id, role, name, public key.
Forgetting a device here locks it out at once (the key no longer matches anything).
"""

from __future__ import annotations

import asyncio
import contextlib
import ipaddress
import json
import logging
import os
import time
from dataclasses import asdict, dataclass, field
from pathlib import Path

from cryptography import x509
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import ec

from companion.web.certs import Address, RobotCA, local_name, names_of, pairing_code, spki_der

log = logging.getLogger(__name__)

PENDING_FOR_S = 600.0  # a request waits this long for Accept
REFUSED_FOR_S = 600.0  # after Reject, the same key is not shown again for this long
RENEW_DAYS = 30


@dataclass
class Paired:
    device_id: str
    role: str
    name: str
    public_key: str  # PEM
    paired_at: float

    def key(self) -> ec.EllipticCurvePublicKey:
        loaded = serialization.load_pem_public_key(self.public_key.encode())
        assert isinstance(loaded, ec.EllipticCurvePublicKey)
        return loaded


@dataclass(eq=False)
class Request:
    device_id: str
    role: str
    name: str
    address: str
    key: ec.EllipticCurvePublicKey
    code: str
    since: float = field(default_factory=time.monotonic)
    decided: asyncio.Future[bool] = field(default_factory=lambda: asyncio.get_running_loop().create_future())

    def view(self) -> dict[str, str | int]:
        return {
            "device_id": self.device_id,
            "role": self.role,
            "name": self.name,
            "address": self.address,
            "code": self.code,
            "waiting_s": int(time.monotonic() - self.since),
        }


class Pairing:
    def __init__(self, path: Path, ca: RobotCA) -> None:
        self._path = path
        self.ca = ca
        self._paired: dict[str, Paired] = {}
        self._pending: dict[str, Request] = {}
        self._refused: dict[bytes, float] = {}
        with contextlib.suppress(OSError, ValueError, TypeError, KeyError):
            for item in json.loads(path.read_text()):
                p = Paired(**item)
                self._paired[p.device_id] = p

    # ------------------------------------------------------------------ paired devices
    def paired(self) -> list[Paired]:
        return sorted(self._paired.values(), key=lambda p: (p.role, p.device_id))

    def match(self, cert_der: bytes | None) -> Paired | None:
        """The paired device a (TLS-verified) client certificate belongs to, if it still is one."""
        if not cert_der:
            return None
        try:
            cert = x509.load_der_x509_certificate(cert_der)
        except ValueError:
            return None
        if not self.ca.issued_by_me(cert):
            return None
        key = cert.public_key()
        if not isinstance(key, ec.EllipticCurvePublicKey):
            return None
        der = spki_der(key)
        for p in self._paired.values():
            if spki_der(p.key()) == der:
                return p
        return None

    def forget(self, device_id: str) -> bool:
        if self._paired.pop(device_id, None) is None:
            return False
        self._save()
        log.warning("forgot paired device %s", device_id)
        return True

    def certificate_for(self, device: Paired, address: str, current_der: bytes | None) -> bytes | None:
        """A new certificate (DER) when the device's address is not in its current one or it nears
        its end; None while the current one is fine."""
        ip = _ip(address)
        if current_der:
            with contextlib.suppress(ValueError):
                cert = x509.load_der_x509_certificate(current_der)
                left = cert.not_valid_after_utc.timestamp() - time.time()
                if left > RENEW_DAYS * 86400 and (ip is None or str(ip) in names_of(cert)):
                    return None
        return self.ca.device_cert(
            device.key(), device.device_id, device.role, device.name, [ip] if ip else []
        )

    # ------------------------------------------------------------------ requests
    def pending(self) -> list[Request]:
        now = time.monotonic()
        for r in [r for r in self._pending.values() if now - r.since > PENDING_FOR_S]:
            self._close(r, False)
        return list(self._pending.values())

    def request(
        self, device_id: str, role: str, name: str, address: str, key: ec.EllipticCurvePublicKey
    ) -> Request:
        """A device asks to pair (ValueError if it was refused a moment ago)."""
        der = spki_der(key)
        if self._refused.get(der, 0.0) > time.monotonic():
            raise ValueError("refused a moment ago")
        old = self._pending.get(device_id)
        if old is not None:
            self._close(old, False)
        req = Request(device_id, role, name, address, key, pairing_code(key, self.ca.der))
        self._pending[device_id] = req
        log.warning(
            "%s %s (%s, %s) asks to pair, code %s: accept it on the panel",
            role,
            device_id,
            name,
            address,
            req.code,
        )
        return req

    def decide(self, device_id: str, accept: bool) -> bool:
        req = self._pending.get(device_id)
        if req is None:
            return False
        if accept:
            self._paired = {k: v for k, v in self._paired.items() if v.role != req.role or k == device_id}
            self._paired[device_id] = Paired(
                device_id,
                req.role,
                req.name,
                req.key.public_bytes(
                    serialization.Encoding.PEM, serialization.PublicFormat.SubjectPublicKeyInfo
                ).decode(),
                time.time(),
            )
            self._save()
            log.warning("paired %s %s", req.role, device_id)
        else:
            self._refused[spki_der(req.key)] = time.monotonic() + REFUSED_FOR_S
            log.warning("refused pairing %s %s", req.role, device_id)
        self._close(req, accept)
        return True

    def withdraw(self, req: Request) -> None:
        """The device went away while waiting."""
        if self._pending.get(req.device_id) is req:
            del self._pending[req.device_id]

    def _close(self, req: Request, accept: bool) -> None:
        if self._pending.get(req.device_id) is req:
            del self._pending[req.device_id]
        if not req.decided.done():
            req.decided.set_result(accept)

    def _save(self) -> None:
        self._path.parent.mkdir(parents=True, exist_ok=True)
        tmp = self._path.with_suffix(".tmp")
        with contextlib.suppress(FileNotFoundError):
            tmp.unlink()
        fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, "w") as f:
            json.dump([asdict(p) for p in self._paired.values()], f, indent=1)
        os.replace(tmp, self._path)


def _ip(address: str) -> Address | None:
    with contextlib.suppress(ValueError):
        ip = ipaddress.ip_address(address)
        if isinstance(ip, Address):
            return ip
    return None


__all__ = ["Paired", "Pairing", "Request", "local_name"]
