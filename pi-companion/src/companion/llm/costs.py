"""What Claude costs (M6): the robot counts its own spending at list prices.

Anthropic does not tell an ordinary API key how much credit is left, so the robot keeps its own
book: each answer's tokens and web searches at the published prices (checked 2026-12-02 on
platform.claude.com/docs/en/about-claude/pricing). You enter the credit on the account on the
panel (again after each top-up); "left" is that minus what the robot spent since. Spending
elsewhere on the same account (the Console, other projects) is not seen.

Budgets: a daily and a monthly limit. Near a limit (80 %) the robot says so once; at the limit
it answers with Haiku (or simple answers, as chosen). Kept in ``state/costs.json``.
"""

from __future__ import annotations

import contextlib
import json
import time
from pathlib import Path
from typing import Any

# USD per million tokens: input, 5-minute cache write, cache read, output.
PRICES = {
    "claude-opus-5-5": (4.0, 5.0, 0.20, 20.0),
    "claude-sonnet-5-5": (2.0, 2.50, 0.10, 10.0),
    "claude-haiku-5-5": (0.10, 0.125, 0.01, 0.50),
}
HAIKU_LONG = (0.50, 0.625, 0.05, 2.50)  # Haiku 5.5 when the prompt is over 100,000 tokens
HAIKU_LONG_FROM = 100_000
SEARCH_USD = 0.01  # $10 per 1000 web searches
NEAR = 0.8  # "near the limit" at 80 % of a budget
LIMIT_ACTIONS = ("haiku", "simple")
BODY_MODES = ("always", "low", "off")  # the body's status bar: always, only when low or near a limit, never


def usage_cost(model: str, usage: Any) -> float:
    """USD for one response's usage (thinking is part of the output tokens)."""

    def n(name: str) -> int:
        return int(getattr(usage, name, 0) or 0)

    fresh, write, read, out = (
        n("input_tokens"), n("cache_creation_input_tokens"), n("cache_read_input_tokens"), n("output_tokens")
    )  # fmt: skip
    prices = PRICES.get(model) or next(
        (p for m, p in PRICES.items() if model.startswith(m)), PRICES["claude-opus-5-5"]
    )
    if model.startswith("claude-haiku-5-5") and fresh + write + read > HAIKU_LONG_FROM:
        prices = HAIKU_LONG
    p_in, p_write, p_read, p_out = prices
    searches = int(getattr(getattr(usage, "server_tool_use", None), "web_search_requests", 0) or 0)
    return (fresh * p_in + write * p_write + read * p_read + out * p_out) / 1e6 + searches * SEARCH_USD


def usd(x: float | None) -> str:
    if x is None:
        return "-"
    return f"{x * 100:.2f}¢" if 0 < abs(x) < 0.01 else f"${x:,.2f}"


