"""RED-first contracts for session-safe core stream and usage handling.

A background session must never write into or terminate the focused transcript.
Context occupancy remains unknown unless the gateway supplies context telemetry;
cumulative token usage is not a context-size estimate.
"""
from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent
APP = (ROOT / "src" / "app.h").read_text(encoding="utf-8", errors="replace")


def event_branch(event: str) -> str:
    # Event branches may intentionally share a condition (for example
    # tool.progress/tool.generating); find the containing if statement rather
    # than requiring the event to be the first literal in that condition.
    literal = f'"{event}"'
    literal_pos = APP.find(literal)
    if literal_pos < 0:
        raise AssertionError(f"missing event branch: {event}")
    start = APP.rfind("if (", 0, literal_pos + 1)
    if start < 0 or APP.find("{", start, literal_pos + 256) < 0:
        raise AssertionError(f"missing event branch: {event}")
    pos = APP.find("{", start)
    depth = 0
    quote = None
    escaped = line = block = False
    while pos < len(APP):
        ch = APP[pos]; nxt = APP[pos + 1] if pos + 1 < len(APP) else ""
        if line:
            if ch == "\n": line = False
        elif block:
            if ch == "*" and nxt == "/": block = False; pos += 1
        elif quote:
            if escaped: escaped = False
            elif ch == "\\": escaped = True
            elif ch == quote: quote = None
        elif ch == "/" and nxt == "/": line = True; pos += 1
        elif ch == "/" and nxt == "*": block = True; pos += 1
        elif ch in ('"', "'"): quote = ch
        elif ch == "{": depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0: return APP[start:pos + 1]
        pos += 1
    raise AssertionError(f"unterminated branch: {event}")


class StreamSessionContract(unittest.TestCase):
    def test_core_session_owned_events_filter_explicit_mismatches(self) -> None:
        for event in (
            "message.start", "message.delta", "message.complete",
            "reasoning.delta", "reasoning.available", "thinking.delta",
            "turn.end", "turn.error",
        ):
            with self.subTest(event=event):
                self.assertIn("app__event_for_active_session", event_branch(event))

    def test_tool_events_are_session_filtered(self) -> None:
        for event in ("tool.start", "tool.progress", "tool.generating", "tool.complete"):
            with self.subTest(event=event):
                self.assertIn("app__event_for_active_session", event_branch(event))

    def test_usage_parser_is_shared_across_supported_events(self) -> None:
        self.assertIn("app__apply_usage", APP)
        for event in ("message.complete", "session.info", "session.usage"):
            self.assertIn("app__apply_usage", event_branch(event))

    def test_context_is_unknown_when_authoritative_fields_are_absent(self) -> None:
        # Cumulative total tokens must never be divided by an invented context size.
        self.assertNotRegex(APP, r"tokTotal\s*/\s*200000|total\s*/\s*200000|200000\.0")
        self.assertIn("contextKnown", APP[:APP.index("} App;")])

    def test_billing_completion_preserves_partial_text_and_marks_failure(self) -> None:
        branch = event_branch("message.complete")
        for token in ('"failure_reason"', '"billing"', '"partial"', '"recoverable"'):
            self.assertIn(token, branch)
        self.assertRegex(branch, r"failed\s*=\s*1")
        for field in ("billingProvider", "billingModel", "billingUrl", "billingMessage"):
            self.assertIn(field, APP[:APP.index("} App;")])


if __name__ == "__main__":
    unittest.main(verbosity=2)
