"""Emotion and gesture tags in Claude's answers (slice C): read, taken out, shown as the sentence plays."""

from __future__ import annotations

import asyncio

from companion.cli import CommandRunner
from companion.llm.claude import system_prompt
from companion.llm.sentences import sentences
from companion.llm.tags import Tag, TagFilter, split_tags, strip_tags
from companion.workspace import ConversationLog
from test_audio import FakeTts, body_audio  # noqa: F401
from test_claude import make


def test_split_tags() -> None:
    assert split_tags("[happy] Sure, gladly!") == ("Sure, gladly!", [Tag("emotion", "happy", 0.7)])
    text, tags = split_tags("[nod][Excited 0.9] Yes! It works.")
    assert text == "Yes! It works."
    assert tags == [Tag("gesture", "nod", 1.0), Tag("emotion", "excited", 0.9)]
    assert split_tags("Okay [curious] then.") == ("Okay then.", [Tag("emotion", "curious", 0.7)])
    # Not tags: unknown words, numbers, a strength out of range.
    for kept in ("See [1] and [sic].", "[happy 2] hm", "[dancing] la"):
        assert split_tags(kept) == (kept, [])
    assert strip_tags("[sad 0.4] Oh no.") == "Oh no."
    # M7: Claude may lean in; the other new head gestures come with emotions and speech, not tags.
    assert split_tags("[lean_in] I am sorry.") == ("I am sorry.", [Tag("gesture", "lean_in", 1.0)])
    assert split_tags("[tilt] hm")[1] == []


def test_filter_takes_tags_out_of_a_stream() -> None:
    f = TagFilter()
    out = (
        "".join(f.feed(p) for p in ["[hap", "py] Hello", " there. [cur", "ious] What", " now? [1]"])
        + f.flush()
    )
    assert out == "Hello there. What now? [1]"
    f = TagFilter()
    assert f.feed("A list [") == "A list "
    assert f.feed("x] ok") == "[x] ok"  # not a tag: given back


async def test_tags_pass_the_sentence_splitter() -> None:
    async def pieces():
        for p in ["[happy] Great to hear", " from you. [nod] Yes, I can do that", " for you."]:
            yield p

    said = [s async for s in sentences(pieces())]
    assert said == ["[happy] Great to hear from you.", "[nod] Yes, I can do that for you."]


def test_prompt_asks_for_tags_only_when_on() -> None:
    assert "[nod]" in system_prompt({}) and "[nod]" not in system_prompt({}, emotions=False)


async def test_workspace_and_reply_never_show_tags(tmp_path) -> None:  # type: ignore[no-untyped-def]
    chat, client = make(tmp_path)
    client.beta.messages.pieces = ["[hap", "py] Hello ", "there."]
    chat.log = log = ConversationLog()
    assert await chat.reply("hi", "en") == "Hello there."
    assert log.turns[-1]["text"] == "Hello there."
    assert "[happy]" in str(chat.messages[-1]["content"])  # Claude's own text keeps them
    assert "emotions on" in chat.set_emotions(True) and chat.status()["emotions"] is True


async def test_say_stream_shows_each_tag_as_its_sentence_starts(server, fake, body_audio):  # noqa: F811
    tts = FakeTts()
    runner = CommandRunner(server, server.latency, tts=tts)

    async def answer():
        yield "[happy] Hello there."
        yield "[nod] Yes, I can."
        yield "[curious]"  # a tag on its own: shown at the end

    assert await runner.say_stream(answer(), "en")
    await asyncio.wait_for(runner._speaking, 5)
    assert [t for _, t, _ in tts.said] == ["Hello there.", "Yes, I can."]  # Piper never gets a tag
    await asyncio.sleep(0.1)
    got = [(m["type"], m["name"]) for m in fake.fake.received if m.get("type") in ("emotion", "gesture")]
    assert got == [("emotion", "happy"), ("gesture", "nod"), ("emotion", "curious")]
    runner.calm_later(0.05)
    await asyncio.sleep(0.2)
    last = [m for m in fake.fake.received if m.get("type") == "emotion"][-1]
    assert last["name"] == "neutral"  # calm again after the answer


def test_a_yes_nods_and_a_no_shakes() -> None:
    from companion.llm.tags import implied_gesture

    nod, shake = Tag("gesture", "nod", 1.0), Tag("gesture", "shake", 1.0)
    assert implied_gesture("Yes, Boston is the capital of Massachusetts.", []) == nod
    assert implied_gesture("That's right, it is.", []) == nod
    assert implied_gesture("Genau, das stimmt.", []) == nod
    assert implied_gesture("„Ja“, sagt sie.", []) == nod
    assert implied_gesture("No, the capital is Washington.", []) == shake
    assert implied_gesture("Nein, leider nicht.", []) == shake
    assert implied_gesture("Nobody knows.", []) is None  # a word, not "no"
    assert implied_gesture("Yesterday it rained.", []) is None
    assert implied_gesture("Yes, of course.", [nod]) is None  # Claude nodded already


async def test_say_stream_nods_on_a_yes_without_a_tag(server, fake, body_audio, tmp_path):  # noqa: F811
    chat, _ = make(tmp_path)
    runner = CommandRunner(server, server.latency, tts=FakeTts())
    runner.claude = chat

    async def answer():
        yield "[happy] Yes, Boston is the capital."
        yield "No other city is."  # not the first sentence: no shake

    assert await runner.say_stream(answer(), "en")
    await asyncio.wait_for(runner._speaking, 5)
    await asyncio.sleep(0.1)
    got = [(m["type"], m["name"]) for m in fake.fake.received if m.get("type") in ("emotion", "gesture")]
    assert got == [("emotion", "happy"), ("gesture", "nod")]
