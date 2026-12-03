"""The workspace (T5): the conversation log, typed messages with pictures, and the panel's chat channel."""

from __future__ import annotations

import base64
import io
import json
from pathlib import Path
from typing import Any

import pytest
from websockets.asyncio.client import connect

from companion.llm.claude import MAX_TOKENS, MAX_TOKENS_SCREEN, ClaudeError, plain_history, user_text
from companion.workspace import ConversationLog, check_attachments, describe, docx_text, guess_lang
from test_claude import make
from test_web_panel import PASSWORD, http_get, panel, recv_type, token_from  # noqa: F401


def png_b64(size: tuple[int, int] = (40, 30)) -> str:
    from PIL import Image

    buf = io.BytesIO()
    Image.new("RGB", size, (200, 30, 30)).save(buf, "PNG")
    return base64.b64encode(buf.getvalue()).decode()


def test_guess_lang() -> None:
    assert guess_lang("Wie wird das Wetter morgen in Bonn?") == "de"
    assert guess_lang("What is the weather like tomorrow?") == "en"
    assert guess_lang("Grüße") == "de"
    assert guess_lang("") == "en"


def docx_bytes(paragraphs: list[str]) -> bytes:
    import zipfile

    w = "http://schemas.openxmlformats.org/wordprocessingml/2006/main"
    body = "".join(f"<w:p><w:r><w:t>{t}</w:t></w:r></w:p>" for t in paragraphs)
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        z.writestr("word/document.xml", f'<w:document xmlns:w="{w}"><w:body>{body}</w:body></w:document>')
    return buf.getvalue()


def b64(raw: bytes) -> str:
    return base64.b64encode(raw).decode()


def pic() -> dict[str, str]:
    return {"media_type": "image/png", "data": png_b64()}


def test_check_attachments() -> None:
    assert check_attachments(None) == []
    (img,) = check_attachments([pic()])
    assert (
        img.is_image and img.block["source"]["media_type"] == "image/png" and img.data.startswith(b"\x89PNG")
    )
    with pytest.raises(ValueError, match="at most 4"):
        check_attachments([pic()] * 5)
    with pytest.raises(ValueError, match="JPEG, PNG"):
        check_attachments([{"media_type": "text/html", "data": "PGI+"}])
    with pytest.raises(ValueError, match="unreadable"):
        check_attachments([{"media_type": "image/png", "data": "not base64!"}])


def test_documents() -> None:
    pdf, word, txt = check_attachments(
        [],
        [
            {"name": "report.pdf", "media_type": "application/pdf", "data": b64(b"%PDF-1.4 ...")},
            {"name": "letter.docx", "media_type": "", "data": b64(docx_bytes(["Dear Jesse,", "hello."]))},
            {"name": "notes.md", "media_type": "text/markdown", "data": b64("# Notes\nÄpfel".encode())},
        ],
    )
    source = {"type": "base64", "media_type": "application/pdf", "data": b64(b"%PDF-1.4 ...")}
    assert pdf.block == {"type": "document", "title": "report.pdf", "source": source}
    assert word.block["source"] == {"type": "text", "media_type": "text/plain", "data": "Dear Jesse,\nhello."}
    assert word.data.startswith(b"PK") and txt.block["source"]["data"] == "# Notes\nÄpfel"
    assert describe([pdf, word]) == "[report.pdf, letter.docx]"
    assert describe(check_attachments([pic(), pic()])) == "[2 pictures]"
    with pytest.raises(ValueError, match="not a PDF"):
        check_attachments([], [{"name": "x.pdf", "media_type": "application/pdf", "data": b64(b"hello")}])
    with pytest.raises(ValueError, match="PDF, Word"):
        check_attachments([], [{"name": "x.exe", "media_type": "", "data": b64(b"MZ")}])
    with pytest.raises(ValueError, match="Word file"):
        check_attachments([], [{"name": "x.docx", "media_type": "", "data": b64(b"not a zip")}])
    with pytest.raises(ValueError, match="at most 3"):
        check_attachments([], [{"name": "a.txt", "data": b64(b"a")}] * 4)
    assert docx_text(docx_bytes(["a", "b"])) == "a\nb"


