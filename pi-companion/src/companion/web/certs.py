"""The robot's own certificate authority (M1.4, 2026-12-05).

HTTPS for the control panel and the head's and the body's pages, and a mutually authenticated TLS
link between the Pi and the devices. The Pi keeps a small CA in ``state/ca/`` (files mode 600,
git-ignored, never logged). You install its certificate once on each computer and phone
(``http://<pi>:8080/ca``); after that the three pages open without a warning.

The CA can only sign for the robot's own kinds of names (name constraints): private IPv4 addresses
and ``.local`` names. Even a stolen CA key cannot pretend to be any other site.

Certificates:
- the Pi's own (the panel and the device link): ``pi-companion.local``, ``<hostname>.local``, its
  addresses; renewed at start when they change or within 30 days of the end;
- one per paired device (pairing.py): its ``.local`` name and current address, for its HTTPS page
  and as its client certificate on the device link. The device made the key; only the public key
  ever reaches the Pi.
"""

from __future__ import annotations

import base64
import binascii
import contextlib
import datetime as dt
import hashlib
import ipaddress
import logging
import os
import plistlib
import re
import socket
import subprocess
import uuid
from dataclasses import dataclass
from pathlib import Path

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID

log = logging.getLogger(__name__)

CA_NAME = "JFG3rd Robot CA"
PI_NAME = "pi-companion.local"  # what the devices check on the Pi's certificate
CA_DAYS = 3650
LEAF_DAYS = 397  # Apple's limit for TLS certificates is 825 days; 397 renews yearly
RENEW_DAYS = 30
PERMITTED_NETS = ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16", "127.0.0.0/8")

Address = ipaddress.IPv4Address


def _now() -> dt.datetime:
    return dt.datetime.now(dt.UTC)


def _write_private(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".tmp")
    with contextlib.suppress(FileNotFoundError):
        tmp.unlink()
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "wb") as f:
        f.write(data)
    os.replace(tmp, path)
    os.chmod(path, 0o600)


def local_name(name: str) -> str:
    """A device or host name as an mDNS name: 'JFGRobotBody' -> 'jfgrobotbody.local'."""
    clean = re.sub(r"[^a-z0-9-]", "-", name.strip().lower()).strip("-")[:63] or "device"
    return clean if clean.endswith(".local") else f"{clean}.local"


def own_addresses() -> list[Address]:
    """The Pi's private IPv4 addresses (all interfaces), the ones the CA may sign for."""
    found: list[str] = []
    with contextlib.suppress(OSError, subprocess.SubprocessError):
        found += subprocess.run(["hostname", "-I"], capture_output=True, text=True, timeout=2).stdout.split()
    if not found:  # macOS (tests on the Mac): the address used for the default route
        with contextlib.suppress(OSError), socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("192.168.0.1", 9))
            found.append(s.getsockname()[0])
    out: list[Address] = []
    for text in found:
        with contextlib.suppress(ValueError):
            ip = ipaddress.ip_address(text)
            if isinstance(ip, Address) and permitted(ip) and ip not in out:
                out.append(ip)
    return out


def permitted(ip: Address) -> bool:
    return any(ip in ipaddress.ip_network(n) for n in PERMITTED_NETS)


def fingerprint(cert: x509.Certificate) -> str:
    """SHA-256 of the certificate, as the Mac and the iPhone show it (AB:CD:...)."""
    digest = cert.fingerprint(hashes.SHA256()).hex().upper()
    return ":".join(digest[i : i + 2] for i in range(0, len(digest), 2))


def spki_der(key: ec.EllipticCurvePublicKey) -> bytes:
    return key.public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)


@dataclass(frozen=True)
class Leaf:
    cert_path: Path
    key_path: Path


