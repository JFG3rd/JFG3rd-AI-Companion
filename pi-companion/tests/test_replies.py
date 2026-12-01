"""Simple replies to what the robot heard (M4 slice C)."""

from __future__ import annotations

import time

from companion.audio.replies import reply_for

AFTERNOON = time.strptime("2026-12-01 16:05", "%Y-%m-%d %H:%M")  # a Tuesday


def test_canned_answers_in_the_language_heard() -> None:
    assert reply_for("What time is it?", "en", "canned", AFTERNOON) == "It is 4:05 pm."
    assert reply_for("Wie spät ist es?", "de", "canned", AFTERNOON) == "Es ist 16:05 Uhr."
    assert reply_for("What's the date today?", "en", "canned", AFTERNOON) == "Today is Tuesday, December 1."
    assert (
        reply_for("Welcher Tag ist heute?", "de", "canned", AFTERNOON)
        == "Heute ist Dienstag, der 1. Dezember."
    )
    assert reply_for("Hello robot.", "en", "canned", AFTERNOON) == "Hello! Nice to hear you."
    assert reply_for("Danke schön!", "de", "canned", AFTERNOON) == "Gern geschehen."
    assert reply_for("How are you?", "en", "canned", AFTERNOON).startswith("I'm fine")


def test_anything_else_is_said_back_and_off_says_nothing() -> None:
    assert reply_for("The cat is asleep.", "en", "canned", AFTERNOON) == "You said: The cat is asleep."
    assert reply_for("Die Katze schläft.", "de", "echo") == "Du hast gesagt: Die Katze schläft."
    assert reply_for("What time is it?", "en", "echo") == "You said: What time is it?"
    assert reply_for("What time is it?", "en", "off") is None
    assert reply_for("  ", "en", "canned") is None
    assert reply_for("Hello", "fr", "echo") == "You said: Hello"  # other languages: English
