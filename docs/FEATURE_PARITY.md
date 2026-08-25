# Hermes Console — Gateway Feature Parity Matrix

Last audited against local Hermes Agent `v0.20.0` gateway contracts on 2026-08-12.

This is the release checklist for functional parity. A row is **verified** only after the native client has exercised the real gateway contract; rendering a control or compiling the executable is not sufficient.

## Core chat and lifecycle

| Capability | State | Verification contract |
|---|---|---|
| Gateway startup/reconnect | Verified | `gateway.ready`, child-process exit handling, stderr log |
| New/resumed sessions | Implemented | `session.create`, `session.resume`, history hydration |
| Session list and titles | Implemented | `session.list`, `sessions.changed`, `session.title` |
| Streaming assistant text | Implemented | `message.start/delta/complete` |
| Reasoning/thinking | Implemented | `reasoning.delta/available`, `thinking.delta` |
| Tool lifecycle | Implemented | `tool.start/progress/generating/complete` |
| Interrupt | Implemented | `session.interrupt`, `interrupt.ack` |
| Prompt queue/history | Implemented | Local queue auto-dispatches after turn end; Ctrl+Up/Down history |
| Interim messages | Implemented | Session-attributed `message.interim`; distinct sealed blocks without ending the turn or duplicating final output |
| Notifications | Implemented | Keyed latest-wins `notification.show/clear`, matching-key clear and TTL expiry |
| Billing/recovery metadata | Implemented | Partial output retained, failed state preserved, structured provider/model/recovery metadata rendered text-only |
| MOA progress | Implemented | `moa.phase/progress/reference/aggregating`; reference blocks and animated aggregation status |
| Tool output risk | Implemented | `tool.output_risk`; attaches severity/findings/redaction metadata without exposing redacted content |
| Cross-session stream isolation | Implemented | Explicitly attributed background message/reasoning/tool/turn events cannot mutate the focused session |
| Usage/context telemetry | Implemented | Shared authoritative usage parser; context remains unknown when gateway occupancy fields are absent |

## Interactive requests

| Capability | State | Verification contract |
|---|---|---|
| Dangerous-action approvals | Implemented | Originating session ID survives session navigation; behavior contract covers routing and cleanup |
| Clarification questions | Implemented | `clarify.request/respond/expire`; up to four choices and free-text answers |
| Sudo password | Implemented | `sudo.request/respond/expire`; masked, never logged or persisted; memory scrubbed |
| Secret credential | Implemented | `secret.request/respond/expire`; masked, never logged or persisted; memory scrubbed |
| Background-session attention | Implemented | Session rows retain blocked-input attention without reattributing request identity |

## Models and policy

| Capability | State | Verification contract |
|---|---|---|
| Live model inventory | Implemented | `model.options` → authenticated `providers[*].models[*]` only |
| Provider-aware picker | Implemented | Bounded scrolling list, provider label/slug, current row, loading/error state |
| Model switch | Implemented, needs user-approved live confirmation test | One tracked `config.set`; response-driven commit; no `slash.model` |
| Model confirmation warning | Implemented | `confirm_required`, `confirm_message`, `warning`, `deferred` surfaced |
| Reasoning effort | Implemented | Tracked `config.set key=reasoning`; requested-target validation, stale-response rejection and `session.info` reconciliation |
| YOLO policy | Implemented | Explicit session-scoped `config.set key=yolo`; per-request origin/target metadata rejects stale cross-session replies |
| Approval mode | Implemented | Explicit global `manual/smart/off` mutation, warning label, pending/error rollback and reconciliation |

No model or provider may be selected, added, enabled, recommended, or placed in a fallback chain without explicit user approval. The picker may display live authenticated inventory without changing configuration.

## Modules

| Module | State | Notes |
|---|---|---|
| AGENTS | Implemented | `agents.list` process rows are informational and non-clickable; no personality-switch claim |
| SKILLS | Implemented | Skills are labeled loaded/informational; plugin toggles use canonical keys and response-driven commit |
| MEMORY | Partial | Real files open; semantic per-agent memory binding remains pending |
| CRON | Implemented | List/pause/resume is response-driven; failures preserve confirmed state and `cron.changed` refreshes |
| SETTINGS | Implemented | Presentation toggles work; gateway policy controls are tracked and response-confirmed |

## Workspace and presentation

| Capability | State | Notes |
|---|---|---|
| CWD-following file explorer | Implemented | Uses Win32 filesystem scan; empty/error states must never invent files |
| Source/text preview | Implemented | FILES split view and center PREVIEW surface |
| Center/rail duplicate-ID isolation | Implemented | Reusable FILES/ACTIVITY renderers use pane namespaces |
| CRT animation | Implemented | Scanlines, pulse states, animated loading indicators |
| Avatar companion | Implemented | Six visual casts, ten expressions, gaze, possession and subnet indicators; selection does not claim to alter agent behavior |
| Persona/backend binding | Pending approval | Any mapping to `display.personality` must be explicit and response-confirmed |
| Taskbar completion pulse | Implemented | Flashes without stealing focus when a turn finishes in background |
| Generated avatar asset pipeline | Pending | Separate packaging/licensing concern; vector GDI remains baseline |

## Release gates

1. `python gateway_probe.py` passes without mutating configuration.
2. `python interface_contract_test.py` passes.
3. `build.bat` ends with `Built HermesConsole.exe` and introduces no new project-source warnings.
4. A short launch confirms `gateway.ready` and all center/rail tabs respond.
5. Interactive-request tests prove origin-session routing and secret redaction.
6. Model inventory is live and scrollable; no model selection is performed during automated tests.
7. A model-switch test is performed only after the user explicitly approves the exact provider/model.
8. DOX documentation is updated after every durable contract change.
9. `python verify_release.py --full` passes all static and behavioral parity gates before launch verification.
