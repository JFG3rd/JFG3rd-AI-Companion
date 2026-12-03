"""Remembers, per body figure, how big the face and the body should be.

The real head is the same whatever is drawn below it, but a robot body and a
person look different under it, so each figure keeps its own face size
(face_style "size", on the head) and body size (body_style "scale", on the
body). Changing a size stores it for the body's current figure; switching the
figure applies that figure's sizes. Kept in a small JSON file on the Pi.
"""

from __future__ import annotations

import json
import logging
from pathlib import Path

log = logging.getLogger(__name__)

KEYS = ("face_width", "face_height", "body_scale")
# Until a size is set for a figure: the face 75 % wide under every figure except the white robot
# ("a quarter slimmer", user 2026-12-03; the white robot's helmet face stays as it is).
DEFAULTS: dict[str, dict[str, int]] = {
    figure: {"face_width": 75} for figure in ("neutral", "feminine", "masculine", "robot")
}


class LooksMemory:
    def __init__(self, path: Path | None = None) -> None:
        self._path = path
        self._sizes: dict[str, dict[str, int]] = {}
        if path is not None and path.exists():
            try:
                data = json.loads(path.read_text())
                for fig, sizes in data.get("sizes", {}).items():
                    if not isinstance(sizes, dict):
                        continue
                    if "face_size" in sizes:  # from before width and height: one size for both
                        sizes.setdefault("face_width", sizes["face_size"])
                        sizes.setdefault("face_height", sizes["face_size"])
                    self._sizes[str(fig)] = {k: int(v) for k, v in sizes.items() if k in KEYS}
            except (OSError, ValueError, AttributeError) as exc:
                log.warning("ignoring unreadable %s: %s", path, exc)

    def sizes(self, figure: str) -> dict[str, int]:
        """The sizes remembered for this figure, over its defaults (may be empty)."""
        return {**DEFAULTS.get(figure, {}), **self._sizes.get(figure, {})}

    def remember(self, figure: str | None, key: str, value: float) -> None:
        if not figure or key not in KEYS:
            return
        self._sizes.setdefault(figure, {})[key] = round(value)
        self._save()

    def _save(self) -> None:
        if self._path is None:
            return
        try:
            self._path.parent.mkdir(parents=True, exist_ok=True)
            tmp = self._path.with_suffix(".tmp")
            tmp.write_text(json.dumps({"sizes": self._sizes}, indent=2, sort_keys=True) + "\n")
            tmp.replace(self._path)  # never a half-written file
        except OSError as exc:
            log.warning("could not save %s: %s", self._path, exc)
