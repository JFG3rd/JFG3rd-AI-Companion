"""Claude's tools for the robot's own functions (M11, 2026-12-08): timers, alarms and reminders
(schedule.py). The common phrasings are handled on the Pi without Claude; these are for the rest
("remind me the day after tomorrow at lunchtime to call the pharmacy")."""

from __future__ import annotations

import json
from datetime import datetime
from typing import Any

SCHEDULE_TOOLS: list[dict[str, Any]] = [
    {
        "name": "set_reminder",
        "description": (
            "Set a timer, an alarm (to wake someone) or a reminder (also for medication) on the robot. It "
            "rings with a chime, says the text and shows a card, and repeats every 5 minutes until the "
            "person says done. Use it whenever someone asks to be reminded, woken or to time something."
        ),
        "input_schema": {
            "type": "object",
            "properties": {
                "kind": {"type": "string", "enum": ["timer", "alarm", "reminder"]},
                "when": {
                    "type": "string",
                    "description": "Local time: 'HH:MM' (the next such time), 'YYYY-MM-DD HH:MM', "
                    "or '+N' for N "
                    "minutes from now (timers: always '+N').",
                },
                "repeat": {"type": "string", "enum": ["none", "daily", "weekdays", "weekly"]},
                "weekday": {
                    "type": "string",
                    "enum": ["mon", "tue", "wed", "thu", "fri", "sat", "sun"],
                    "description": "For repeat 'weekly' only.",
                },
                "text": {
                    "type": "string",
                    "description": "What to remind of, short, as the person said it "
                    "(e.g. 'take my tablets'); "
                    "a label for a timer; empty for an alarm.",
                },
            },
            "required": ["kind", "when"],
            "additionalProperties": False,
        },
        "eager_input_streaming": True,
    },
    {
        "name": "list_reminders",
        "description": "The timers, alarms and reminders set on the robot, with their ids.",
        "input_schema": {"type": "object", "properties": {}, "additionalProperties": False},
    },
    {
        "name": "cancel_reminder",
        "description": "Cancel a timer, an alarm or a reminder by its id (from list_reminders).",
        "input_schema": {
            "type": "object",
            "properties": {"id": {"type": "string"}},
            "required": ["id"],
            "additionalProperties": False,
        },
        "eager_input_streaming": True,
    },
]
SCHEDULE_TOOL_NAMES = {t["name"] for t in SCHEDULE_TOOLS}
NOTE = (
    "You can set timers, alarms and reminders on the robot (set_reminder, list_reminders, cancel_reminder); "
    "they ring on the robot even when you are not talking. After setting one, say briefly when it rings."
)


def run_schedule_tool(schedule: Any, name: str, args: Any, lang: str = "en") -> tuple[str, bool]:
    """(result text, is_error)."""
    args = args if isinstance(args, dict) else {}
    now = datetime.now().strftime("%Y-%m-%d %H:%M (%A)")
    try:
        if name == "set_reminder":
            kind = str(args.get("kind", ""))
            when = str(args.get("when", "")).strip()
            repeat = str(args.get("repeat") or "none")
            if repeat == "weekly":
                when = f"weekly {args.get('weekday') or ''} {when}"
            elif repeat in ("daily", "weekdays"):
                when = f"{repeat} {when}"
            item = schedule.add_parsed(kind, when, str(args.get("text") or ""), lang)
            return json.dumps({"set": schedule.describe_item(item), "now": now}, ensure_ascii=False), False
        if name == "list_reminders":
            items = [schedule.describe_item(i) for i in schedule.items]
            return json.dumps({"items": items, "now": now}, ensure_ascii=False), False
        if name == "cancel_reminder":
            gone = schedule.remove(str(args.get("id", "")))
            if gone is None:
                return f"Error: no item with id {args.get('id')!r} (see list_reminders)", True
            return json.dumps({"cancelled": schedule.describe_item(gone)}, ensure_ascii=False), False
    except ValueError as exc:
        return f"Error: {exc} (now: {now})", True
    return f"Error: unknown tool {name}", True
