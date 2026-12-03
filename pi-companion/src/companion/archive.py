"""The archive (M6, T4): every question Claude answered and its answer, kept on the Pi, searchable.

SQLite with full-text search (FTS5) in ``state/archive.db``; switchable, and entries older than a
number of days are deleted (default 90). Nothing leaves the Pi; the panel (behind its password)
searches, copies and deletes. The search text is never logged.
"""

from __future__ import annotations

import contextlib
import json
import logging
import re
import sqlite3
import threading
import time
from pathlib import Path
from typing import Any

log = logging.getLogger(__name__)

KEEP_DAYS = 90
KEEP_RANGE = (1, 3650)
MAX_RESULTS = 50
_SCHEMA = """
CREATE TABLE IF NOT EXISTS entries (
    id INTEGER PRIMARY KEY,
    ts REAL NOT NULL,
    lang TEXT, source TEXT, question TEXT NOT NULL, answer TEXT NOT NULL,
    model TEXT, cost REAL, tools TEXT, sources TEXT, interrupted INTEGER DEFAULT 0
);
CREATE VIRTUAL TABLE IF NOT EXISTS entries_fts USING fts5(
    question, answer, content='entries', content_rowid='id', tokenize='unicode61 remove_diacritics 2'
);
CREATE TRIGGER IF NOT EXISTS entries_ai AFTER INSERT ON entries BEGIN
    INSERT INTO entries_fts(rowid, question, answer) VALUES (new.id, new.question, new.answer);
END;
CREATE TRIGGER IF NOT EXISTS entries_ad AFTER DELETE ON entries BEGIN
    INSERT INTO entries_fts(entries_fts, rowid, question, answer)
        VALUES ('delete', old.id, old.question, old.answer);
END;
CREATE TABLE IF NOT EXISTS attachments (
    entry_id INTEGER NOT NULL, n INTEGER NOT NULL, name TEXT, media_type TEXT, data BLOB,
    PRIMARY KEY (entry_id, n)
);
CREATE TRIGGER IF NOT EXISTS entries_ad_files AFTER DELETE ON entries BEGIN
    DELETE FROM attachments WHERE entry_id = old.id;
END;
"""


def fts_query(text: str) -> str:
    """Words typed in the search box as an FTS5 query: every word must match (as a word start)."""
    words = re.findall(r"\w+", text.lower())
    return " ".join(f'"{w}"*' for w in words[:12])


