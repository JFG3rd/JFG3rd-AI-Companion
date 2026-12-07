"""The audio link's binary frames, the same as p4-body-firmware/lib/BodyModel/src/AudioFrame.h.

Little endian: b"AU", version 1, kind, sequence (u16), payload bytes (u16), payload.
PCM is 16 kHz mono 16-bit; 20 ms (320 samples, 640 bytes) per frame.
"""

from __future__ import annotations

import struct
from dataclasses import dataclass
from enum import IntEnum

SAMPLE_RATE = 16000
FRAME_SAMPLES = 320
FRAME_BYTES = FRAME_SAMPLES * 2
HEADER = struct.Struct("<2sBBHH")
VERSION = 1
MAX_PAYLOAD = 2048


class Kind(IntEnum):
    HELLO = 1  # body -> Pi: device id
    SPEAKER_PCM = 2  # Pi -> body
    MIC_PCM = 3  # body -> Pi
    SPEAKER_END = 4  # Pi -> body: play out what is buffered
    SPEAKER_STOP = 5  # Pi -> body: stop now
    CAPTURE_START = 6
    CAPTURE_STOP = 7
    VOLUME = 8  # Pi -> body: one byte, 0..100
    MIC_REF = 9  # body -> Pi: 20 ms of mic and echo reference, interleaved (the echo test)
    REF_TEST = 10  # Pi -> body: one byte, 1 = send MIC_REF, 0 = stop
    BARGE_IN = 11  # body -> Pi: no payload; someone talks over the robot (cleaned MIC_PCM follows)
    BARGE_MODE = 12  # Pi -> body: two bytes, on (1/0) and the margin in dB
    MUTE = 13  # Pi -> body: one byte, the speaker mute on (1) / off (0); the body saves it
    VOLUME_MAX = 14  # Pi -> body: one byte, 20..100: the codec's volume at volume 100 (saved; 2026-12-07)


@dataclass(frozen=True)
class Frame:
    kind: Kind
    seq: int
    payload: bytes


def encode(kind: Kind, seq: int, payload: bytes = b"") -> bytes:
    if len(payload) > MAX_PAYLOAD:
        raise ValueError("audio payload too large")
    return HEADER.pack(b"AU", VERSION, int(kind), seq & 0xFFFF, len(payload)) + payload


def decode(data: bytes) -> Frame:
    if len(data) < HEADER.size:
        raise ValueError("short audio frame")
    magic, version, kind, seq, length = HEADER.unpack_from(data)
    if magic != b"AU" or version != VERSION:
        raise ValueError("not an audio frame")
    if length > MAX_PAYLOAD or HEADER.size + length > len(data):
        raise ValueError("bad audio frame length")
    k = Kind(kind)  # ValueError for an unknown kind
    if k in (Kind.SPEAKER_PCM, Kind.MIC_PCM, Kind.MIC_REF) and length % 2:
        raise ValueError("odd PCM length")
    return Frame(k, seq, bytes(data[HEADER.size : HEADER.size + length]))
