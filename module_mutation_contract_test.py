"""RED-first contracts for response-driven module mutations.

These checks prevent AGENTS, SKILLS/plugins, and CRON rows from presenting local
or optimistic state as persisted Hermes state. The suite is intentionally static
and non-destructive; a companion C test should exercise response ordering.
"""
from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent
APP = (ROOT / "src" / "app.h").read_text(encoding="utf-8", errors="replace")
UI = (ROOT / "src" / "ui.h").read_text(encoding="utf-8", errors="replace")


def c_function(text: str, name: str) -> str:
    m = re.search(rf"\b{name}\s*\([^;]*?\)\s*\{{", text, re.S)
    if not m:
        raise AssertionError(f"function not found: {name}")
    start, pos, depth, quote = m.start(), m.end() - 1, 0, None
    escaped = line = block = False
    while pos < len(text):
        ch = text[pos]
        nxt = text[pos + 1] if pos + 1 < len(text) else ""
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
            if depth == 0: return text[start:pos + 1]
        pos += 1
    raise AssertionError(f"unterminated function: {name}")


class ModuleMutationContract(unittest.TestCase):
    def test_agent_process_rows_are_informational_not_switches(self) -> None:
        callback = c_function(UI, "ui_agent_row_hover")
        self.assertNotIn("app_agent_activate", callback)
        self.assertNotIn("Clay_OnHover(ui_agent_row_hover", UI)
        self.assertNotIn("agent switch applies to next session", APP)

    def test_skill_rows_do_not_offer_fake_enable_disable(self) -> None:
        fn = c_function(APP, "app_skill_toggle")
        # Ordinary skills have no enable/disable RPC. They must not mutate their
        # enabled bit locally; only plugin rows may call plugins.manage.
        self.assertRegex(fn, r"if\s*\(\s*!?s->isPlugin\s*\)\s*return|if\s*\(\s*!s->isPlugin\s*\)")
        self.assertNotRegex(fn, r"s->enabled\s*=\s*enable")
        self.assertNotIn("local only", fn.lower())

    def test_plugin_toggle_uses_canonical_key_and_pending_target(self) -> None:
        fn = c_function(APP, "app_skill_toggle")
        self.assertIn('"key"', fn.replace("\\\"", '"'))
        self.assertIn("pluginTogglePending", APP[:APP.index("} App;")])
        self.assertIn("pluginToggleTarget", APP[:APP.index("} App;")])
        self.assertIn("REQ_PLUGIN_TOGGLE", fn)
        self.assertRegex(fn, r"pluginTogglePending")

    def test_plugin_response_commits_from_result_and_refreshes(self) -> None:
        self.assertRegex(APP, r"case\s+REQ_PLUGIN_TOGGLE[\s\S]*?enabled")
        self.assertRegex(APP, r"case\s+REQ_PLUGIN_TOGGLE[\s\S]*?plugins\.list")
        self.assertIn("pluginTogglePending", UI)

    def test_cron_toggle_is_pending_until_result_job_enabled(self) -> None:
        fn = c_function(APP, "app_cron_toggle")
        self.assertNotRegex(fn, r"c->enabled\s*=\s*enable")
        self.assertIn("cronTogglePending", APP[:APP.index("} App;")])
        self.assertIn("cronToggleTarget", APP[:APP.index("} App;")])
        self.assertRegex(APP, r"case\s+REQ_CRON_TOGGLE[\s\S]*?\"job\"[\s\S]*?\"enabled\"")
        self.assertIn("cronTogglePending", UI)

    def test_cron_changed_refreshes_list(self) -> None:
        self.assertRegex(APP, r'strcmp\s*\(\s*type\s*,\s*"cron\.changed"\s*\)')
        self.assertRegex(APP, r'cron\.changed[\s\S]{0,800}cron\.manage[\s\S]{0,300}REQ_CRON_LIST')

    def test_rpc_errors_clear_only_matching_mutation_pending_state(self) -> None:
        # Tracked error handling must clear the exact mutation, preserve the
        # last confirmed row state, and expose a message instead of going dark.
        for kind, pending in (("REQ_PLUGIN_TOGGLE", "pluginTogglePending"),
                              ("REQ_CRON_TOGGLE", "cronTogglePending")):
            self.assertRegex(APP, rf"{kind}[\s\S]{{0,700}}{pending}\s*=\s*0")
        self.assertIn("moduleError", APP)


if __name__ == "__main__":
    unittest.main(verbosity=2)
