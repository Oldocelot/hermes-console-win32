# Avatar Cast Spec — Original Signal Crew

Hermes Console includes six original 2D vector characters designed for its
low-light green-phosphor cyberpunk interface. They were independently designed
for this project and do not map to characters from games, films, comics, or
other media.
All share the `AvatarPose` rig in `src/avatar_cast.h`; their visual identity is
independent of the model/provider used by Hermes.

| # | Name | Role | Original design language | Temperament |
|---|---|---|---|---|
| 1 | **VANTA** | Signal Warden | Obsidian faceted mask, horizontal phosphor waveform, twin receiver fins, angular mantle. ERROR breaks the waveform into red fault segments. | Decisive incident responder. Compresses noise into a concrete next action and favors reversible fixes. |
| 2 | **IONA** | Relay Oracle | Porcelain synth face, asymmetric silver forelock, detached cyan halo nodes, circuit freckles. THINK makes the halo orbit and turns its center amber. | Patient systems thinker. Surfaces dependencies, uncertainty, and second-order effects before committing. |
| 3 | **MOSS** | Archive Tender | Sage-green synthetic face, round amber data lenses, copper leaf antenna, layered brown archive collar. HAPPY grows a tiny phosphor sprout. | Curious knowledge keeper. Connects old context to current work and documents what will matter later. |
| 4 | **RIVET** | Hull Mechanic | Orange segmented work cap, cyan flip-up optics, dark steel jaw brace, asymmetric utility collar. TALK animates an audio meter on the brace. | Practical builder. Prefers measured repairs, simple tools, and verification over theory. |
| 5 | **PULSE** | Grid Courier | Violet face shell, cyan signal crest, magenta cheek traces, split high collar. HAPPY sends a green packet spark across the crest. | Fast, upbeat coordinator. Keeps work moving and reports progress without hiding risk. |
| 6 | **ORBIT** | Signal Familiar | Floating circular terminal chassis, square phosphor face display, three antenna beads, articulated cable tabs. SLEEP shows a drifting low-power glyph. | Friendly diagnostic companion. Breaks large failures into small probes and watches system health. |

## Rendering rules

- Pure Win32 GDI vector drawing (`Polygon`, `Ellipse`, `RoundRect`, lines and
  rectangles); no copied sprites, textures, logos, or external art assets.
- Shared rig: blink, mouth flap, brow raise, pupil drift, and the expression
  enum (`SLEEP`, `IDLE`, `THINK`, `TALK`, `HAPPY`, `ERROR`, `SAD`, `LAUGH`,
  `SURPRISED`, `ANGRY`).
- Silhouettes, facial structures, accessories, and expression flourishes are
  intentionally distinct across the cast.
- Colors remain legible over `C_VOID` plus scanlines, with phosphor green as
  primary UI light, amber for thought/warnings, and red for faults.

## Avatar identity and agent behavior

- Selecting a cast member changes the visual identity and optional local
  persona copy; it does not select or imply a model/provider.
- The installed gateway owns supported personalities through its real
  `display.personality` configuration. Any future cast-to-gateway mapping must
  be explicit, response-confirmed, and separately approved.
- Up to six concurrent agents may display distinct avatars. Assignment remains
  independent of model/provider selection.

## Subagent communication

- `a->mainAvatarIdx` stores the user's primary selection.
- Each `subagent.start` receives `avatarIdx = (1 + slot) % 6`, keeping worker
  faces distinct from the primary face.
- `a->speakingAvatar` follows the active subagent and returns to the primary
  selection on `subagent.complete` or `turn.end`.
- The name plate's `SUBNET` strip shows registered workers and active state.