def test_log_events_and_reset() -> None:
    log = ConversationLog()
    events: list[dict[str, Any]] = []
    stop = log.listen(events.append)
    log.question("hi", "workspace", check_attachments([pic()], [{"name": "a.txt", "data": b64(b"x")}]))
    a = log.answer("claude-haiku-5-5")
    log.delta(a, "Hel")
    log.delta(a, "lo")
    log.done(a, model="claude-haiku-5-5", cost=0.001, sources=[], interrupted=False, error=None)
    ops = [e["op"] for e in events]
    assert ops == ["add", "add", "delta", "delta", "done"]
    assert events[0]["turn"]["images"][0].startswith("data:image/jpeg;base64,")
    assert events[0]["turn"]["files"] == ["a.txt"]
    assert log.turns[1]["text"] == "Hello" and log.turns[1]["busy"] is False
    log.reset()
    assert events[-1] == {"op": "reset", "conv": 2, "turns": []}
    stop()
    log.question("again", "voice")
    assert len(events) == 6  # no longer listening


def test_typed_notes() -> None:
    assert user_text("hi", "en", typed="spoken").startswith("[Typed, English, ")
    assert user_text("hi", "de", typed="screen").startswith("[Typed, on screen, ")


async def test_typed_message_with_a_picture_is_logged_and_kept(tmp_path: Path) -> None:
    chat, client = make(tmp_path)
    chat.log = log = ConversationLog()
    events: list[dict[str, Any]] = []
    log.listen(events.append)
    pics = check_attachments([pic()], [{"name": "a.txt", "data": b64(b"some text")}])
    said = "".join([p async for p in chat.stream("What is this?", "en", attachments=pics, typed="screen",
                                                  source="workspace")])  # fmt: skip
    assert said == "Hello there."
    call = client.beta.messages.calls[0]
    assert call["max_tokens"] == MAX_TOKENS_SCREEN
    content = call["messages"][0]["content"]
    assert [b["type"] for b in content] == ["image", "document", "text"]
    assert content[2]["text"].startswith("[Typed, on screen, ")
    assert [t["role"] for t in log.turns] == ["user", "assistant"]
    assert log.turns[0]["source"] == "workspace" and log.turns[1]["text"] == "Hello there."
    assert events[-1]["op"] == "done" and events[-1]["error"] is None
    assert chat.status()["turns"] == 1 and not chat.busy
    # Spoken questions keep the short limit; the picture question survives a change of model.
    _ = [p async for p in chat.stream("and now?", "en")]
    assert client.beta.messages.calls[1]["max_tokens"] == MAX_TOKENS
    plain = plain_history(chat.messages)
    assert plain[0]["content"][0]["type"] == "image" and plain[1]["role"] == "assistant"
    chat.forget()
    assert log.turns == []


async def test_an_error_is_logged_on_the_answer(tmp_path: Path) -> None:
    chat, client = make(tmp_path)
    chat.log = log = ConversationLog()
    client.beta.messages.error = RuntimeError("boom")
    with pytest.raises(ClaudeError):
        _ = [p async for p in chat.stream("hi", "en")]
    assert log.turns[-1]["error"] and log.turns[-1]["busy"] is False and not chat.busy


async def test_one_answer_at_a_time(tmp_path: Path) -> None:
    chat, _ = make(tmp_path)
    chat.busy = True
    with pytest.raises(ClaudeError, match="still answering"):
        _ = [p async for p in chat.stream("hi", "en")]


class FakeListen:
    def __init__(self) -> None:
        self.asked: list[tuple[Any, ...]] = []

    def status(self) -> None:
        return None

    async def ask_typed(self, text: str, lang: str, attachments: Any, speak: bool) -> None:
        self.asked.append((text, lang, len(attachments), speak))


