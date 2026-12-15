# Event scripts as data (design)

Status: design, revised 2026-12-15 with the owner's answers and the coordinator's rulings (section 6). No product
code yet. The implementation plan for D0 and E0–E3 is `2026-12-15-event-scripts-plan.md`.

This is the foundation for editing cutscenes and sequences. The aim: load any story scene, change it, and see the
change at once. Changes include retiming events, moving actors, changing cameras and dialogue, and, as an opt-in look,
art-directing the grey vision actors ("Presence"). Today the Cutscene window (`pc/docs/Cutscene_Player.md`) plays 84 of
the 94 story scenes, scrubs them exactly, flies a free camera and keys scene lighting. It cannot change what a scene
does, because each scene is still the disc's bytecode, run by the decompiled interpreter in `game/battle`.

Event scripts are also the first content of the game-wide Lua/data layer
(`2026-12-15-data-layer-gap.md`, branch `data-layer`, phases D0–D9):
- content is named, not numbered;
- the patch mechanism is generic;
- plugins carry data;
- Lua observes, and acts only through the core.

This design is that survey's phase D1. It uses D0's content root (per user, keyed by disc identity and content
format; D4) and D0's layer engine
(base, shipped, each plugin's `data/`, user) instead of building its own; the event patcher is the first kind-specific
patcher registered on that engine. Where it depends on later data-layer phases, this is marked **(data layer)**.

Lines marked **(uncertain)** are inferences or untested. Everything else was read in the code or measured on the disc
(a scan over the player's own data; nothing committed).

## 1. What exists

**Ours.**

- **The interpreter** is `vs_event_executeScriptThread` (`game/battle/vs_event_executeScriptThread.zig`). It
  dispatches the byte at a cursor through `_opcodeFunctionTable[256]` (`pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c`). Each
  handler receives `(u8* script, short thread)`. Opcode lengths are fixed per opcode (`vs_event_opcodeSizes`). Jumps
  go through `event_jump.zig`. About 200 handlers are already Zig, and they read operands as `script[n]`.
- **The block header** is 16 bytes: format word, dialogue offset, frame-style table offset, vibration table offset,
  8 reserved bytes. The instructions run from byte 16 (`vs_event_initializeEventScriptData.zig`).
- **Where scripts run** (`vs_event_updateEventPlayback.zig`, `load_mpd_cleared_script_door_sections.zig`):
  - EVT files are read into `vs_event_scriptBuffer`, a 6,144-byte heap block (`INITBTL.PRG` 12AC.c). A chained EVT
    goes through `vs_event_chainedEventBuffer` and is copied in.
  - A room's entry script is copied into the same buffer when the room loads.
  - Door scripts run in place in the room's door section, a heap block.
  - BATTLE.PRG has one built-in subroutine (`vs_event_specialSubroutineScript`, 132 bytes).
- **Snapshots** (marks, save states, repros) store the thread cursors and the return, base, jump, dialogue, style and
  pattern pointers as positions in the game heap (`pc/src/snapshot.c`, `LINK_EVENT_*`).
- **Existing tools.** `pc/tools/story_scan.py` already walks every script concretely to build `story.json`. The
  cutscene sequencer shows sampled interpreter places, not a full trace. `pc/assets/cutscenes/opcodes.json` holds only
  handler names.
- **Existing data-layer pieces:**
  - plugin folders (`pc/plugins/<id>`, `pc/user/plugins/<id>`, `pc/docs/Extensions.md`);
  - per-table JSON catalogs generated from the disc at startup, each with its own override format
    (`pc/docs/ContentCatalogs.md`, `ROOD_CATALOG_OVERRIDES`);
  - no shared patch mechanism and no content name tables yet.

**Measured on the disc** (story zones and EVT files below 504, the developers' test rooms excluded):

| | count |
|---|---|
| EVT files with a script (of 512 slots) | 93 |
| room entry scripts | 386 |
| door scripts (in 199 rooms' door sections) | about 266 |
| instructions in EVT and entry scripts | 62,910 |
| distinct opcodes used | 191 |
| opcodes with a nonzero length in BATTLE.PRG's table | 234 |
| largest script | 6,144 bytes (the buffer, full) |

All 479 EVT and entry scripts decode linearly from byte 16 to their dialogue offset with no gap and no unknown opcode.
So the instruction region holds instructions only, and a lossless round trip is straightforward.

**VS-NativePort #202** (CC0; commits 61eff0c49, 3c9133aab; their `origin/main` 4b7495a7e). Their THIRD_PARTY.md lists
only code they adapted from rood-boi, so nothing here is restricted.

- **Schema.** `Native/Content/schemas/events/event-script.schema.json`. Instructions are `{"op", args…, "label"?}`.
  Branches target labels. Dialogue is markup (`{glyph:XX}`, `{code:XX}`). Frame styles and vibration patterns are
  included.
- **Catalog.** `Content/EventOpcodeCatalog.hpp`: 215 operations and 522 typed arguments, each with its bit segment,
  kind, unit, role and the code that reads it, plus the reserved bits. Opcode 0x70 is `transform_palettes` (16 named
  modes; targets actors, scene and background).
- **Import.** `VS.Extract events` is checked byte for byte. Catalog ids (zones, rooms, music…) are recorded with their
  source files. The VM in `Game/src/Event/Script*` runs typed commands by instruction index.
- **Combat Lab.** `Docs/COMBAT_LAB.md` plays any EVT in any room.

## 2. Decisions

### D1. Representation: their vocabulary, our envelope

**Adopted from VS-NativePort:** their operation names, argument names, kinds, units and enum values. They come from a
data file we own, `pc/assets/events/opcodes.json` (committed: facts about the game, no text), converted once from
their catalog. Their names are already checked against a working VM, and sharing them keeps the two ports mutually
readable.

**Changed in our envelope:**

| | VS-NativePort | rood-boi |
|---|---|---|
| document | `vs.event-script` | `rood.event-script` 1; the `script` body has the same shape |
| identity of a document | `event-NNNN` | its content path `events/evt-0041` (also `events/room-009-05`, `events/door-009-11-0`, `events/subroutine`) under the content root. The short ids match `story.json`. |
| instruction identity | index, plus labels on branch targets | every instruction also has a stable `id`: its original byte offset (`"i01a4"`). New instructions get `n<k>`. Patches and look keys address the id. |
| bytes the canonical form loses | side file `import/<id>.json` | inside the instruction, as `"reserved": {…}`, only when nonzero. An edited document still compiles its untouched instructions exactly. |
| references to content | catalog ids for zones, rooms, items, music…; numbers for flags and actors | names for everything (D2), with numeric fallbacks |
| catalog | C++ `constexpr` | `opcodes.json`. It adds our handler name, a timeline `track`, which argument is a duration, and each argument's name table. It replaces `pc/assets/cutscenes/opcodes.json`. |

The codec interprets the catalog's bit segments generically, so one table drives decoding, encoding, validation,
naming, the timeline and the Details panel. Nothing is coded per opcode.

**Coverage.** Their 215 specs against our 234 sized opcodes leaves about 19 without a spec. The corpus uses 191, and
E0 checks that every one of those has a spec. An opcode with no spec decodes as `"op": "raw_0xNN"` with its bytes.
**(uncertain)** Whether the debug-room EVTs need such raw opcodes.

### D2. Names, not numbers

Documents and patches refer to content by stable namespaced names, in the data layer's scheme (survey M3). A resolver
turns names into the game's numbers at compile time, and the codec turns numbers back into names on import.

- **The form:** `<namespace>/<kind>.<name>`, the separator rood already uses for `rood.registry` ids and plugin events.
  - `vs/` is base content: `vs/flag.story-step`, `vs/actor.ashley`, `vs/room.wine-cellar-5`.
  - `<plugin id>/` is content a plugin declares: `user.scenes/flag.lantern-lit`.
  - Short names (`flag.story-step`) resolve in the writer's namespace first, then `vs`, then a unique match; anything
    else is an error.
- **Kinds come from the catalog.** Each argument has a kind (flag, actor, character, item, sound bank, music, room,
  zone, event, line, effect, splash). The codec writes a name only where an argument's kind has a table.
- **Numeric fallbacks, documented and always valid.** A name part that starts with a digit is a number, never a name
  (names start with a letter). The codec writes these where no name exists yet, and the resolver accepts them forever:

  | kind | fallback | example |
  |---|---|---|
  | flag | `vs/flag.<n>` | `vs/flag.0x82` |
  | actor | `vs/actor.model-<n>` / `vs/actor.slot-<n>` / `vs/actor.<n>`, following `vs_event_resolveScriptActorReference` | `vs/actor.slot-2` |
  | room | `vs/room.<zone>-<room>` | `vs/room.9-5` |
  | zone, item, sound bank, music, splash, effect, event | `vs/<kind>.<n>` | `vs/item.0x1a` |
  | dialogue line | document-local `line-<n>`; from outside `events/evt-0041#line-3` | `line-3` |

- **Name tables (owner, survey Q2).** `vs` names live in committed tables `pc/assets/names/vs/<kind>.json`
  (name → number): our own identifiers, seeded from VS-NativePort's ids, never dialogue or other game text, the same
  for every disc region. A plugin declares names in `<plugin>/data/names/<kind>.json`. Plugins may add content beyond the
  original tables (owner, survey Q4; T12 lifts the heap capacity by default, with the original size kept as a test
  profile). Still bound by fixed tables, and listed so: (1) numbers the compiled bytecode must carry, since an event
  argument holds only its operand's bits (a flag, an item or an event file number above that width cannot be written
  into a script until E-VM's typed operands); (2) the game's fixed-length arrays indexed by number, the state flags
  (`vs_main_stateFlags`) and the item records, until D4 widens them; (3) runtime slots that are not tables (17 actor
  slots per room). Everything else a plugin adds gets a fresh number from the registry.
- **A seed and a separate task.** E1 ships the resolver with a seed: flag 130 as `vs/flag.story-step`. That is enough to
  test the resolver, the fallbacks and the round trip. Producing the real tables is N1 (unblocked), part of survey phase
  D4. Its sources are `story_scan` flags, `story.json`, the room catalog, and VS-NativePort's string ids. Names
  are added over time and never renamed.

### D3. How the game runs it: compile to bytecode now, a native VM later

**Now:** the game compiles each document (base plus layers, names resolved) to the original byte form and puts it
where the disc bytes went. The existing Zig interpreter runs it.

- **Exactness is total and cheap to prove.** An unmodified document compiles to the disc's bytes; import checks this
  for every script. Interpreter, handlers, marks, save states, repros and route digests all see identical memory.
- **Effort.** A codec and a load seam take days. A native VM means retyping about 216 handlers' operand reads and
  changing the cursor model in snapshots: weeks, each step with its own proof.
- **Always on.** There is no "use JSON scripts" setting: every script the game runs comes through the compiler, so the
  path is exercised by every test.
- **The PS1 ties we keep for now:**
  - EVT and room entry scripts must fit the 6,144-byte buffer, text included;
  - a door script must fit its original place in the door section, until E2b relocates grown ones;
  - branch displacements are 16-bit.

  The editor reports when a script exceeds them; it never truncates.

**Later (track E-VM, de-PS1):** handlers move, family by family, to typed operands decoded once at load, in Zig.
Then the cursor becomes an instruction index, and the compile step and its limits go away. The bytecode is the oracle
while this happens: each family is proven by identical route digests.

### D4. Import: at startup into pc/build, verified byte for byte

The codec is host C++ (`pc/src/event_codec.cpp`; content loading, not game logic) with one implementation:

- **At startup.** The game imports every script into the content tree's `events/` folder, recording each document in
  D0's manifest (source file and sha256, codec and catalog versions). This happens before the first script loads, when
  the manifest's entries are missing or stale. The output holds game text, so it is never committed.
- **Where (owner, survey Q1):** one root per user, shared across builds and worktrees: `$XDG_DATA_HOME/rood-boi/content` on Linux (default
  `~/.local/share`), `%LOCALAPPDATA%\rood-boi\content` on Windows, `~/Library/Application Support/rood-boi/content`
  on macOS; `ROOD_CONTENT` overrides it, and tests always use a temp root. Inside it, content is keyed by disc identity
  and content format: `<root>/<disc id>/<format>/`, each with its own manifest. The disc id is the executable's name
  plus the first 12 hex digits of its sha256 (`SLUS_010.40-…`), so different discs and regions never collide. The
  format is the codec and schema version set (`v1`), so builds of different ages keep their own trees instead of
  re-importing over each other. Writers take a lock file in that folder, and documents are written atomically.
- **From the command line.** `rood_host --events-import` does the same and exits. Tests use it, and so can
  `build_boot.py`.
- **The round-trip gate.** A document is published only if `compile(import(bytes)) == bytes`. A failure names the
  script and the first differing byte, and that document stays unpublished. The game then refuses to start that script
  and says so; there is no silent fallback.
- **Scope.** All EVT slots with a script (debug ones too), every room entry and door script, and the subroutine.
  Dialogue, frame styles and vibration tables round-trip as structured data. Dialogue needs a new **lossless** markup
  codec (`pc_ui_text_decode` drops controls).

### D5. Edits: the event patcher on D0's layer engine, carried by plugins

D0 gives one layer stack for every kind of content, lowest first:

1. **base:** the content tree (`<root>/<disc id>/<format>/events/<doc>.json`, generated, read-only);
2. **shipped:** `pc/assets/data/` where a kind has shipped defaults (events have none);
3. **plugins:** each enabled plugin's `data/` folder at the mirrored path (`<plugin>/data/events/evt-0041.json`), in
   plugin load order;
4. **user:** `pc/user/data/` at the same mirrored path.

D0's generic verbs (replace, merge with keyed records) are not enough for scripts. A merge cannot express "insert this
instruction after that one and keep the branches' labels valid", and an edit must be pinned to the base it was made
against. So events register the **first kind-specific patcher** on the engine. A layer file under `events/` whose
envelope is `rood.event-patch` is handed to it; any other file there is refused by name.

```json
{"schema": "rood.event-patch", "schema_version": 1,
 "target": "events/evt-0041", "base_sha256": "…", "apply": "preview",
 "edits": [
  {"set": "/script/instructions/@i01a4/frames", "value": 40},
  {"insert": "/script/instructions", "after": "i01a4", "value": {"id": "n1", "op": "wait_frames", "frames": 12}},
  {"remove": "/script/instructions/@i01c0"},
  {"set": "/script/text/@line-3/markup", "value": "…the author's own words…"}
 ]}
```

- **Paths** are JSON pointers plus `@key`, which selects the array element whose `id` is `key`. Because instructions
  and lines are addressed by id, edits survive re-imports and edits made before them.
- **`base_sha256`** pins the base. A mismatch is refused, never reinterpreted.
- **A bad patch** is skipped and named in the log, as for any D0 layer. The others still apply. The document is then
  validated, and a document that fails validation is refused (the script will not start), not run.
- **There is no separate event layer folder.** The owner's edits live in a plugin of their own (`pc/user/plugins/<id>`,
  "Save into plugin X"), or in D0's user layer. Sharing a scene edit means copying the plugin folder (owner, Q6).

**When a patch applies** (coordinator's ruling on Q1). The `apply` field is the event patcher's:

- `apply: "play"` (the default) applies wherever its layer is active: ordinary play and the Cutscene window. Enabling
  the plugin is the opt-in.
- `apply: "preview"` applies only in the Cutscene window.
- The editor saves new scene edits as `preview`. Each edited scene has a **Use in play** switch that flips its
  documents' patches to `play`, and it is off until the player turns it on.
- In the Cutscene window, the plugin being edited applies even if it is disabled in Options (it is what is being
  edited); other plugins apply only if enabled.
- These are content choices, not settings that gate correctness: unedited scripts are identical in every case.

**Scenes and documents.** A scene in `story.json` maps to documents through its event id (source 0 is an `evt`, 1 a
`room`, 2 a `door`), following 0xF7 chains. A document used by several scenes (`room-057-00` at steps 58 and 71) is
patched once, and the editor names the other scenes it affects.

**Exactness.**

- The compiled script is game state: it sits in the heap, which marks hold.
- Each take records the digest of every compiled script it loads, and repros record the active layers.
- A replay with different digests reports a divergence.

### D6. Lua: patches, hooks, read-only state; effects only through the core

- **E3 (documents):** D0's `rood.data` already gives `get("events/evt-0041")`, `base(…)`, `patch(…)` (a
  `rood.event-patch` table, held by the calling plugin and dropped when it unloads) and `on_change`. Events add only
  `rood.event.on_load(fn(doc))`, called before each compile, and `rood.event.compile(doc)`, which returns the size and
  digest or the refusal.
- **E4 (hooks):** `rood.event.on_instruction{doc=, id= | op=, when="before"|"after", fn}`, called from the
  interpreter loop. Hooks get read-only views:
  - `rood.event.threads()` returns per thread `{doc, id, op, wait_frames, running}`;
  - the current document and instruction.
- **Effects run only through the core.** A hook cannot write game memory or move a cursor. It can call core actions,
  and core actions are logged as take inputs so replays stay exact. **(data layer)** Only patching exists in E3–E4;
  other core actions (set a flag, start an event) wait for the data layer's action API, and until then hooks only
  observe.
- Hooks run on the game thread inside the plugin budget. A hook that faults is disabled as other plugin faults are;
  the script runs on.

### D7. Live edits during a take: an edit is a logged input at frame M

When a document changes during a take:

1. From the execution trace (E4), find M, the first frame at which a changed instruction ran. If none has run, M is
   the current frame.
2. Rewind to the mark at or before M and play to M exactly.
3. Apply a **script revision** at M:
   - recompile;
   - write the new bytes into the script's buffer;
   - remap the thread cursors and the return, jump and dialogue pointers through
     old offset → instruction id → new offset.

The revision is logged in the take, as pad input is. Seeking before M replays the old script. Playing past M applies
the revision at M again. The take is cut at M first, so everything after M is live.

**(uncertain)** A cursor on a deleted instruction moves to the next survivor in its thread. A cursor inside a removed
branch refuses the revision at M; the start mark is used instead.

### D8. The unverified scenes

`story.json` has 10 scenes with `verified: false`. I re-ran them today with `story_verify.py --scenes …`:

| scene | name | frames | why it is unverified |
|---|---|---|---|
| room-009-00-s000 | Into the Wine Cellar | 174 | `skip`: no dialogue, over in under 240 frames. Skip scenes are left out of the catalog, so `start` answers "no scene … in the catalog". |
| room-009-07-s005 | (a cellar room's script) | 36 | skip |
| room-032-00-s021 | (the Town Center gate's script) | 56 | skip |
| room-050-00-s034 | (a mine room's script) | 36 | skip |
| room-050-23-s036 | (a mine room's script, later) | 36 | skip |
| room-051-06-s057 | (a mine room's script) | 56 | skip |
| room-053-16-s071 | (a quarry room's script) | 36 | skip |
| room-030-05-s074 | (a temple room's script) | 36 | skip |
| room-026-00-s079 | The Cathedral's summit (marked major) | 36 | skip. The room's entry script only sets things up; the remembered scene is `room-027-00-s079` (verified). It does run one grey 0x70 on an actor. |
| door-009-11-0-s006 | A way blocked | 142 | **Plays**: ended, take on, but only 4 interpreter places, below `MIN_OFFSETS` 8. No dialogue box waited, so the branch with its two lines **probably was not taken (uncertain)**. |

Nine of the ten are short setup scripts that the "8 places" rule cannot pass. The fix:

- **Criterion (E6).** Verify by coverage from the full trace: the threads ended, or a chain or room change handed
  over, and the trace covers the instructions the static walk predicts for the scene's flags.
- **Listing (owner, Q5).** Setup scripts and the debug-room events get their own **collapsed** group in the scene list
  ("Setup and debug scripts"), playable and editable.
- **door-009-11-0-s006.** The editor shows which branch ran and on what condition. Either fix its boot state (flags,
  an item, a cell) so the dialogue branch runs, or record that the branch depends on play.

### D9. The first tool slice

The owner works best in UE- and Houdini-style tools: select a thing, edit its parameters, see the result live. So the
timeline is a **view of what ran**. Editing happens mostly through selection, the Details panel and viewport gizmos,
and the take replays from M after every change.

**Rows**, built from the trace and the catalog's `track` (the existing sequencer: same ruler, zoom, marks and
playhead):

- **Actors:** one row per actor, labelled by name. Walks, slides, faces and turns, animations, scale, tint, spawn and
  remove, attachments.
- **Camera:** position and target moves, tracks, origin, projection and shake, follow and restore.
- **Dialogue:** box open → text → dismiss as one clip showing the line, the speaker and the box placement.
- **Vision / palette:** 0x70 clips per target, grey modes highlighted, with the Presence lane under it (only while the
  Presence plugin is enabled, D10).
- **Screen:** fades, transitions, framebuffer effects, weather, room geometry groups.
- **Sound and music.**
- **Flow:** waits, branches taken (with the condition's value), threads, chains, room changes.
- **Lighting keys**, as today.

Instructions that did not run (other branches) are in Details' script view.

**Operations**, all live:

1. **Select** a clip, or click an actor in the viewport to select its row. Details shows the typed arguments with
   names, units and the catalog's summary.
2. **Set any argument** (sliders and fields with the catalog's ranges, enums and names as menus).
3. **Retime** (owner, Q4):
   - dragging a clip's start moves it and **shifts the rest of that actor's clips in its thread** (it changes the
     nearest preceding `wait_frames`, inserting one if needed);
   - with **Alt**, only that clip moves (the following wait is shortened to compensate);
   - dragging a clip's end changes its duration argument.
4. **Move an actor** with a viewport gizmo (tiles snapped for tile ops).
5. **Camera from view:** on an absolute camera clip, "Set from view" writes the free camera's pose. Clips relative to
   an actor or bone show their arguments only **(uncertain: how many story shots are absolute)**.
6. **Dialogue:** edit the markup inline, plus the box geometry and speaker. Text too long for the box is flagged.
7. **Insert, duplicate, delete** an instruction from a searchable catalog palette.
8. **Compare** with the base script (a second take of the base, not a setting), and loop a range.
9. **Save into plugin X:** pick one of your plugins in `pc/user/plugins`, or create one (default `user.scenes`; an
   optional plugin with a manifest and an empty `main.lua`). Also **Use in play** per scene, Reload, Revert, Undo and
   Redo.

**Pilots** (owner, Q3): evt-0041 (Joshua's sight) first, then room-009-05 (Something stirs in the dark, the Wine
Cellar boy) as the second check.

### D10. Presence: an opt-in look, shipped as a plugin

Owner (Q2): "This should be a matter of choice, not replacement." The classic grey stays the default.

**What the game does.** A vision actor is greyed by opcode 0x70 on an actor or scene target. On the disc only mode 6
`grey_base` (45 uses) and mode 2 `grey_current` (5 uses) occur; dark grey modes 3 and 7 never do outside debug rooms.
Mode 8 `restore_base` undoes the grey.

Grey 0x70 appears in 9 EVT files and 8 room scripts. The verified story scenes among them are:

- evt-0027, evt-0028;
- evt-0041 (Joshua's sight: 6 uses);
- evt-0045;
- evt-0069 (Hardin's past);
- evt-0070;
- room-009-05 (the Wine Cellar boy);
- room-009-12 (Ashley remembers: 5 uses);
- room-032-17, room-057-00, room-069-00.

The rest are evt-0026, evt-0056, evt-0082, room-026-00, room-048-03 and room-070-00.

**The split.**

1. **Timing is script-owned.** When an actor becomes a vision is the 0x70 clips. Retiming them is an ordinary script
   patch.
2. **The core reports.** The 0x70 handler (`vs_battle_script_70_transformColors.zig`) reports what it did to the host
   (`pc_event_palette_observed`: target, resolved actor slot, mode, duration, colour). This is host state that changes
   no game state, so replays stay exact. The host keeps "in vision since frame f, fading over d" per actor, and the
   renderer gains an actor-tagged pass that a look can drive. These are core engine capabilities, with no look of
   their own.
3. **The look is a plugin, `rood.presence`.**
   - It is shipped, optional, and `default_enabled: false`.
   - Its data holds the look's parameters: `data/looks/presence.json`, tunable, with a dev-tools panel, RPC and Lua.
     Candidates: desaturation over or instead of the CLUT grey, tint, translucency and depth fade, rim light, emissive
     or volumetric haze, noise or flicker, bloom.
   - Per-scene keys and a per-scene on or off live in `data/scenes/<scene>.json`, anchored to instructions:
     `{"at": "events/evt-0041@i01a4", "offset": 10, …}`. They follow retiming and work in ordinary play.
4. **The choice** (coordinator's ruling on the per-scene default).
   - Globally: enable the plugin.
   - Per scene (coordinator's ruling): once enabled, it applies to every scene with a 0x70 grey aimed at actors
     (target 0), whether one figure or several, with a per-scene opt-out in its data. Those are evt-0026, 0027, 0028,
     0041, 0056, 0069, 0082 and rooms 009-05, 009-12, 026-00, 032-17, 048-03, 057-00, 069-00, 070-00. Whole-scene
     greys (target 1) and background ones (target 2) keep the classic look; evt-0045 and evt-0070 grey only the whole
     scene.
   - With the plugin off, nothing changes: the classic grey, exactly.

**(uncertain)** The renderer details are E7b's job:
- actor draw items must carry their actor slot;
- the pass must choose between working from the base palette or the greyed one.

Proof follows the real-play rule: captures of evt-0041 and room-009-05 in the owner's settings, with the plugin on and
off.

## 3. Phases

Each phase lands on its own with its tests (`pc/tests/run.py` suites for touched paths, the Windows build check, at most
20 minutes per landing). Estimates are agent time.

| # | Phase | Tests | Est. | Depends on |
|---|---|---|---|---|
| E0 | **Catalog**: `opcodes.json` from their catalog plus our handler names, tracks, duration roles and name kinds; replaces `cutscenes/opcodes.json` | lint: lengths equal BATTLE.PRG's table, handlers exist; corpus coverage (disc) | 0.5 d | |
| D0 | **Content root and layer engine** (data-layer survey, planned with E0–E3 in `2026-12-15-event-scripts-plan.md`): per-user content root keyed by disc and format, manifest, the layer engine with registered patchers, plugin `data/` and user layers, `rood.data`, RPC `data`, the catalogs moved onto it, `ROOD_CATALOG_OVERRIDES` deleted | engine unit tests; `status_catalog_smoke` through the user layer | 3–4 d | must land before E1 (root) and E3 (engine) |
| E1 | **Codec and import**: generic bit segments, ids, labels, reserved bits, lossless markup, frame styles, vibrations; name resolver with fallbacks plus the seed table; startup import into the content tree's `events/`; `--events-import`; schema | unit tests without the disc; the `event_roundtrip` suite: every script byte for byte; schema validation | 2.5 d | D0 root |
| E2 | **Load seam**: every script the game runs is compiled from its document (EVT, chained EVT, room entry, doors in place, subroutine); always on | classic routes and cutscene smokes digest-identical to main; refusal on a corrupt base | 1.5 d | E1 |
| E2b | **Relocate grown door scripts** into their own heap block | edited door script longer than its slot plays; snapshots round-trip | 1 d | E2 |
| E3 | **The event patcher on D0's engine**: `rood.event-patch` (`@id` paths, set, insert, remove, `base_sha256`, `apply`), its schema, the preview context, `rood.event.on_load` and `compile`, take digests | unit tests for the patcher; `event_patch_smoke`: a plugin patch retimes a wait in evt-0041 in play, preview patches only in the window, unedited scenes identical | 2 d | E2, D0 engine |
| N1 | **Name tables** (committed, seeded from VS-NativePort's ids): flags, actors and characters, rooms, zones, items, music, sound banks, events | lint: unique, no dialogue or game text; re-import keeps every script byte-exact | 2 d, then ongoing | E1 |
| E4 | **Trace, hooks, live revisions**: full per-frame instruction trace; `on_instruction` hooks (observe-only); `threads()`; revisions at M with cursor remap | edit at M: frames before M identical, after M exact on repeat; hooks don't change digests | 3 d | E3; **(data layer)** core action API for effects |
| E5 | **Timeline slice** (D9) with Save into plugin X and Use in play | RPC-driven smoke per operation; screenshots of evt-0041 and room-009-05 | 4 d | E4 |
| E6 | **Verification**: coverage criterion, the collapsed "Setup and debug scripts" group, door-009-11 resolved | full `story_verify` run (daytime, under play mode) | 1 d | E4 |
| E7a | **Presence core**: the 0x70 observation, per-actor vision state, Presence lane | vision intervals for evt-0041 match the trace; replay exact | 1 d | E4 |
| E7b | **`rood.presence` plugin and render pass** | real-play captures of evt-0041 and room-009-05, plugin on and off; classic identical when off; frame cost | 2–3 d | E7a |
| E8 | **Any script in any room** (Combat Lab's idea) | evt-0041 in its room and in a test room | 1 d | E3 |
| E-VM | **Typed handlers, then a native VM** (Zig), family by family | identical route digests per family | 2–3 weeks | after E5 |

The critical path to the owner's first tool is D0 → E0 → E1 → E2 → E3 → E4 → E5, about 17 agent-days (E0 can run
alongside D0). N1 runs alongside from E1.

## 4. Uncertainties

- **Meanings.** Their catalog was written against their own C++ handlers. The round trip proves the encoding, not the
  meaning. Each argument is checked against our Zig handler when the editor exposes it; until then it is marked
  "unchecked".
- **Unspecced opcodes** in debug EVTs.
- **Door relocation (E2b)** and its interaction with `vs_event_freeRoomEventSections` and the `LINK_EVENT_DOORS` root.
- **The revision cursor rule** for deleted instructions or branches (D7).
- **Camera ops relative to actors and bones.**
- **The Presence pass:** actor-tagged draw items, and base or greyed palette. The per-scene default once the plugin is
  enabled.
- **door-009-11-0-s006**'s skipped branch.
- **Host state outside marks** (the Room Browser's bookkeeping, the audio mix), already a stated limit of takes.
- **The data-layer dependencies:**
  - D0 (content root and engine) before E1 and E3;
  - survey D5 (game events and core actions) for Lua effects (E4).

## 5. Remaining questions

- None open.

## 6. Answers and rulings (2026-12-15)

- **Q1, edits in ordinary play.** The owner was undecided; **the coordinator ruled**:
  - each edited scene has a "use in play" switch, off until the player turns it on, and until then the edit applies
    only in the Cutscene window;
  - a plugin's scene patches apply in play whenever that plugin is enabled (enabling is the opt-in).

  This became `apply: preview | play` (D5).
- **Q2, Presence** (owner). "A matter of choice, not replacement": classic grey stays the default. Presence is an
  opt-in look, chosen globally and per scene, shipped as an optional plugin (D10).
- **Q3, pilots** (owner). evt-0041 first, room-009-05 second.
- **Q4, retiming** (owner). Dragging shifts the rest of the actor's thread; a modifier (Alt) moves only that clip.
- **Q5, setup and debug scripts** (owner). Listed, in their own collapsed group.
- **Q6, sharing** (owner). Scene edits are shareable as plugin packages: a plugin folder carries event patches.
- **New requirement** (owner). The Lua/data layer: names not numbers (D2), patches on the shared layer engine (D5),
  Lua hooks with effects through the core (D6), and an editor that saves into a plugin (D9).
- **Presence default (coordinator's rulings).** With the plugin enabled it applies to every scene with a 0x70 grey
  aimed at actors, one figure or several, with a per-scene opt-out; whole-scene and background greys keep the classic
  look (D10).
- **Survey answers (owner).** The content root is per user, keyed by disc identity and format (D4); vanilla names are a
  committed table seeded from VS-NativePort's ids (D2, N1 unblocked); plugins may add content beyond the original tables (T12: heap capacity
  lifted by default, the original size kept as a test profile).
- **Coordinator, after the data-layer survey.** Use D0's content root and layer engine instead of our own; the event
  patcher is the engine's first registered patcher. Names are `vs/<kind>.<name>` and `<plugin id>/<name>`.