class RobotCA:
    """The CA in ``folder`` (made on first use), the Pi's certificate, device certificates."""

    def __init__(self, folder: Path) -> None:
        self.folder = folder
        key_path, cert_path = folder / "ca.key", folder / "ca.crt"
        if key_path.is_file() and cert_path.is_file():
            loaded = serialization.load_pem_private_key(key_path.read_bytes(), password=None)
            assert isinstance(loaded, ec.EllipticCurvePrivateKey)
            self._key = loaded
            self.cert = x509.load_pem_x509_certificate(cert_path.read_bytes())
        else:
            self._key, self.cert = self._make_ca()
            _write_private(
                key_path,
                self._key.private_bytes(
                    serialization.Encoding.PEM,
                    serialization.PrivateFormat.PKCS8,
                    serialization.NoEncryption(),
                ),
            )
            _write_private(cert_path, self.cert.public_bytes(serialization.Encoding.PEM))
            log.warning("made the robot's certificate authority (fingerprint %s)", self.fingerprint)

    # ------------------------------------------------------------------ the CA
    @staticmethod
    def _make_ca() -> tuple[ec.EllipticCurvePrivateKey, x509.Certificate]:
        key = ec.generate_private_key(ec.SECP256R1())
        name = x509.Name(
            [
                x509.NameAttribute(NameOID.COMMON_NAME, CA_NAME),
                x509.NameAttribute(NameOID.ORGANIZATION_NAME, "JFG3rd AI Companion"),
                # Unique per CA, so a second robot's CA never clashes with this one in a keychain.
                x509.NameAttribute(NameOID.ORGANIZATIONAL_UNIT_NAME, uuid.uuid4().hex[:12]),
            ]
        )
        permitted_trees: list[x509.GeneralName] = [x509.DNSName("local")]
        permitted_trees += [x509.IPAddress(ipaddress.ip_network(n)) for n in PERMITTED_NETS]
        now = _now()
        cert = (
            x509.CertificateBuilder()
            .subject_name(name)
            .issuer_name(name)
            .public_key(key.public_key())
            .serial_number(x509.random_serial_number())
            .not_valid_before(now - dt.timedelta(minutes=5))
            .not_valid_after(now + dt.timedelta(days=CA_DAYS))
            .add_extension(x509.BasicConstraints(ca=True, path_length=0), critical=True)
            .add_extension(
                x509.KeyUsage(
                    digital_signature=True,
                    key_cert_sign=True,
                    crl_sign=True,
                    content_commitment=False,
                    key_encipherment=False,
                    data_encipherment=False,
                    key_agreement=False,
                    encipher_only=False,
                    decipher_only=False,
                ),
                critical=True,
            )
            # Not critical: mbedtls (the head and the body) refuses certificates with critical extensions
            # it does not know, and it does not know this one. Browsers enforce it either way (the
            # CA/Browser Forum allows it non-critical for that reason).
            .add_extension(
                x509.NameConstraints(permitted_subtrees=permitted_trees, excluded_subtrees=None),
                critical=False,
            )
            .add_extension(x509.SubjectKeyIdentifier.from_public_key(key.public_key()), critical=False)
            .sign(key, hashes.SHA256())
        )
        return key, cert

    @property
    def pem(self) -> bytes:
        return self.cert.public_bytes(serialization.Encoding.PEM)

    @property
    def der(self) -> bytes:
        return self.cert.public_bytes(serialization.Encoding.DER)

    @property
    def fingerprint(self) -> str:
        return fingerprint(self.cert)

    def mobileconfig(self) -> bytes:
        """An iPhone/iPad profile with the CA (Settings → Profile Downloaded → Install; then
        General → About → Certificate Trust Settings → on)."""
        ident = uuid.UUID(bytes=hashlib.sha256(self.der).digest()[:16])
        payload = {
            "PayloadType": "com.apple.security.root",
            "PayloadVersion": 1,
            "PayloadIdentifier": f"jfg3rd.robot.ca.{ident}",
            "PayloadUUID": str(ident),
            "PayloadDisplayName": CA_NAME,
            "PayloadContent": self.der,
        }
        profile = {
            "PayloadType": "Configuration",
            "PayloadVersion": 1,
            "PayloadIdentifier": f"jfg3rd.robot.profile.{ident}",
            "PayloadUUID": str(uuid.UUID(bytes=hashlib.sha256(b"profile" + self.der).digest()[:16])),
            "PayloadDisplayName": "JFG3rd Robot (pages without warnings)",
            "PayloadDescription": "Trusts the robot's own certificates: Companion Control, the head's "
            "and the body's pages. They can only be for private addresses and .local names.",
            "PayloadContent": [payload],
        }
        return plistlib.dumps(profile)

    # ------------------------------------------------------------------ leaf certificates
    def _leaf(
        self,
        public_key: ec.EllipticCurvePublicKey,
        common_name: str,
        dns: list[str],
        ips: list[Address],
        client: bool,
        unit: str | None = None,
    ) -> x509.Certificate:
        attrs = [x509.NameAttribute(NameOID.COMMON_NAME, common_name)]
        if unit:
            attrs.append(x509.NameAttribute(NameOID.ORGANIZATIONAL_UNIT_NAME, unit))
        sans: list[x509.GeneralName] = [x509.DNSName(d) for d in dict.fromkeys(dns)]
        sans += [x509.IPAddress(ip) for ip in dict.fromkeys(ips) if permitted(ip)]
        usages = [ExtendedKeyUsageOID.SERVER_AUTH] + ([ExtendedKeyUsageOID.CLIENT_AUTH] if client else [])
        now = _now()
        return (
            x509.CertificateBuilder()
            .subject_name(x509.Name(attrs))
            .issuer_name(self.cert.subject)
            .public_key(public_key)
            .serial_number(x509.random_serial_number())
            .not_valid_before(now - dt.timedelta(minutes=5))
            .not_valid_after(now + dt.timedelta(days=LEAF_DAYS))
            .add_extension(x509.BasicConstraints(ca=False, path_length=None), critical=True)
            .add_extension(
                x509.KeyUsage(
                    digital_signature=True,
                    key_cert_sign=False,
                    crl_sign=False,
                    content_commitment=False,
                    key_encipherment=False,
                    data_encipherment=False,
                    key_agreement=False,
                    encipher_only=False,
                    decipher_only=False,
                ),
                critical=True,
            )
            .add_extension(x509.ExtendedKeyUsage(usages), critical=False)
            .add_extension(x509.SubjectAlternativeName(sans), critical=False)
            .add_extension(x509.SubjectKeyIdentifier.from_public_key(public_key), critical=False)
            .add_extension(
                x509.AuthorityKeyIdentifier.from_issuer_public_key(self._key.public_key()), critical=False
            )
            .sign(self._key, hashes.SHA256())
        )

    def pi_leaf(self, hostname: str | None = None, addresses: list[Address] | None = None) -> Leaf:
        """The Pi's certificate and key (files), renewed when the names change or it nears its end."""
        hostname = hostname or socket.gethostname()
        addresses = addresses if addresses is not None else own_addresses()
        dns = [PI_NAME, local_name(hostname)]
        leaf = Leaf(self.folder / "pi.crt", self.folder / "pi.key")
        if leaf.cert_path.is_file() and leaf.key_path.is_file():
            with contextlib.suppress(ValueError):
                cert = x509.load_pem_x509_certificate(leaf.cert_path.read_bytes())
                if (
                    cert.issuer == self.cert.subject
                    and cert.not_valid_after_utc - _now() > dt.timedelta(days=RENEW_DAYS)
                    and set(names_of(cert)) == set(dns) | {str(ip) for ip in addresses if permitted(ip)}
                ):
                    return leaf
        key = ec.generate_private_key(ec.SECP256R1())
        cert = self._leaf(key.public_key(), PI_NAME, dns, addresses, client=False)
        _write_private(
            leaf.key_path,
            key.private_bytes(
                serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()
            ),
        )
        _write_private(leaf.cert_path, cert.public_bytes(serialization.Encoding.PEM))
        log.info("new certificate for the Pi: %s", ", ".join(names_of(cert)))
        return leaf

    def device_cert(
        self,
        public_key: ec.EllipticCurvePublicKey,
        device_id: str,
        role: str,
        name: str,
        addresses: list[Address],
    ) -> bytes:
        """A paired device's certificate (DER): its HTTPS page and its client certificate. DER, base64
        in the message: a device message is at most 1023 bytes, and PEM would not fit with the rest."""
        cert = self._leaf(public_key, device_id, [local_name(name)], addresses, client=True, unit=role)
        return cert.public_bytes(serialization.Encoding.DER)

    def issued_by_me(self, cert: x509.Certificate) -> bool:
        try:
            cert.verify_directly_issued_by(self.cert)
        except (ValueError, TypeError, Exception):
            return False
        return True


