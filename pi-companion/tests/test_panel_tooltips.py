"""Every button and control on Companion Control explains itself on hover (user, 2026-12-10):
a title on the control, or on the label around it."""

from html.parser import HTMLParser
from pathlib import Path

STATIC = Path(__file__).parents[1] / "src" / "companion" / "web" / "static"
CONTROLS = {"button", "input", "select", "textarea", "a"}


class _Tips(HTMLParser):
    def __init__(self) -> None:
        super().__init__()
        self.labels: list[bool] = []  # open <label>s: titled or not
        self.missing: list[str] = []

    def handle_starttag(self, tag: str, attrs: list[tuple[str, str | None]]) -> None:
        a = dict(attrs)
        if tag == "label":
            self.labels.append(bool(a.get("title")))
            return
        if tag not in CONTROLS or a.get("type") == "hidden":
            return
        if a.get("title") or any(self.labels):
            return
        self.missing.append(f"line {self.getpos()[0]}: <{tag} {' '.join(f'{k}={v}' for k, v in attrs)}>")

    def handle_endtag(self, tag: str) -> None:
        if tag == "label" and self.labels:
            self.labels.pop()


def test_every_control_on_the_panel_has_a_tooltip() -> None:
    p = _Tips()
    p.feed((STATIC / "index.html").read_text())
    assert p.missing == []