async def test_panel_chat_channel(panel):  # noqa: F811
    log = ConversationLog()
    log.question("earlier", "voice")
    panel._runner.workspace = log
    panel._runner.listen = listen = FakeListen()
    assert (await http_get(panel.port, "/workspace"))[0] == 200
    _, page = await http_get(panel.port, "/")
    async with connect(f"ws://127.0.0.1:{panel.port}/ws?token={token_from(page)}") as ws:
        first = await recv_type(ws, "chat")
        assert first["op"] == "reset" and first["turns"][0]["text"] == "earlier"
        await ws.send(json.dumps({"type": "chat", "id": 7, "text": "Was ist das?", "images": [pic()],
                                  "files": [{"name": "a.txt", "data": b64(b"x")}],
                                  "speak": False, "lang": "auto"}))  # fmt: skip
        result = await recv_type(ws, "result")
        assert result["ok"] and listen.asked == [("Was ist das?", "de", 2, False)]
        await ws.send(json.dumps({"type": "chat", "id": 8, "text": "  "}))
        assert not (await recv_type(ws, "result"))["ok"]
        await ws.send(json.dumps({"type": "chat", "id": 9, "text": "x" * 70_000}))
        assert "too long" in (await recv_type(ws, "result"))["text"]
        log.question("live", "voice")
        event = await recv_type(ws, "chat")
        assert event["op"] == "add" and event["turn"]["text"] == "live"


async def test_typed_message_answer_only_on_screen(server, tmp_path) -> None:  # type: ignore[no-untyped-def]
    from companion.archive import Archive
    from companion.audio.listening import ListenService
    from companion.audio.stt import WhisperStt

    spoken: list[str] = []

    async def say_stream(sentences, lang: str) -> bool:  # type: ignore[no-untyped-def]
        spoken.extend([s async for s in sentences])
        return True

    class Brain:
        def __init__(self) -> None:
            self.busy = False
            self.last = {"first_s": 1.0, "model": "claude-haiku-5-5", "cost_usd": 0.001}
            self.calls: list[tuple[Any, ...]] = []

        async def stream(self, text: str, lang: str, **kw: Any):  # type: ignore[no-untyped-def]
            self.calls.append((text, lang, kw))
            yield "A red square. "

        def take_notice(self) -> None:
            return None

    svc = ListenService(server, WhisperStt(tmp_path / "stt"), tmp_path / "l.json", tmp_path / "wake")
    svc.brain = brain = Brain()
    svc.say_stream = say_stream
    svc.archive = Archive(tmp_path / "a.db")
    pics = check_attachments([pic()])
    await svc.ask_typed("What is it?", "en", pics, speak=False)
    assert spoken == []  # only written
    text, _, kw = brain.calls[0]
    assert text == "What is it?" and kw["typed"] == "screen" and kw["attachments"] == pics
    entry = svc.archive.search()[0]
    assert entry["question"] == "What is it? [1 picture]" and entry["source"] == "workspace"
    assert entry["attachments"] == [
        {"n": 0, "name": "picture 1", "media_type": "image/png", "size": len(pics[0].data)}
    ]
    assert svc.archive.attachment(entry["id"], 0) == ("picture 1", "image/png", pics[0].data)
    svc.archive.delete(entry["id"])
    assert svc.archive.attachment(entry["id"], 0) is None  # deleted with its entry
    await svc.ask_typed("Say it", "en", None, speak=True)
    assert spoken == ["A red square."] and brain.calls[1][2]["typed"] == "spoken"
    brain.busy = True
    with pytest.raises(ClaudeError):
        await svc.ask_typed("again", "en")


async def test_archive_files_are_served_behind_the_password(panel, tmp_path):  # noqa: F811
    from companion.archive import Archive

    panel._runner.archive = archive = Archive(tmp_path / "a.db")
    pdf = check_attachments([], [{"name": "my report.pdf", "media_type": "application/pdf",
                                   "data": b64(b"%PDF-1.4 x")}])  # fmt: skip
    entry_id = archive.add("Summarise", "It says x.", attachments=pdf)
    assert (await http_get(panel.port, f"/archive-file/{entry_id}/0", password=None))[0] == 401
    status, body = await http_get(panel.port, f"/archive-file/{entry_id}/0")
    assert status == 200 and body == b"%PDF-1.4 x"
    assert (await http_get(panel.port, f"/archive-file/{entry_id}/1"))[0] == 404
    archive.close()
