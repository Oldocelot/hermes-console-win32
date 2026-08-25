"""RED-first contracts for gateway-backed Hermes policy controls.

Non-destructive static tests. They ensure F2/F3/reasoning never advertise a local
state that the gateway has not confirmed. Run directly while implementing policy
parity; verify_release.py --full includes it once wired.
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
    start, pos, depth = m.start(), m.end() - 1, 0
    quote = None
    escaped = line = block = False
    while pos < len(text):
        ch = text[pos]; nxt = text[pos + 1] if pos + 1 < len(text) else ""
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


class PolicyContract(unittest.TestCase):
    def test_policy_request_kinds_are_tracked(self) -> None:
        for token in ("REQ_YOLO_SET", "REQ_APPROVAL_MODE_SET", "REQ_EFFORT_SET"):
            self.assertIn(token, APP)

    def test_f2_uses_explicit_session_scoped_yolo_rpc(self) -> None:
        fn = c_function(APP, "app_fkey_press")
        case = fn[fn.index("case 2:"):fn.index("case 3:")]
        self.assertIn('"config.set"', case)
        self.assertIn('"key":"yolo"', case.replace("\\\"", '"'))
        self.assertIn("sessionId", case)
        self.assertIn("REQ_YOLO_SET", case)
        self.assertNotRegex(case, r"yoloMode\s*=\s*!\s*a->fKeyStates\.yoloMode")

    def test_f3_cycles_real_manual_smart_off_modes(self) -> None:
        fn = c_function(APP, "app_fkey_press")
        case = fn[fn.index("case 3:"):fn.index("case 4:")]
        self.assertIn('"config.set"', case)
        self.assertRegex(case, r"approval_mode|approvals\.mode")
        for mode in ("manual", "smart", "off"):
            self.assertIn(mode, case)
        self.assertIn("REQ_APPROVAL_MODE_SET", case)

    def test_session_info_reconciles_effective_policy(self) -> None:
        fn = c_function(APP, "app__apply_info")
        for wire in ('"yolo"', '"approval_mode"', '"reasoning_effort"'):
            self.assertIn(wire, fn)
        self.assertRegex(fn, r"fKeyStates\.yoloMode")

    def test_reasoning_effort_is_not_optimistically_committed(self) -> None:
        fn = c_function(APP, "app_agent_set_effort")
        self.assertIn("REQ_EFFORT_SET", fn)
        self.assertNotRegex(fn, r"effortSelected\s*=\s*idx")
        self.assertNotRegex(fn, r"app__copy\s*\(\s*a->effort")

    def test_pending_and_error_states_are_visible(self) -> None:
        fields = APP[:APP.index("} App;")]
        for token in ("yoloPending", "approvalModePending", "effortPending", "policyMessage"):
            self.assertIn(token, fields)
        for token in ("policyMessage", "yoloPending", "approvalModePending", "effortPending"):
            self.assertIn(token, UI)


if __name__ == "__main__":
    unittest.main(verbosity=2)