class Archive:
    def __init__(self, path: Path, settings_path: Path | None = None) -> None:
        self._path = path
        self._settings_path = settings_path
        self.on = True
        self.keep_days = KEEP_DAYS
        with contextlib.suppress(OSError, ValueError, TypeError, AttributeError):
            if settings_path is not None:
                data = json.loads(settings_path.read_text())
                self.on = bool(data.get("on", True))
                keep = int(data.get("keep_days", KEEP_DAYS))
                if KEEP_RANGE[0] <= keep <= KEEP_RANGE[1]:
                    self.keep_days = keep
        self._lock = threading.Lock()
        path.parent.mkdir(parents=True, exist_ok=True)
        self._db = sqlite3.connect(str(path), check_same_thread=False)
        with contextlib.suppress(OSError):
            path.chmod(0o600)  # conversations: readable by the companion's user only
        self._db.row_factory = sqlite3.Row
        with self._lock:
            self._db.executescript(_SCHEMA)
            self._db.commit()
        self.purge()

    def close(self) -> None:
        with self._lock:
            self._db.close()

    # ------------------------------------------------------------------ settings
    def _save(self) -> None:
        if self._settings_path is None:
            return
        self._settings_path.parent.mkdir(parents=True, exist_ok=True)
        self._settings_path.write_text(json.dumps({"on": self.on, "keep_days": self.keep_days}))

    def set_on(self, on: bool) -> str:
        self.on = on
        self._save()
        return "archive on: Claude's answers are kept on the Pi" if on else "archive off: nothing new is kept"

    def set_keep(self, days: int) -> str:
        if not KEEP_RANGE[0] <= days <= KEEP_RANGE[1]:
            return f"refused: {KEEP_RANGE[0]} to {KEEP_RANGE[1]} days"
        self.keep_days = days
        self._save()
        gone = self.purge()
        return f"answers are kept {days} days" + (f" ({gone} older ones deleted)" if gone else "")

    # ------------------------------------------------------------------ writing
    def add(
        self,
        question: str,
        answer: str,
        lang: str = "en",
        source: str = "voice",
        last: dict[str, Any] | None = None,
        interrupted: bool = False,
        attachments: list[Any] | None = None,
    ) -> int | None:
        """Keep one exchange, with the pictures and documents of a workspace question
        (workspace.Attachment); returns its id (None when the archive is off or the text is empty)."""
        if not self.on or not question.strip() or not answer.strip():
            return None
        last = last or {}
        row = (
            time.time(), lang, source, question.strip(), answer.strip(),
            last.get("model"), last.get("cost_usd"),
            json.dumps(sorted(set(last.get("tools") or []))), json.dumps(last.get("sources") or []),
            1 if interrupted else 0,
        )  # fmt: skip
        with self._lock:
            cur = self._db.execute(
                "INSERT INTO entries (ts, lang, source, question, answer, model, cost, tools, sources,"
                " interrupted) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                row,
            )
            for n, a in enumerate(attachments or []):
                self._db.execute(
                    "INSERT INTO attachments (entry_id, n, name, media_type, data) VALUES (?, ?, ?, ?, ?)",
                    (cur.lastrowid, n, a.name, a.media_type, a.data),
                )
            self._db.commit()
            return cur.lastrowid

    def delete(self, entry_id: int) -> bool:
        with self._lock:
            cur = self._db.execute("DELETE FROM entries WHERE id = ?", (entry_id,))
            self._db.commit()
            return cur.rowcount > 0

    def clear(self) -> int:
        with self._lock:
            cur = self._db.execute("DELETE FROM entries")
            self._db.commit()
            return cur.rowcount

    def purge(self) -> int:
        """Delete entries older than keep_days."""
        cutoff = time.time() - self.keep_days * 86400
        with self._lock:
            cur = self._db.execute("DELETE FROM entries WHERE ts < ?", (cutoff,))
            self._db.commit()
            if cur.rowcount:
                log.info("archive: %d entries older than %d days deleted", cur.rowcount, self.keep_days)
            return cur.rowcount

    # ------------------------------------------------------------------ reading
    def search(
        self, text: str = "", limit: int = MAX_RESULTS, before_id: int | None = None
    ) -> list[dict[str, Any]]:
        """Newest first; with text, only the entries whose question or answer has all its words."""
        limit = max(1, min(MAX_RESULTS, limit))
        where, args = [], []
        query = fts_query(text)
        if query:
            where.append("e.id IN (SELECT rowid FROM entries_fts WHERE entries_fts MATCH ?)")
            args.append(query)
        if before_id is not None:
            where.append("e.id < ?")
            args.append(before_id)
        sql = "SELECT e.* FROM entries e" + (" WHERE " + " AND ".join(where) if where else "")
        sql += " ORDER BY e.id DESC LIMIT ?"
        with self._lock:
            try:
                rows = self._db.execute(sql, (*args, limit)).fetchall()
            except sqlite3.OperationalError as exc:  # a query FTS5 cannot read
                log.info("archive: search not understood (%s)", exc)
                return []
            files: dict[int, list[dict[str, Any]]] = {}
            if rows:
                ids = [r["id"] for r in rows]
                for f in self._db.execute(
                    "SELECT entry_id, n, name, media_type, length(data) AS size FROM attachments"
                    f" WHERE entry_id IN ({','.join('?' * len(ids))}) ORDER BY entry_id, n",
                    ids,
                ):
                    files.setdefault(f["entry_id"], []).append(
                        {"n": f["n"], "name": f["name"], "media_type": f["media_type"], "size": f["size"]}
                    )
        return [{**self._entry(r), "attachments": files.get(r["id"], [])} for r in rows]

    def attachment(self, entry_id: int, n: int) -> tuple[str, str, bytes] | None:
        """(name, media type, the file) of an entry's picture or document."""
        with self._lock:
            row = self._db.execute(
                "SELECT name, media_type, data FROM attachments WHERE entry_id = ? AND n = ?", (entry_id, n)
            ).fetchone()
        return (row["name"], row["media_type"], bytes(row["data"])) if row else None

    @staticmethod
    def _entry(r: sqlite3.Row) -> dict[str, Any]:
        return {
            "id": r["id"],
            "when": time.strftime("%Y-%m-%d %H:%M", time.localtime(r["ts"])),
            "lang": r["lang"],
            "source": r["source"],
            "question": r["question"],
            "answer": r["answer"],
            "model": r["model"],
            "cost": r["cost"],
            "tools": json.loads(r["tools"] or "[]"),
            "sources": json.loads(r["sources"] or "[]"),
            "interrupted": bool(r["interrupted"]),
        }

    def count(self) -> int:
        with self._lock:
            return int(self._db.execute("SELECT COUNT(*) FROM entries").fetchone()[0])

    def status(self) -> dict[str, Any]:
        return {"on": self.on, "keep_days": self.keep_days, "count": self.count()}

    def describe(self) -> str:
        s = self.status()
        return f"archive {'on' if s['on'] else 'off'}: {s['count']} answers, kept {s['keep_days']} days"
