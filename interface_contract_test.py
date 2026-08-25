"""Static interface-contract regression tests for Hermes Console.

Run from any directory with::

    python interface_contract_test.py

The suite is intentionally non-destructive: it reads source and invokes GCC
with ``-fsyntax-only`` only.  It never starts the gateway, changes config, or
selects a model.
"""
from __future__ import annotations

import re
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent
APP = ROOT / "src" / "app.h"
UI = ROOT / "src" / "ui.h"
MAIN = ROOT / "src" / "main.c"


def source(path: Path) -> str:
    return path.read_text(encoding="utf-8", errors="replace")


def c_function(text: str, name: str) -> str:
    """Return a complete C function using a small string/comment-aware scanner."""
    match = re.search(rf"\b{name}\s*\([^;]*?\)\s*\{{", text, re.S)
    if not match:
        raise AssertionError(f"function not found: {name}")
    start = match.start()
    pos = match.end() - 1
    depth = 0
    quote: str | None = None
    escaped = False
    line_comment = False
    block_comment = False
    while pos < len(text):
        ch = text[pos]
        nxt = text[pos + 1] if pos + 1 < len(text) else ""
        if line_comment:
            if ch == "\n":
                line_comment = False
        elif block_comment:
            if ch == "*" and nxt == "/":
                block_comment = False
                pos += 1
        elif quote:
            if escaped:
                escaped = False
            elif ch == "\\":
                escaped = True
            elif ch == quote:
                quote = None
        elif ch == "/" and nxt == "/":
            line_comment = True
            pos += 1
        elif ch == "/" and nxt == "*":
            block_comment = True
            pos += 1
        elif ch in ('"', "'"):
            quote = ch
        elif ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return text[start : pos + 1]
        pos += 1
    raise AssertionError(f"unterminated function: {name}")


class InterfaceContractTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.app = source(APP)
        cls.ui = source(UI)

    def test_removed_slash_model_rpc(self) -> None:
        self.assertNotIn('"slash.model"', self.app)

    def test_model_catalog_has_no_fabricated_six_model_fallback(self) -> None:
        init = c_function(self.app, "app_init_models")
        self.assertNotRegex(init, r"static\s+const\s+char\s*\*.*\[[^]]*\]")
        self.assertNotRegex(init, r"availableModelCount\s*=\s*6\b")
        self.assertIn("availableModelCount = 0", init)
        seeded_slots = set(re.findall(r"availableModels\s*\[\s*(\d+)\s*\]", init))
        self.assertLessEqual(len(seeded_slots), 1, f"fabricated fallback slots: {sorted(seeded_slots)}")

    def test_model_options_uses_grouped_authenticated_catalog(self) -> None:
        handler = c_function(self.app, "app__on_module_response")
        model_case = handler[handler.index("case REQ_MODEL_OPTIONS") : handler.index("case REQ_MODEL_SET")]
        for token in ('"providers"', '"models"', '"authenticated"', '"slug"'):
            self.assertIn(token, model_case)
        self.assertRegex(model_case, r"authenticated[\s\S]*?continue\s*;")
        self.assertIn("availableModelProviders", model_case)

    def test_model_switch_is_tracked_and_response_driven(self) -> None:
        select = c_function(self.app, "app_select_model")
        self.assertIn('app_rpc_tracked(a, "config.set", params, REQ_MODEL_SET)', select)
        self.assertIn("modelSwitchPending = 1", select)
        self.assertNotRegex(select, r"selectedModelIdx\s*=\s*modelIdx")
        self.assertNotRegex(select, r"app__copy\s*\(\s*a->model\s*,")

        handler = c_function(self.app, "app__on_module_response")
        model_set = handler[handler.index("case REQ_MODEL_SET") : handler.index("case REQ_SKILLS_LIST")]
        self.assertIn("modelSwitchTargetIdx", model_set)
        self.assertIn("modelSwitchPending = 0", model_set)
        self.assertIn('json_gets(j, result, "model"', model_set)
        self.assertIn("selectedModelIdx = idx", model_set)

    def test_shared_files_renderer_ids_are_pane_namespaced(self) -> None:
        renderer = c_function(self.ui, "ui_files_list")
        bare_ids = re.findall(r"CLAY_ID\s*\(\s*\"([^\"]+)\"\s*\)", renderer)
        self.assertEqual([], bare_ids, f"unnamespaced file-pane Clay IDs: {bare_ids}")
        self.assertRegex(renderer, r"FolderNode[^\n]*paneId|paneId[^\n]*FolderNode")
        self.assertRegex(renderer, r"ExplorerUp[^\n]*paneId|paneId[^\n]*ExplorerUp")
        self.assertRegex(renderer, r"FilePreviewWindow[^\n]*paneId|paneId[^\n]*FilePreviewWindow")

    def test_shared_activity_renderer_ids_are_pane_namespaced(self) -> None:
        renderer = c_function(self.ui, "ui_activity_log")
        self.assertIn("paneId", renderer)
        self.assertNotIn("CLAY_AUTO_ID", renderer)
        bare_ids = re.findall(r"CLAY_ID\s*\(\s*\"([^\"]+)\"\s*\)", renderer)
        self.assertEqual([], bare_ids, f"unnamespaced activity-pane Clay IDs: {bare_ids}")
        self.assertRegex(renderer, r"Activity(Row|Entry)[^\n]*paneId|paneId[^\n]*Activity(Row|Entry)")

    def test_preview_renders_real_selected_file_source(self) -> None:
        preview = c_function(self.ui, "ui_preview_surface")
        self.assertNotIn("NO PREVIEW SOURCE", self.ui)
        self.assertIn("filePreviewText", preview)
        self.assertIn("selectedFilePath", preview)
        self.assertRegex(preview, r"TXT\s*\(\s*a->filePreviewText")

    def test_avatar_selection_does_not_send_unsupported_persona_context(self) -> None:
        new_session = c_function(self.app, "app_new_session")
        self.assertNotIn('"system_prompt"', new_session)
        self.assertNotIn('"persona"', new_session)
        avatar = c_function(self.app, "app_set_main_avatar")
        self.assertIn("behavior unchanged", avatar)

    def test_approval_response_uses_request_origin_session(self) -> None:
        fields = self.app[: self.app.index("/* composer */")]
        match = re.search(r"char\s+(approval\w*[Ss]ession\w*)\s*\[", fields)
        self.assertIsNotNone(match, "App must store the approval request's origin session")
        field = match.group(1)
        event = c_function(self.app, "app__on_event")
        answer = c_function(self.app, "app_answer_approval")
        self.assertRegex(event, rf"approval\.request[\s\S]*?{re.escape(field)}")
        self.assertIn(field, answer)
        self.assertNotRegex(answer, r"json_escape_into\s*\([^;]*a->sessionId\s*\)")

    def test_generic_rpc_error_does_not_end_streaming(self) -> None:
        response = c_function(self.app, "app__on_response")
        error_block = response[response.index("if (error >= 0)") : response.index("if (result < 0)")]
        self.assertNotRegex(error_block, r"(?:a->)?streaming\s*=\s*0")

    def test_unity_source_is_gnu99_syntax_clean(self) -> None:
        gcc = shutil.which("gcc")
        if not gcc:
            self.skipTest("gcc is not on PATH")
        command = [
            gcc,
            "-std=gnu99",
            "-DWINVER=0x0600",
            "-D_WIN32_WINNT=0x0600",
            "-fsyntax-only",
            str(MAIN),
        ]
        completed = subprocess.run(
            command,
            cwd=ROOT,
            text=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            timeout=120,
            check=False,
        )
        self.assertEqual(0, completed.returncode, completed.stdout[-6000:])


if __name__ == "__main__":
    unittest.main(verbosity=2)
