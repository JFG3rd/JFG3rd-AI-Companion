"""The robot CA, pairing over the TLS device link, the login settings for paired devices (M1.4)."""

from __future__ import annotations

import asyncio
import base64
import ipaddress
import json
import ssl
from pathlib import Path

import pytest
from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import NameOID
from websockets.asyncio.client import connect
from websockets.exceptions import ConnectionClosed, InvalidStatus

from companion.config import StackChanConfig, WebConfig
from companion.secret_store import SecretStore
from companion.security import Security
from companion.stackchan.protocol import Role
from companion.stackchan.state import StackChanState
from companion.stackchan.websocket import DeviceServer
from companion.web.certs import RobotCA, load_csr, local_name, names_of, pairing_code

IP = ipaddress.IPv4Address


def test_ca_constraints_and_the_pi_certificate(tmp_path: Path):
    ca = RobotCA(tmp_path / "ca")
    assert (tmp_path / "ca" / "ca.key").stat().st_mode & 0o777 == 0o600
    nc = ca.cert.extensions.get_extension_for_class(x509.NameConstraints)
    assert not nc.critical and x509.DNSName("local") in nc.value.permitted_subtrees  # mbedtls
    leaf = ca.pi_leaf("JFGPIRobot1", [IP("192.168.1.10"), IP("8.8.8.8")])
    cert = x509.load_pem_x509_certificate(leaf.cert_path.read_bytes())
    assert set(names_of(cert)) == {
        "pi-companion.local",
        "jfgpirobot1.local",
        "192.168.1.10",
    }  # no public IP
    cert.verify_directly_issued_by(ca.cert)
    assert (
        ca.pi_leaf("JFGPIRobot1", [IP("192.168.1.10")]).cert_path.read_bytes() == leaf.cert_path.read_bytes()
    )
    moved = ca.pi_leaf("JFGPIRobot1", [IP("192.168.2.5")])
    assert "192.168.2.5" in names_of(x509.load_pem_x509_certificate(moved.cert_path.read_bytes()))
    again = RobotCA(tmp_path / "ca")  # loaded, not made anew
    assert again.fingerprint == ca.fingerprint and len(ca.fingerprint) == 95
    assert b"com.apple.security.root" in ca.mobileconfig()
    assert local_name("JFG Robot_Body") == "jfg-robot-body.local"


def _device_key() -> tuple[ec.EllipticCurvePrivateKey, str]:
    key = ec.generate_private_key(ec.SECP256R1())
    csr = (
        x509.CertificateSigningRequestBuilder()
        .subject_name(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "whatever")]))
        .sign(key, hashes.SHA256())
    )
    return key, base64.b64encode(csr.public_bytes(serialization.Encoding.DER)).decode()


def test_csr_and_code():
    key, csr = _device_key()
    assert load_csr(csr).public_numbers() == key.public_key().public_numbers()
    with pytest.raises(ValueError):
        load_csr("bm90IGEgY3Ny")
    code = pairing_code(key.public_key(), b"ca")
    assert len(code) == 7 and code[3] == " " and code != pairing_code(key.public_key(), b"other ca")


@pytest.fixture
async def secure(tmp_path: Path):
    security = Security(tmp_path / "state", SecretStore(None), "pw for tests", WebConfig(tls_port=8443))
    cfg = StackChanConfig(listen_host="127.0.0.1", listen_port=0, tls_port=0, ping_interval_s=5.0)
    server = DeviceServer(cfg, StackChanState(), security=security)
    await server.start()
    yield server, security, tmp_path
    await server.stop()


def _hello(csr: str | None) -> str:
    msg = {"v": 1, "type": "hello", "seq": 1, "t_ms": 0, "device_id": "body-1", "role": "body",
           "name": "JFGRobotBody", "fw": "test", "proto_min": 1, "proto_max": 1, "caps": []}  # fmt: skip
    if csr:
        msg["csr"] = csr
    return json.dumps(msg)


def _client_ssl(cert: Path | None = None, key: Path | None = None) -> ssl.SSLContext:
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE  # the device's first contact (it pins the CA it is sent)
    if cert and key:
        ctx.load_cert_chain(cert, key)
    return ctx


