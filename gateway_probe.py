"""Read-only smoke test for the installed Hermes JSON-RPC gateway.

Launches the same local gateway used by Hermes Console, validates its unsolicited
``gateway.ready`` event, then closes stdin. No RPC request is sent.
"""
from __future__ import annotations

import json
import os
import queue
import subprocess
import threading
from pathlib import Path


def _gateway_paths() -> tuple[Path, Path]:
    configured = os.environ.get("HERMES_AGENT_DIR")
    if configured:
        base = Path(configured)
    else:
        local = os.environ.get("LOCALAPPDATA")
        if not local:
            raise RuntimeError("LOCALAPPDATA is not set and HERMES_AGENT_DIR was not provided")
        base = Path(local) / "hermes" / "hermes-agent"
    return base, base / "venv" / "Scripts" / "python.exe"


def main() -> int:
    base, python = _gateway_paths()
    if not python.is_file():
        raise RuntimeError(f"Hermes gateway Python not found: {python}")

    env = os.environ.copy()
    env["PYTHONUNBUFFERED"] = "1"
    env["PYTHONIOENCODING"] = "utf-8"
    proc = subprocess.Popen(
        [str(python), "-u", "-m", "tui_gateway.entry"],
        cwd=base,
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        encoding="utf-8",
        errors="replace",
        env=env,
    )
    assert proc.stdout is not None and proc.stdin is not None and proc.stderr is not None
    first_line: queue.Queue[str] = queue.Queue(maxsize=1)
    reader = threading.Thread(target=lambda: first_line.put(proc.stdout.readline()), daemon=True)
    reader.start()

    try:
        try:
            line = first_line.get(timeout=20)
        except queue.Empty as exc:
            raise RuntimeError("gateway.ready was not received within 20 seconds") from exc
        if not line:
            detail = proc.stderr.read()[-2000:]
            raise RuntimeError(f"gateway exited before gateway.ready: {detail}")
        frame = json.loads(line)
        if frame.get("jsonrpc") != "2.0" or frame.get("method") != "event":
            raise RuntimeError("first gateway frame is not a JSON-RPC event")
        params = frame.get("params")
        if not isinstance(params, dict) or params.get("type") != "gateway.ready":
            raise RuntimeError("first gateway event is not gateway.ready")
        payload = params.get("payload")
        if not isinstance(payload, dict) or not isinstance(payload.get("change_events"), bool):
            raise RuntimeError("gateway.ready payload is missing the change_events flag")
    finally:
        proc.stdin.close()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait(timeout=3)

    if proc.returncode != 0:
        detail = proc.stderr.read()[-2000:]
        raise RuntimeError(f"gateway exited with {proc.returncode}: {detail}")
    print("gateway.ready received; read-only smoke passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
