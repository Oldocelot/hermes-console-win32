"""Contract tests for modern Hermes gateway events not covered by the core suite.

These tests are non-destructive and never start the gateway. They define the next
compatibility tranche against the locally installed gateway's emitted wire shapes.
"""
from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent
APP = (ROOT / "src" / "app.h").read_text(encoding="utf-8", errors="replace")
UI = (ROOT / "src" / "ui.h").read_text(encoding="utf-8", errors="replace")


def c_function(text: str, name: str) -> str:
    match = re.search(rf"\b{name}\s*\([^;]*?\)\s*\{{", text, re.S)
    if not match:
        raise AssertionError(f"function not found: {name}")
    start, pos, depth = match.start(), match.end() - 1, 0
    quote = None
    escaped = line_comment = block_comment = False
    while pos < len(text):
        ch = text[pos]
        nxt = text[pos + 1] if pos + 1 < len(text) else ""
        if line_comment:
            if ch == "\n": line_comment = False
        elif block_comment:
            if ch == "*" and nxt == "/": block_comment = False; pos += 1
        elif quote:
            if escaped: escaped = False
            elif ch == "\\": escaped = True
            elif ch == quote: quote = None
        elif ch == "/" and nxt == "/": line_comment = True; pos += 1
        elif ch == "/" and nxt == "*": block_comment = True; pos += 1
        elif ch in ('"', "'"): quote = ch
        elif ch == "{": depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0: return text[start:pos + 1]
        pos += 1
    raise AssertionError(f"unterminated function: {name}")


class ModernGatewayEventContract(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.handler = c_function(APP, "app__on_event")

    def test_interim_assistant_message_is_preserved(self) -> None:
        self.assertIn('"message.interim"', self.handler)
        interim = self.handler[self.handler.index('"message.interim"'):]
        self.assertIn('"already_streamed"', interim)
        self.assertRegex(interim, r"BLK_(AGENT|INTERIM)")

    def test_keyed_notifications_have_show_and_clear_paths(self) -> None:
        self.assertIn('"notification.show"', self.handler)
        self.assertIn('"notification.clear"', self.handler)
        fields = APP[:APP.index("} App;")]
        for token in ("noticeKey", "noticeLevel", "noticeExpires"):
            self.assertIn(token, fields)
        self.assertIn("ttl_ms", self.handler)

    def test_moa_reference_and_progress_are_visible(self) -> None:
        for event in ('"moa.reference"', '"moa.progress"', '"moa.phase"', '"moa.aggregating"'):
            self.assertIn(event, self.handler)
        for wire_field in ('"refs_done"', '"refs_total"', '"phase"', '"aggregator"'):
            self.assertIn(wire_field, self.handler)
        self.assertRegex(UI, r"MOA|MoA")

    def test_tool_output_risk_is_surfaced_without_exposing_redacted_output(self) -> None:
        self.assertIn('"tool.output_risk"', self.handler)
        risk = self.handler[self.handler.index('"tool.output_risk"'):]
        for token in ('"risk"', '"findings"', '"redacted"'):
            self.assertIn(token, risk)
        self.assertRegex(risk, r"RISK|risk")

    def test_redacted_tool_completion_output_is_suppressed(self) -> None:
        complete = self.handler[self.handler.index('"tool.complete"'):]
        self.assertIn("riskRedacted", complete)
        self.assertRegex(complete, r"if\s*\(\s*!\s*b->riskRedacted\s*\)")


if __name__ == "__main__":
    unittest.main(verbosity=2)
