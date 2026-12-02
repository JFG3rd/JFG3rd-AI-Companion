"""The profile (profile.py): places by network, notes by voice and panel, what Claude is told."""

from __future__ import annotations

import asyncio
from pathlib import Path

from companion.audio.commands import CommandContext, match_command, run_command
from companion.cli import parse_command, redact_secret
from companion.profile import Profile
from test_claude import make

NET_HOME, NET_HOSPITAL = "10.1.2", "10.9.8"  # test values only


def profile(tmp_path: Path, net: list[str | None]) -> Profile:
    return Profile(tmp_path / "profile.json", network=lambda: net[0])


def test_place_follows_the_network(tmp_path: Path) -> None:
    net: list[str | None] = [NET_HOME]
    p = profile(tmp_path, net)
    assert p.here() is None
    p.set_place("Home", "Springfield")
    p.set_place("Hospital", "Shelbyville")
    home, hospital = p.places
    assert p.here() == home  # no network tied yet: the first place without one
    assert "Home" in p.place_here(home["id"])
    net[0] = NET_HOSPITAL
    assert p.here() == hospital  # the only place without a network now
    p.place_here(hospital["id"])
    assert p.here() == hospital and home["network"] == NET_HOME
    net[0] = NET_HOME
    assert p.here() == home
    # Saved and read back.
    again = profile(tmp_path, net)
    assert again.here() == home and len(again.places) == 2
    assert "Shelbyville" in p.set_place("Clinic", "Shelbyville", hospital["id"])
    assert p.places[1]["name"] == "Clinic" and len(p.places) == 2
    assert p.remove_place(home["id"]) == "place removed" and p.remove_place("nope").startswith("refused")


def test_notes_and_forgetting_by_words(tmp_path: Path) -> None:
    p = profile(tmp_path, [None])
    assert p.add_note("My sister is called Anna.") == "noted: My sister is called Anna"
    assert p.add_note("my sister is called anna") == "already noted"
    p.add_note("I like green tea")
    assert p.forget_matching("the weather") is None
    gone = p.forget_matching("I like tea")
    assert gone and gone["text"] == "I like green tea"
    assert [n["text"] for n in p.notes] == ["My sister is called Anna"]
    nid = p.notes[0]["id"]
    assert p.edit_note(nid, "My sister Anna lives in Berlin") == "note saved"
    assert p.remove_note(nid) == "note removed" and not p.notes


def test_prompt_has_the_person_place_and_notes(tmp_path: Path) -> None:
    p = profile(tmp_path, [NET_HOME])
    assert p.prompt() == ""
    p.set_field("name", "Sam")
    p.set_field("languages", "English and German")
    p.set_place("Home", "Springfield")
    p.add_note("I like green tea")
    text = p.prompt()
    assert "Name: Sam" in text and "English and German" in text
    assert "now at: Home, in Springfield" in text and "- I like green tea" in text
    assert NET_HOME not in text  # the network itself is not sent
    assert p.set_field("color", "x").startswith("refused")


def test_voice_notes() -> None:
    m = match_command("Hey robot, remember that my sister is called Anna.")
    assert m and m.intent == "remember" and m.text == "my sister is called Anna"
    m = match_command("Merk dir, dass ich Tee mag")
    assert m and m.intent == "remember" and m.text == "ich Tee mag"
    m = match_command("forget that I like tea")
    assert m and m.intent == "forget" and m.text == "I like tea"
    assert match_command("do you remember my sister?") is None
    assert match_command("remember me") is None


def test_voice_notes_run(tmp_path: Path) -> None:
    p = profile(tmp_path, [None])
    told: list[str] = []
    ctx = CommandContext(profile=p, noted=lambda what, lang: told.append(what))

    def run(text: str, lang: str = "en") -> str | None:
        m = match_command(text)
        assert m
        return asyncio.run(run_command(m, lang, ctx))

    assert run("remember that I like green tea") == "Okay, I'll remember that."
    assert run("merk dir dass ich grünen Tee mag", "de") == "Okay, das merke ich mir."
    assert run("remember that I like green tea") == "I know that already."
    assert run("forget that I like tea") == "Okay, I've forgotten that."
    assert run("forget the moon landing") == "I have no note like that."
    assert run("forget about it") is None  # ordinary talk
    assert told == ["Noted: I like green tea", "Noted: ich grünen Tee mag", "Forgotten: I like green tea"]
    assert run_command_without_profile() is None


def run_command_without_profile() -> str | None:
    m = match_command("remember that I like tea")
    assert m
    return asyncio.run(run_command(m, "en", CommandContext()))


def test_claude_reads_the_profile_when_a_conversation_starts(tmp_path: Path) -> None:
    chat, client = make(tmp_path)
    p = profile(tmp_path, [None])
    chat.profile = p
    p.set_field("name", "Sam")
    asyncio.run(chat.reply("hi", "en"))
    first = client.beta.messages.calls[0]["system"]
    assert "Name: Sam" in first
    p.add_note("I like green tea")
    chat.noted("Noted: I like green tea", "en")  # as by voice: added as a turn pair
    asyncio.run(chat.reply("what do I like?", "en"))
    second = client.beta.messages.calls[1]
    assert second["system"] == first  # unchanged within a conversation (the cache)
    assert "Noted: I like green tea" in second["messages"][2]["content"]
    assert [m["role"] for m in second["messages"]] == ["user", "assistant", "user", "assistant", "user"]
    chat.forget()
    asyncio.run(chat.reply("hi again", "en"))
    assert "I like green tea" in client.beta.messages.calls[2]["system"]


def test_console_profile_and_redaction() -> None:
    cmd = parse_command("profile place add Home | Springfield")
    assert cmd and cmd.args == ("place_set", "", "Home", "Springfield")
    cmd = parse_command("profile note edit ab12 I like tea")
    assert cmd and cmd.args == ("note_edit", "ab12", "I like tea")
    cmd = parse_command("profile about")
    assert cmd and cmd.args == ("field", "about", "")
    assert redact_secret("profile note add I like tea") == "profile note add ****"
    assert redact_secret("profile name Sam") == "profile name ****"
    assert redact_secret("profile note remove ab12") == "profile note remove ab12"
    assert redact_secret("profile place here ab12") == "profile place here ab12"


def test_spoken_note_is_tidied_by_claude(tmp_path: Path) -> None:
    chat, client = make(tmp_path)
    said_back = "SAY: Okay, I'll remember that you like Assam tea."
    client.beta.messages.pieces = ["NOTE: Likes Assam tea.\n", said_back]
    p = profile(tmp_path, [None])
    ctx = CommandContext(profile=p, tidy=chat.tidy_note)
    m = match_command("remember that I like ASAN T")
    assert m
    said = asyncio.run(run_command(m, "en", ctx))
    assert said == "Okay, I'll remember that you like Assam tea."
    assert [n["text"] for n in p.notes] == ["Likes Assam tea"]
    call = client.beta.messages.calls[0]
    assert call["model"] == "claude-haiku-5-5" and call["messages"][0]["content"] == "[English] I like ASAN T"
    assert chat.messages == []  # not part of the conversation


def test_note_kept_as_heard_without_claude(tmp_path: Path) -> None:
    chat, _ = make(tmp_path, key=None)
    assert asyncio.run(chat.tidy_note("I like tea", "en")) is None
    chat2, client2 = make(tmp_path / "b")
    client2.beta.messages.pieces = ["Sure, noted."]  # not the two lines: keep the words
    assert asyncio.run(chat2.tidy_note("I like tea", "en")) is None
