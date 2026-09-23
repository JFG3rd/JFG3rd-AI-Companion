"""The JSON Schemas in shared/protocol are the contract between firmware and Pi.

Every example, every Pi-generated command and every message the simulated
StackChan sends must validate against the schema for its type.
"""

import json

import pytest
from jsonschema import Draft202012Validator
from referencing import Registry, Resource

from companion.stackchan.protocol import Encoder, MsgType, head_fields, look_fields
from conftest import EXAMPLE_DIR, SCHEMA_DIR

SCHEMAS = {
    p.name.removesuffix(".schema.json"): json.loads(p.read_text()) for p in SCHEMA_DIR.glob("*.schema.json")
}
REGISTRY = Registry().with_resources(
    (schema["$id"], Resource.from_contents(schema)) for schema in SCHEMAS.values()
)


def validate(msg: dict) -> None:
    schema = SCHEMAS.get(msg["type"])
    assert schema is not None, f"no schema for message type {msg['type']!r}"
    Draft202012Validator(schema, registry=REGISTRY).validate(msg)


def test_schemas_are_valid():
    for schema in SCHEMAS.values():
        Draft202012Validator.check_schema(schema)


@pytest.mark.parametrize("path", sorted(EXAMPLE_DIR.glob("*.json")), ids=lambda p: p.stem)
def test_examples_validate(path):
    validate(json.loads(path.read_text()))


def test_pi_commands_validate():
    enc = Encoder()
    for text in (
        enc.encode(MsgType.LOOK, request_id="pi-1", **look_fields(-0.35, 0.1)),
        enc.encode(MsgType.HEAD, request_id="pi-2", **head_fields(15, 8, 0.5)),
        enc.encode(MsgType.AUTO),
        enc.encode(MsgType.SELFTEST, request_id="pi-3"),
        enc.encode(MsgType.GET_DIAG, request_id="pi-4"),
        enc.encode(MsgType.PING, request_id="pi-5"),
        enc.encode(MsgType.PONG, request_id="sc-1", echo_t_ms=1234),
        enc.encode(MsgType.HELLO_ACK, accepted=True, proto=1, server="pi-companion", server_version="0.1.0"),
    ):
        validate(json.loads(text))


def test_schema_rejects_out_of_range_look():
    with pytest.raises(Exception):  # noqa: B017 - any validation error
        validate({"v": 1, "type": "look", "seq": 1, "t_ms": 0, "x": 2.0, "y": 0})


async def test_simulator_traffic_validates(server, fake):
    """Everything the fake StackChan sends during a short session matches the schemas."""
    import asyncio

    sent: list[str] = []
    original = fake.fake._ws.send

    async def capture(text):
        sent.append(text)
        await original(text)

    fake.fake._ws.send = capture
    await asyncio.sleep(1.2)
    await server.request(MsgType.LOOK, **look_fields(0.2, 0.1))
    await server.request(MsgType.GET_DIAG)
    kinds = set()
    for text in sent:
        msg = json.loads(text)
        kinds.add(msg["type"])
        validate(msg)
    assert {"presence", "state", "diag", "ack"} <= kinds