def names_of(cert: x509.Certificate) -> list[str]:
    """The DNS names and addresses a certificate is for."""
    try:
        san = cert.extensions.get_extension_for_class(x509.SubjectAlternativeName).value
    except x509.ExtensionNotFound:
        return []
    return [str(n) for n in san.get_values_for_type(x509.DNSName)] + [
        str(ip) for ip in san.get_values_for_type(x509.IPAddress)
    ]


def load_csr(text: str) -> ec.EllipticCurvePublicKey:
    """The public key of a device's signing request (base64 DER, as in ``hello``; PEM also works),
    after checking its signature. ValueError if not usable."""
    try:
        if text.lstrip().startswith("-----BEGIN"):
            csr = x509.load_pem_x509_csr(text.encode())
        else:
            csr = x509.load_der_x509_csr(base64.b64decode(text, validate=True))
    except (ValueError, TypeError, binascii.Error) as exc:
        raise ValueError("not a certificate request") from exc
    if not csr.is_signature_valid:
        raise ValueError("the request's signature is wrong")
    key = csr.public_key()
    if not isinstance(key, ec.EllipticCurvePublicKey) or key.curve.name != "secp256r1":
        raise ValueError("the request needs an EC P-256 key")
    return key


def pairing_code(device_key: ec.EllipticCurvePublicKey, ca_der: bytes) -> str:
    """Six digits both sides show at pairing: from the device's public key and the CA it was sent.
    A machine in between would have to swap one of them, and the codes would differ."""
    digest = hashlib.sha256(b"jfg-pair" + spki_der(device_key) + ca_der).digest()
    n = int.from_bytes(digest[:4], "big") % 1_000_000
    return f"{n // 1000:03d} {n % 1000:03d}"