class CostBook:
    def __init__(self, path: Path, clock: Any = time.localtime) -> None:
        self._path = path
        self._clock = clock
        self.days: dict[str, float] = {}  # "YYYY-MM-DD" -> USD
        self.total = 0.0
        self.credit: float | None = None  # on the account when entered
        self.credit_since: str | None = None  # when it was entered
        self.spent_since = 0.0  # since the credit was entered
        self.day_budget: float | None = None
        self.month_budget: float | None = None
        self.limit_action = "haiku"
        self.warn_below = 2.0  # USD left
        self.body = "always"
        self._warned: dict[str, str] = {}  # what was said, and on which day (each once a day)
        with contextlib.suppress(OSError, ValueError, TypeError, AttributeError):
            d = json.loads(path.read_text())
            self.days = {str(k): float(v) for k, v in d.get("days", {}).items()}
            self.total = float(d.get("total", 0.0))
            self.credit = None if d.get("credit") is None else float(d["credit"])
            self.credit_since = d.get("credit_since")
            self.spent_since = float(d.get("spent_since", 0.0))
            self.day_budget = None if d.get("day_budget") is None else float(d["day_budget"])
            self.month_budget = None if d.get("month_budget") is None else float(d["month_budget"])
            if d.get("limit_action") in LIMIT_ACTIONS:
                self.limit_action = d["limit_action"]
            self.warn_below = float(d.get("warn_below", 2.0))
            if d.get("body") in BODY_MODES:
                self.body = d["body"]
            self._warned = dict(d.get("warned", {}))

    def _save(self) -> None:
        self._path.parent.mkdir(parents=True, exist_ok=True)
        data = {
            "days": self.days, "total": self.total, "credit": self.credit, "credit_since": self.credit_since,
            "spent_since": self.spent_since, "day_budget": self.day_budget, "month_budget": self.month_budget,
            "limit_action": self.limit_action, "warn_below": self.warn_below, "body": self.body,
            "warned": self._warned,
        }  # fmt: skip
        tmp = self._path.with_suffix(".tmp")
        tmp.write_text(json.dumps(data, indent=1))
        tmp.replace(self._path)

    def _today(self) -> str:
        return time.strftime("%Y-%m-%d", self._clock())

    # ------------------------------------------------------------------ counting
    def add(self, amount: float) -> None:
        if amount <= 0:
            return
        day = self._today()
        self.days[day] = self.days.get(day, 0.0) + amount
        self.total += amount
        self.spent_since += amount
        cutoff = time.strftime("%Y-%m-%d", time.localtime(time.mktime(self._clock()) - 400 * 86400))
        self.days = {d: v for d, v in self.days.items() if d >= cutoff}  # about a year
        self._save()

    def today(self) -> float:
        return self.days.get(self._today(), 0.0)

    def month(self) -> float:
        prefix = self._today()[:7]
        return sum(v for d, v in self.days.items() if d.startswith(prefix))

    def left(self) -> float | None:
        return None if self.credit is None else self.credit - self.spent_since

    # ------------------------------------------------------------------ settings
    def set_credit(self, amount: float | None) -> str:
        if amount is not None and not 0 <= amount <= 100_000:
            return "refused: the credit is 0 to 100000 USD"
        self.credit = amount
        self.credit_since = self._today() if amount is not None else None
        self.spent_since = 0.0
        self._warned.pop("low", None)
        self._save()
        return f"credit {usd(amount)} on {self.credit_since}" if amount is not None else "credit cleared"

    def set_budget(self, which: str, amount: float | None) -> str:
        if amount is not None and not 0 < amount <= 10_000:
            return "refused: a budget is more than 0 and at most 10000 USD"
        if which == "day":
            self.day_budget = amount
        elif which == "month":
            self.month_budget = amount
        else:
            return "refused: the budget is day or month"
        self._save()
        return f"{which} budget {usd(amount) if amount is not None else 'off'}"

    def set_limit_action(self, action: str) -> str:
        if action not in LIMIT_ACTIONS:
            return f"refused: at the limit it uses {' or '.join(LIMIT_ACTIONS)}"
        self.limit_action = action
        self._save()
        return "at the limit: Haiku answers" if action == "haiku" else "at the limit: simple answers"

    def set_warn_below(self, amount: float) -> str:
        if not 0 <= amount <= 1000:
            return "refused: 0 to 1000 USD"
        self.warn_below = amount
        self._save()
        return f"warn when less than {usd(amount)} is left"

    def set_body(self, mode: str) -> str:
        if mode not in BODY_MODES:
            return f"refused: one of {', '.join(BODY_MODES)}"
        self.body = mode
        self._save()
        return f"cost on the body's status bar: {mode}"

    # ------------------------------------------------------------------ limits
    def state(self) -> tuple[str, str | None]:
        """("ok" | "near" | "over", which: "day" | "month" | "credit" | "low")."""
        left = self.left()
        if left is not None and left <= 0:
            return "over", "credit"
        for which, budget, spent in (
            ("day", self.day_budget, self.today()),
            ("month", self.month_budget, self.month()),
        ):
            if budget is not None and spent >= budget:
                return "over", which
        for which, budget, spent in (
            ("day", self.day_budget, self.today()),
            ("month", self.month_budget, self.month()),
        ):
            if budget is not None and spent >= NEAR * budget:
                return "near", which
        if left is not None and left < self.warn_below:
            return "near", "low"
        return "ok", None

    def warning(self) -> str | None:
        """What to tell once a day (a key for the spoken text), if anything newly applies."""
        level, which = self.state()
        if level == "ok" or which is None:
            return None
        key = f"{level}_{which}"
        if self._warned.get(key) == self._today():
            return None
        self._warned[key] = self._today()
        self._save()
        return key

    # ------------------------------------------------------------------ for the panel and the body
    def status(self) -> dict[str, Any]:
        level, which = self.state()
        return {
            "today": round(self.today(), 4),
            "month": round(self.month(), 4),
            "total": round(self.total, 4),
            "credit": self.credit,
            "credit_since": self.credit_since,
            "left": None if self.left() is None else round(self.left() or 0.0, 4),
            "day_budget": self.day_budget,
            "month_budget": self.month_budget,
            "limit_action": self.limit_action,
            "warn_below": self.warn_below,
            "body": self.body,
            "level": level,
            "which": which,
        }

    def body_text(self) -> tuple[str, str] | None:
        """What the body's status bar shows: (text, level) or None (nothing to show)."""
        level, _ = self.state()
        if self.body == "off" or (self.body == "low" and level == "ok"):
            return None
        left = self.left()
        text = usd(left) if left is not None else f"{usd(self.today())} today"
        return text, level

    def describe(self) -> str:
        s = self.status()
        left = (
            f", about {usd(s['left'])} left (of {usd(s['credit'])} since {s['credit_since']})"
            if s["credit"] is not None
            else ""
        )
        budgets = ", ".join(
            f"{w} budget {usd(b)}" for w, b in (("day", s["day_budget"]), ("month", s["month_budget"])) if b
        )
        state = "" if s["level"] == "ok" else f"; {s['level']} the {s['which']} limit"
        return (
            f"Claude costs: today {usd(s['today'])}, this month {usd(s['month'])}{left}"
            + (f"; {budgets}, then {s['limit_action']}" if budgets else "")
            + state
        )