async def test_pairing_then_secrets_only_on_the_tls_link(secure):
    server, security, tmp = secure
    key, csr = _device_key()
    url = f"wss://127.0.0.1:{server.tls_port}/stackchan"

    async with connect(url, ssl=_client_ssl()) as ws:
        await ws.send(_hello(csr))
        ack = json.loads(await ws.recv())
        assert ack["type"] == "hello_ack" and ack["accepted"] is False and ack["error"] == "pairing"
        ca_der = base64.b64decode(ack["ca"])
        assert ca_der == security.ca.der
        (req,) = security.pairing.pending()
        assert req.code == pairing_code(key.public_key(), ca_der)  # what the device shows
        assert security.view()["pending"][0]["role"] == "body"
        assert security.pairing.decide("body-1", True)
        msg = json.loads(await ws.recv())
        assert msg["type"] == "cert" and msg["kind"] == "device"
        with pytest.raises(ConnectionClosed):
            await ws.recv()
    cert = x509.load_der_x509_certificate(base64.b64decode(msg["der"]))
    assert cert.public_key().public_numbers() == key.public_key().public_numbers()
    assert "jfgrobotbody.local" in names_of(cert) and "127.0.0.1" in names_of(cert)
    assert len(msg["der"]) + 120 < 1023  # fits a device message

    cert_path, key_path = tmp / "dev.crt", tmp / "dev.key"
    cert_path.write_bytes(cert.public_bytes(serialization.Encoding.PEM))
    key_path.write_bytes(key.private_bytes(
        serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()
    ))  # fmt: skip
    async with connect(url, ssl=_client_ssl(cert_path, key_path)) as ws:
        await ws.send(_hello(csr))
        ack = json.loads(await ws.recv())
        assert ack["accepted"] is True
        session = server.session(Role.BODY)
        assert session is not None and session.trusted
        msg = json.loads(await asyncio.wait_for(ws.recv(), 3))
        assert msg["type"] == "auth_config" and len(msg["key"]) == 64
        assert msg["peers"]["body"] == "https://127.0.0.1" and msg["peers"]["panel"].endswith(":8443")
        assert len(json.dumps(msg)) < 1023

    assert security.pairing.forget("body-1")
    async with connect(url, ssl=_client_ssl(cert_path, key_path)) as ws:  # forgotten: asks to pair again
        await ws.send(_hello(csr))
        assert json.loads(await ws.recv())["error"] == "pairing"


async def test_refused_and_plain_links(secure):
    server, security, _ = secure
    _, csr = _device_key()
    url = f"wss://127.0.0.1:{server.tls_port}/stackchan"
    async with connect(url, ssl=_client_ssl()) as ws:
        await ws.send(_hello(csr))
        await ws.recv()
        security.pairing.decide("body-1", False)
        with pytest.raises(ConnectionClosed):
            await ws.recv()
    async with connect(url, ssl=_client_ssl()) as ws:  # the same key, a moment later: not shown again
        await ws.send(_hello(csr))
        assert json.loads(await ws.recv())["error"] == "pairing_refused"
    # The plain port from this machine: a session, but never trusted and never sent secrets.
    async with connect(f"ws://127.0.0.1:{server.port}/stackchan") as ws:
        await ws.send(_hello(None))
        assert json.loads(await ws.recv())["accepted"] is True
        session = server.session(Role.BODY)
        assert session is not None and not session.trusted
        with pytest.raises(TimeoutError):
            while True:
                msg = json.loads(await asyncio.wait_for(ws.recv(), 0.5))
                assert msg["type"] not in ("auth_config", "camera_key", "cert")


async def test_plain_port_from_other_machines_pairs_only(secure, monkeypatch):
    server, security, _ = secure
    monkeypatch.setattr("companion.stackchan.websocket.DeviceServer._may_connect", lambda self, conn: False)
    url = f"ws://127.0.0.1:{server.port}/stackchan"
    async with connect(url) as ws:  # a session there: refused
        await ws.send(_hello(None))
        assert json.loads(await ws.recv())["error"] == "use_tls"
    _, csr = _device_key()
    async with connect(url) as ws:  # pairing there: fine
        await ws.send(_hello(csr))
        ack = json.loads(await ws.recv())
        assert ack["error"] == "pairing" and base64.b64decode(ack["ca"]) == security.ca.der
        security.pairing.decide("body-1", True)
        assert json.loads(await ws.recv())["type"] == "cert"
    with pytest.raises(InvalidStatus):  # cards and audio: not over the plain port
        async with connect(f"ws://127.0.0.1:{server.port}/audio"):
            pass


async def test_pair_console_command(secure):
    from companion.cli import CommandRunner, parse_command

    server, _, _ = secure
    runner = CommandRunner(server)
    cmd = parse_command("pair")
    assert cmd is not None
    assert "robot CA SHA-256" in await runner.run(cmd)
    forget = parse_command("pair forget nobody")
    assert forget is not None
    assert "no such" in await runner.run(forget)


def test_login_page_copies_are_the_same():
    from conftest import REPO_ROOT

    shared = (REPO_ROOT / "shared" / "web" / "login.html").read_bytes()
    panel = (REPO_ROOT / "pi-companion" / "src" / "companion" / "web" / "static" / "login.html").read_bytes()
    assert shared == panel, "copy shared/web/login.html to the panel's static folder"
