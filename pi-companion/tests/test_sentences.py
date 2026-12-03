"""Cutting Claude's stream into sentences (slice B) and pacing speech after a pause."""

from __future__ import annotations

import asyncio
import time

from companion.audio.frames import Kind
from companion.audio.hub import AudioHub
from companion.llm.sentences import sentences


def cut(text: str, step: int = 5) -> list[str]:
    async def pieces():  # type: ignore[no-untyped-def]
        for i in range(0, len(text), step):
            yield text[i : i + step]

    async def run() -> list[str]:
        return [s async for s in sentences(pieces())]

    return asyncio.run(run())


def test_sentences_as_they_complete() -> None:
    assert cut("Okay. It is four degrees right now. Rain comes later!") == [
        "Okay. It is four degrees right now.",  # a very short one waits for the next
        "Rain comes later!",
    ]
    assert cut("Ich war bei Dr. Weber, z. B. am 3.5. um 10 Uhr. Passt das?") == [
        "Ich war bei Dr. Weber, z. B. am 3.5. um 10 Uhr.",  # abbreviations and dates stay
        "Passt das?",
    ]
    assert cut("Yes!") == ["Yes!"]
    assert cut("First line here\nSecond line") == ["First line here", "Second line"]
    long = ", ".join(["one more thing to say"] * 20) + "."
    parts = cut(long, 9)
    assert len(parts) > 1 and all(len(p) <= 222 for p in parts) and " ".join(parts) == long


def test_speech_paced_afresh_after_a_pause() -> None:
    """A pause between sentences must not make the Pi burst the next one at the body."""
    hub = AudioHub(lead_s=0.2)
    sent: list[float] = []

    async def send(kind: Kind, payload: bytes = b"") -> None:
        if kind == Kind.SPEAKER_PCM:
            sent.append(time.monotonic())

    hub._send = send  # type: ignore[method-assign]
    second = 16000  # 0.5 s of 16 kHz 16-bit audio

    async def chunks():  # type: ignore[no-untyped-def]
        yield b"\0" * second
        await asyncio.sleep(0.6)  # Claude still writing the next sentence
        yield b"\0" * second

    asyncio.run(hub.play(chunks()))
    after_pause = [t for t in sent if t - sent[0] > 0.55]
    # Without pacing afresh all of the second half would go out at once.
    assert after_pause[-1] - after_pause[0] > 0.15


def test_a_long_first_sentence_starts_at_a_comma() -> None:
    text = "Leaves change colour in autumn, because the green chlorophyll breaks down. Then red shows."
    assert cut(text) == [
        "Leaves change colour in autumn,",  # speech starts here, the rest follows
        "because the green chlorophyll breaks down.",
        "Then red shows.",
    ]
