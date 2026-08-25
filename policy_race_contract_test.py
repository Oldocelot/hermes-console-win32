"""RED-first contracts for session-safe policy response ordering.

Session-scoped policy replies must never paint a newly focused session, and
session.info is authoritative over an older pending write.
"""
from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent
APP = (ROOT / "src" / "app.h").read_text(encoding="utf-8", errors="replace")


class PolicyRaceContract(unittest.TestCase):
    def test_rid_tracking_keeps_policy_origin_and_target(self) -> None:
        fields = APP[:APP.index("} App;")]
        self.assertRegex(fields, r"ridSession\s*\[\s*APP_RID_RING\s*\]")
        self.assertRegex(fields, r"ridTarget\s*\[\s*APP_RID_RING\s*\]")

    def test_tracked_policy_requests_store_origin(self) -> None:
        self.assertIn("app_rpc_tracked_policy", APP)
        for kind in ("REQ_YOLO_SET", "REQ_EFFORT_SET"):
            self.assertRegex(APP, rf"app_rpc_tracked_policy\s*\([^;]*{kind}")

    def test_policy_response_handler_receives_request_metadata(self) -> None:
        self.assertRegex(APP, r"app__on_module_response\s*\([^)]*originSession[^)]*requestedTarget")
        self.assertRegex(APP, r"case\s+REQ_YOLO_SET[\s\S]*?originSession")
        self.assertRegex(APP, r"case\s+REQ_EFFORT_SET[\s\S]*?originSession")

    def test_effort_response_is_validated_against_requested_target(self) -> None:
        block = re.search(r"case\s+REQ_EFFORT_SET\s*:[\s\S]*?\n\s*case\s+", APP)
        self.assertIsNotNone(block)
        text = block.group(0)
        self.assertIn("requestedTarget", text)
        self.assertRegex(text, r"strcmp\s*\(\s*v\s*,\s*requestedTarget\s*\)")
        self.assertRegex(text, r"low|medium|high|none")

    def test_session_info_invalidates_matching_pending_policy(self) -> None:
        match = re.search(r"static void app__apply_info\s*\([^)]*\)\s*\{[\s\S]*?\n\}", APP)
        self.assertIsNotNone(match)
        text = match.group(0)
        for pending in ("yoloPending", "effortPending"):
            self.assertRegex(text, rf"{pending}\s*=\s*0")
        self.assertIn("REQ_YOLO_SET", text)
        self.assertIn("REQ_EFFORT_SET", text)


if __name__ == "__main__":
    unittest.main(verbosity=2)
