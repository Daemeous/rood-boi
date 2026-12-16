# Event scripts as data: D0 and E0–E3 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** every event script the game runs is compiled from a named, layered JSON document, generated from the player's
disc and byte-identical to it when unmodified. Plugins and the user layer can patch scripts by instruction id.

**Architecture:**

- **D0** (the data-layer survey's phase) builds one generated content root (per user, shared across builds and
  worktrees, keyed by disc identity and content format, one manifest per tree) and one
  layer engine: base, shipped, each enabled plugin's `data/`, user. It has a registry of kind-specific patchers,
  `rood.data` and RPC `data`. The existing catalogs move onto it.
- **E0** turns VS-NativePort's opcode catalog into our data file.
- **E1** is a catalog-driven host C++ codec. It imports every script into the content root, with a byte-for-byte
  round-trip gate and names resolved through a small resolver.
- **E2** compiles every script at the point the game hands it to the Zig interpreter.
- **E3** registers the event patcher on D0's engine.

**Tech Stack:** host C++17 (`prefab::Json` from `pc/src/light_prefabs.h`), Zig 0.x game code (`game/battle`), Lua 5.4
plugin API (`pc/src/lua`), Python 3 tools and tests (`pc/tools`, `pc/tests`), CTest unit tests (`pc/CMakeLists.txt`),
`pc/tests/run.py` suites.

**Spec:**
- `pc/docs/plans/2026-12-15-event-scripts-as-data-design.md` (this branch, `event-data`);
- D0 from `pc/docs/plans/2026-12-15-data-layer-gap.md` (branch `data-layer`), sections M1, M2 and phase D0.

## Ordering and the D0 dependency

D0 must land before E1 and E3: E1 writes into D0's content root and manifest, and E3 is a patcher on D0's engine. E0
does not depend on D0 and can be done in parallel.

Order: Tasks 1–4 (D0) and Task 5 (E0) in any interleaving; then Tasks 6–9 (E1); Task 10 (E2); Task 11 (E3).

Landings:
- D0: Tasks 1–4;
- E0: Task 5;
- E1: Tasks 6–9;
- E2: Task 10;
- E3: Task 11.

Each landing passes the landing budget (build, the touched suites, the Windows build check, at most 20 minutes).

## Global Constraints

- Game text and disc-derived data are never committed. Generated content goes in the per-user content root:
  `$XDG_DATA_HOME/rood-boi/content` on Linux (default `~/.local/share`), `%LOCALAPPDATA%\rood-boi\content` on Windows,
  `~/Library/Application Support/rood-boi/content` on macOS; `ROOD_CONTENT` overrides it; tests always set a temp root.
  Under it, `<disc id>/<format>/` is one content tree (disc id = executable name + first 12 hex of its sha256; format =
  `v1`). The player's data layer is `pc/user/data` (`ROOD_USER_DATA`).
- Vanilla names are a committed table of our own ids (seeded from VS-NativePort's ids), never dialogue or game text.
- Text stays addressable by key (document + line id), so a later language layer can replace it; nothing merges text by
  position.
- Tables are JSON only; other formats arrive through converters in `pc/tools`.
- Battle and game logic stays Zig; host tools and content loading are C/C++; no C++ game logic.
- An unmodified script must compile to exactly the disc's bytes. Every route digest stays identical to main.
- Replays, takes and marks stay exact.
- No setting gates correctness. The JSON path is always on, with no fallback to raw disc bytes.
- Look-and-feel values in data, never constants.
- Names: `vs/<kind>.<name>` for base content, `<plugin id>/<kind>.<name>` for plugin content. A name part that starts
  with a digit is a numeric fallback (`vs/flag.0x82`, `vs/actor.slot-2`, `vs/room.9-5`).
- Refusal, not fallback. A bad patch is skipped and named in the log. A document that fails the round trip or
  validation is not published or run, and the game says which.
- VS-NativePort (CC0) material: catalog content and decoding logic may be ported. Record their commit `4b7495a7e` in
  the commit message. Nothing listed in their THIRD_PARTY.md.
- Committed files contain no home or session paths. Commit messages end with
  `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
- Tests run under `nice -n 15`, one game at a time (`pc/tests/run.py -j 1`).

## Review Focus

1. **A stale or shared content tree.** After a disc or codec change the manifest differs, so the game must re-import,
   never run old documents; two games (two worktrees) starting at once must not corrupt the shared tree; a second disc
   must get its own tree. Tests: Task 9 `test_stale_manifest_reimports`; Task 1 `lock_excludes_second_writer`,
   `discs_do_not_collide`.
2. **A patch whose base moved.** A `base_sha256` mismatch must refuse that patch with a log line naming the plugin and
   file; the script runs unpatched. Test: Task 11, `patch_base_mismatch_refused`.
3. **An edit that makes a script too big.** It must not start and must say why; it must never truncate. Test: Task 10,
   `oversize_refused` (EVT/entry over 6,144 bytes; door over its span).
4. **A name no table knows.** A typo in a patch (`vs/flag.storystep`) must fail compile with the name, never resolve to
   0. Test: Task 8, `unknown_name_errors`.
5. **A disabled plugin's patch.** It must not apply in play. In preview it applies only when the plugin is the one being
   edited. Test: Task 11, `preview_and_disabled_layers`.

---

### Task 1: Content root and manifest (D0, M1)

**Files:**
- Create: `pc/src/content_root.h`, `pc/src/content_root.cpp`
- Create: `pc/tests/content_root_test.cpp`
- Modify: `pc/CMakeLists.txt` (test target), `pc/tools/build_boot.py` (add `content_root.cpp` to the host sources list beside `status_catalog.cpp`)

**Interfaces:**
- Produces (namespace `content`):
  - `std::filesystem::path root();` returns `$ROOD_CONTENT`; else on Linux `$XDG_DATA_HOME/rood-boi/content` (with
    `$XDG_DATA_HOME` defaulting to `$HOME/.local/share`), on Windows `%LOCALAPPDATA%\rood-boi\content`, on macOS
    `$HOME/Library/Application Support/rood-boi/content`.
  - `std::string disc_id();` is the executable's disc name plus the first 12 hex digits of its sha256
    (`"SLUS_010.40-1a2b3c4d5e6f"`), read through `pc_asset_load`.
  - `constexpr char kFormat[] = "v1";` bumps whenever a codec or schema change makes old trees unreadable.
  - `std::filesystem::path tree();` returns `root() / disc_id() / kFormat`. Every path below is relative to it.
  - `class TreeLock { public: explicit TreeLock(const std::filesystem::path& tree); bool held() const; };` takes an
    exclusive lock on `tree()/.lock` (`flock` on Linux and macOS, `LockFileEx` on Windows), waiting up to 30 s; it
    releases in the destructor.
  - `struct ManifestEntry { std::string path; std::string source; std::string source_sha256; std::string codec; int schema_version = 1; };`
    `path` is relative to the root (`"events/evt-0041.json"`), `source` a disc path (`"EVENT/0041.EVT"`).
  - `class Manifest`:
    - `static Manifest load();` (missing file: empty);
    - `const ManifestEntry* find(const std::string& path) const;`
    - `bool current(const ManifestEntry& want) const;` (true when an entry with that path has the same source, sha256,
      codec and schema_version and its file exists);
    - `void put(const ManifestEntry&);`
    - `void drop_prefix(const std::string& prefix);`
    - `bool save(std::string* error) const;`
  - The manifest file is `tree()/manifest.json`, shaped `{"schema": "rood.content-manifest", "schema_version": 1,
    "disc": "<disc id>", "format": "v1", "entries": {"<path>": {source, source_sha256, codec, schema_version}}}`.
    `load()` treats a manifest whose `disc` or `format` differs from the running build's as empty.
  - `bool write_document(const std::string& path, const prefab::Json& doc, std::string* error);` writes under `tree()`,
    creating folders, atomically (temp file plus rename).

- [ ] **Step 1: Write the failing test.** `content_root_test.cpp` with `ROOD_CONTENT` set to a temp folder:
  - `put` + `save` + `load` round-trips an entry;
  - `current()` is false when the sha256 differs, when the codec differs, and when the document file is missing;
  - `write_document` then reading the file back gives the same `json_write`;
  - `drop_prefix("events/")` removes only those entries;
  - `root_from_env`: with `ROOD_CONTENT` unset and `XDG_DATA_HOME` set to a temp folder, `root()` is
    `<temp>/rood-boi/content`;
  - `discs_do_not_collide`: two disc ids (a test hook `content::set_test_disc_id`) give two trees, and each manifest
    keeps only its own entries;
  - `lock_excludes_second_writer`: a forked child holding `TreeLock` makes the parent's `TreeLock` wait until the
    child exits (Linux test; the Windows path is compiled and checked by the Windows build).
- [ ] **Step 2: Register it and run it.** Add the CTest target `content_root` (pattern: `material_stack_test` in
  `pc/CMakeLists.txt`). Run `ctest --test-dir pc/build -R content_root`. Expected: FAIL (it does not build).
- [ ] **Step 3: Implement `content_root.cpp`.** Use `prefab::json_parse` and `json_write`.
- [ ] **Step 4: Run the test.** `ctest --test-dir pc/build -R content_root`. Expected: PASS.
- [ ] **Step 5: Commit.** `D0: per-user content root keyed by disc and format, manifest, tree lock (ROOD_CONTENT)`.

### Task 2: Layer engine with patcher registry (D0, M2)

**Files:**
- Create: `pc/src/data_layers.h`, `pc/src/data_layers.cpp`
- Create: `pc/tests/data_layers_test.cpp`
- Modify: `pc/src/lua/lua_plugins.cpp` (export the plugins' data folders), `pc/CMakeLists.txt`, `pc/tools/build_boot.py`

**Interfaces:**
- Consumes: `content::tree()` (Task 1).
- Produces:
  - `extern "C" void pc_lua_data_dirs(void (*fn)(const char* id, const char* dir, int enabled, void* ud), void* ud);`
    walks `rl::load_order()` and reports every plugin whose folder has a `data/` subfolder.
  - Namespace `data`:
    - `enum class Context { Play, Preview };`
    - `struct Layer { std::string name; std::filesystem::path dir; bool enabled; };` Names are `"base"`, `"shipped"`,
      `"plugin:<id>"`, `"user"`. Directories: `content::tree()`, `pc/assets/data`, `<plugin>/data`,
      `$ROOD_USER_DATA` else `pc/user/data`.
    - `std::vector<Layer> layers();` (lowest first; plugins in load order, disabled ones included with
      `enabled = false`).
    - `void set_editing_plugin(const std::string& id);` In `Context::Preview` that plugin's layer applies even when
      disabled. `""` clears it.
    - `bool merge(prefab::Json& doc, const prefab::Json& patch, std::string* error);` is the generic merge (rules in
      Step 3).
    - `using Patcher = std::function<bool(prefab::Json& doc, const prefab::Json& layer_file, Context ctx, std::string* error)>;`
      A patcher returns false to skip that layer file with `*error` logged.
    - `void register_patcher(const std::string& prefix, Patcher p);` For example `"events/"`: every layer file under
      that prefix goes to the patcher instead of `merge`.
    - `struct Effective { prefab::Json doc; std::vector<std::string> applied; std::vector<std::string> skipped; };`
      `applied` and `skipped` hold `"<layer>: <reason>"` lines.
    - `bool effective(const std::string& path, Context ctx, Effective* out, std::string* error);` reads `base/<path>`,
      applies each later enabled layer's file at the same path, then the dynamic patches. It returns false only when
      the base is missing.
    - `void add_dynamic(const std::string& owner, const std::string& path, const prefab::Json& patch);` and
      `void drop_dynamic(const std::string& owner);` hold patches registered from Lua (owner = plugin id). They apply
      after that owner's file layer.

- [ ] **Step 1: Write the failing tests.** In `data_layers_test.cpp`:
  - `merge_objects_by_key`: `{"a":1,"b":{"c":2}}` merged with `{"b":{"d":3}}` gives `{"a":1,"b":{"c":2,"d":3}}`.
  - `merge_null_deletes`: `{"a":1,"b":2}` merged with `{"b":null}` gives `{"a":1}`.
  - `merge_records_by_id`: `[{"id":"x","v":1},{"id":"y","v":2}]` merged with `[{"id":"y","v":5}]` gives
    `[{"id":"x","v":1},{"id":"y","v":5}]`.
  - `merge_record_insert_after`: patch `[{"$after":"x","id":"z","v":9}]` gives the order x, z, y. The directive key does
    not appear in the result.
  - `merge_record_remove`: `[{"id":"x","$remove":true}]` removes x.
  - `merge_values_append_remove`: `[1,2]` merged with `{"$append":[3]}` gives `[1,2,3]`, and with `{"$remove":[1]}`
    gives `[2]`. A plain array replaces whole.
  - `layer_order`: base, user and two plugin folders in a temp tree give `layers()` in the order base, shipped,
    plugin:a, plugin:b, user. A disabled plugin is skipped in Play and applied in Preview only when it is the editing
    plugin.
  - `bad_layer_skipped`: an unparsable plugin file appears in `skipped` with the plugin's name, and the user layer still
    applies.
  - `patcher_takes_prefix`: a registered patcher for `"events/"` sees the layer file, and `merge` is not used.
  - Plugins in the test come from a test hook: `data::set_test_plugins({{id, dir, enabled}})`, which replaces
    `pc_lua_data_dirs` in tests.
- [ ] **Step 2: Run the tests.** `ctest --test-dir pc/build -R data_layers`. Expected: FAIL.
- [ ] **Step 3: Implement `data_layers.cpp`.** The rules:
  - Objects merge recursively by key; `null` removes.
  - An array whose elements are all objects with an `id` merges as records. `$before` / `$after` place a new record,
    `$remove: true` deletes one, and a record with an unknown id and no placement appends.
  - A patch object `{"$append":[…]}` / `{"$remove":[…]}` applies to a value array.
  - Any other array replaces whole.
  - Keys starting with `$` never reach the result.
  - Every file read is a whole file. Nothing is cached across `effective()` calls in this task; the cache is YAGNI.
- [ ] **Step 4: Run the tests.** `ctest --test-dir pc/build -R data_layers`. Expected: PASS.
- [ ] **Step 5: Commit.** `D0: generic data layer engine (base, shipped, plugin data, user; merge rules; patcher registry)`.

### Task 3: `rood.data` and RPC `data` (D0)

**Files:**
- Create: `pc/src/lua/lua_api_data.cpp`
- Modify: `pc/src/dev_rpc.c` (method `data`, dispatched like `cutscene` through a weak `pc_data_rpc`)
- Modify: `pc/src/data_layers.cpp` (add `extern "C" int pc_data_rpc(const char* params, char* out, int size);`)
- Create: `pc/tests/data_layer_smoke.py`; register a `Suite("data_layer_smoke", …)` in `pc/tests/run.py`
- Modify: `pc/docs/Extensions.md` (the `rood.data` API)

**Interfaces:**
- Consumes: `data::effective`, `add_dynamic`, `drop_dynamic`, `layers` (Task 2).
- Produces:
  - **Lua:** `rood.data.get(path)` returns a read-only table, or `nil, reason`. `rood.data.base(path)`.
    `rood.data.patch(path, tbl)` calls `add_dynamic(plugin id, path, tbl)`. `rood.data.layers(path)` returns a list
    of `{layer=, state="applied"|"skipped"|"absent", reason=}`. The opener is registered as `open_battle` is, with an
    unload hook calling `drop_dynamic`.
  - **RPC** `data {action: "get"|"base"|"layers"|"list", path, context: "play"|"preview"}`. `list` returns the paths
    under a prefix in the base.

- [ ] **Step 1: Write the failing smoke.**
  1. Make a temp `ROOD_CONTENT` holding `test/sample.json` = `{"a":1}` and a temp `ROOD_USER_DATA` with
     `test/sample.json` = `{"b":2}`.
  2. Launch at `title` with those environment variables.
  3. Assert RPC `data {action:"get", path:"test/sample.json"}` gives `{"a":1,"b":2}`, and `layers` reports base and user
     as applied.
  4. Through the `lua` RPC, run `rood.data.patch("test/sample.json", {c=3})` in the `rood.dev_example` plugin's
     context, and assert `get` now includes `"c":3`.
  5. Reload the plugins and assert `c` is gone.
- [ ] **Step 2: Run it.** `nice -n 15 python3 pc/tests/run.py -j 1 data_layer_smoke`. Expected: FAIL (unknown method
  `data`).
- [ ] **Step 3: Implement.** `lua_api_data.cpp` and `pc_data_rpc`; the `dev_rpc.c` branch.
- [ ] **Step 4: Run it.** `nice -n 15 python3 pc/tests/run.py -j 1 data_layer_smoke`. Expected: PASS.
- [ ] **Step 5: Commit.** `D0: rood.data and RPC data`.

### Task 4: Catalogs onto the content root and engine; delete `ROOD_CATALOG_OVERRIDES` (D0)

Not needed by the event work; it completes D0 as the survey defines it. It can land with Tasks 1–3 or right after them.

**Files:**
- Modify: `pc/src/status_catalog.cpp`
  - The base folder becomes `content::tree() / "catalogs"` (written under `TreeLock`); remove `ROOD_CATALOGS` and the `pc/catalogs/local` default.
  - The override reads become `data::effective("catalogs/<name>.json", Context::Play, …)`. Keep each catalog's
    current validation of the effective document.
  - Remove `ROOD_CATALOG_OVERRIDES`.
- Modify: `pc/tests/status_catalog_smoke.py`, and any other test using `ROOD_CATALOG_OVERRIDES` or `ROOD_CATALOGS`
  (`grep -rn "ROOD_CATALOG" pc/tests pc/tools`): use `ROOD_CONTENT` and `ROOD_USER_DATA/catalogs/`.
- Modify: `pc/docs/ContentCatalogs.md` (the folders, environment variables and the plugin data path
  `data/catalogs/<name>.json`), `.gitignore` if it names `pc/catalogs/local`.

**Interfaces:**
- Consumes: `content::tree`, `content::TreeLock`, `content::Manifest` (catalog sources recorded as `catalogs/<name>.json` entries),
  `data::effective`.
- Produces: no new API; the existing `rood.game.*` catalog queries return the layered values.

- [ ] **Step 1: Change the smoke first.** In `status_catalog_smoke.py`, write the override into
  `$ROOD_USER_DATA/catalogs/status-timings.json` and expect the same results as before. Add one case where the same
  partial file in a temp plugin's `data/catalogs/` applies. Run
  `nice -n 15 python3 pc/tests/run.py -j 1 status_catalog_smoke`. Expected: FAIL (the override is not read).
- [ ] **Step 2: Implement** the `status_catalog.cpp` changes. Every catalog loader in that file is converted.
- [ ] **Step 3: Run the tests.** `nice -n 15 python3 pc/tests/run.py -j 1 status_catalog_smoke material_catalog_test`,
  plus the suites `grep` found. Expected: PASS.
- [ ] **Step 4: Run the D0 gate.** `ctest --test-dir pc/build -R "content_root|data_layers"` and the Windows build
  check. Expected: PASS.
- [ ] **Step 5: Commit.** `D0: catalogs read through the content root and layer engine; ROOD_CATALOG_OVERRIDES removed`.

### Task 5: The opcode catalog as data (E0)

**Files:**
- Create: `pc/tools/event_catalog_import.py` (a one-off converter, kept for re-sync)
- Create: `pc/assets/events/opcodes.json` (committed: no game text)
- Create: `pc/tests/event_catalog_test.py`; register a `Suite("event_catalog", …, binary=None)` in `pc/tests/run.py`
- Modify: `pc/src/cutscene.cpp:1072-1085` (`opcode_name` reads the new file's `handler`)
- Delete: `pc/tools/cutscene_opcodes.py`, `pc/assets/cutscenes/opcodes.json`
- Modify: `pc/docs/Cutscene_Player.md` (file names)

**Interfaces:**
- Produces `pc/assets/events/opcodes.json`:

```json
{"schema": "rood.event-opcodes", "schema_version": 1,
 "source": "VS-NativePort Content/EventOpcodeCatalog.hpp at 4b7495a7e (CC0)",
 "opcodes": [
  {"code": "0x70", "name": "transform_palettes", "length": 8,
   "handler": "vs_battle_script_70_transformColors", "track": "palette", "summary": "…",
   "args": [{"name": "mode", "kind": "enum", "signed": false,
             "segments": [{"offset": 1, "width": 1, "shift": 0, "bits": 4, "value_shift": 0}],
             "unit": "", "role": "…", "values": {"0": "offset_current"}, "names": null, "duration": false}],
   "reserved": [{"offset": 4, "width": 1, "shift": 5, "bits": 3}]}]}
```

- The fields:
  - `kind` is their `EventArgumentKind` without the `k`, in snake case (`script_flag`, `branch_back`, …).
  - `names` is the name-table kind for the resolver (Task 8): `flag` for `script_flag`, `actor`, `zone` (also for
    `destination_zone`), `room`, `item`, `music`, `sound_bank`, `splash`, `effect`, `event` for `event_file`; `null`
    otherwise.
  - `duration` is true for argument names `duration`, `frames`, `steps` and `duration_shift`.
  - `track` comes from a rule table in the converter, by substring of the op name, first match wins:
    - `camera` → camera;
    - `dialog`, `text` → dialogue;
    - `palette`, `tint`, `colou` → palette;
    - `music`, `sound`, `sfx`, `vibration` → sound;
    - `fade`, `screen`, `transition`, `weather`, `geometry`, `framebuffer`, `splash` → screen;
    - `actor`, `walk`, `animation`, `face`, `turn`, `head`, `scale` → actor;
    - `branch`, `jump`, `wait`, `flag`, `thread`, `event`, `return`, `end`, `finish` → flow;
    - else `other`.
  - `handler` is the name in `_opcodeFunctionTable[256]` (`pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c`), with the `pc_event_`
    prefix stripped (as `cutscene_opcodes.py` did). Every opcode with a handler other than `vs_battle_invalidOpcode`
    appears, even with no VS-NativePort spec: then `name` is `raw_0xNN`, `args` is `[]`, `length` comes from
    BATTLE.PRG's table and `track` is `other`.

- [ ] **Step 1: Write the failing test.** In `event_catalog_test.py`:
  - `test_counts`: 215 opcodes have a VS-NativePort name, and their arguments total 522.
  - `test_lengths_match_battle_prg`: every `length` equals `vs_event_opcodeSizes`. Read
    `data/BATTLE/BATTLE.PRG` at `0x800E9C30 - 0x80068800`, as `pc/tools/story_scan.py` does.
  - `test_handlers_exist`: every `handler` occurs in 4A0A8.c's table at its code.
  - `test_corpus_covered`: every opcode in `story_scan.load()`'s EVT and room scripts (191 distinct) has a non-raw
    spec.
  - `test_segments_fit`: every segment lies inside the opcode's length, and no two arguments' bits overlap each other or
    the reserved bits.
- [ ] **Step 2: Run it.** `nice -n 15 python3 pc/tests/run.py -j 1 event_catalog`. Expected: FAIL (no file).
- [ ] **Step 3: Implement the converter.**
  - `python3 pc/tools/event_catalog_import.py --repo <VS-NativePort checkout> --rev 4b7495a7e` reads the header with
    `git -C <repo> show <rev>:Native/Content/include/Content/EventOpcodeCatalog.hpp`.
  - It parses the `Arg(...)` calls, the explicit multi-segment `EventArgumentSpec` initialisers (6 of them), the
    `EventEnumValue` arrays, the `EventReservedBits` arrays and `kOpcodes`.
  - It exits nonzero if the parsed totals are not 215 opcodes and 522 arguments.
  - It writes the file with sorted codes and two-space indent.
- [ ] **Step 4: Generate and move the reader.** Run the converter and commit the output. Switch `cutscene.cpp`'s
  `opcode_name` to `pc/assets/events/opcodes.json` (array `opcodes`, key `handler`; the window's labels are unchanged).
  Delete the old tool and file.
- [ ] **Step 5: Run the tests.** `nice -n 15 python3 pc/tests/run.py -j 1 event_catalog cutscene_sequencer_smoke`.
  Expected: PASS.
- [ ] **Step 6: Commit.** `E0: event opcode catalog as data (from VS-NativePort 4b7495a7e, CC0) with our handlers,
  tracks and name kinds`.

### Task 6: Instruction codec (E1)

**Files:**
- Create: `pc/src/event_codec.h`, `pc/src/event_codec.cpp`
- Create: `pc/tests/event_codec_test.cpp`; CTest `event_codec`
- Modify: `pc/CMakeLists.txt`, `pc/tools/build_boot.py`

**Interfaces:**
- Consumes: `pc/assets/events/opcodes.json` (Task 5).
- Produces (namespace `evt`):
  - `struct Segment { int offset, width, shift, bits, value_shift; };`
  - `struct ArgSpec { std::string name, kind, names; bool is_signed; std::vector<Segment> segments; std::vector<std::pair<int, std::string>> values; bool duration; };`
  - `struct OpSpec { int code; std::string name; int length; std::vector<ArgSpec> args; std::vector<Segment> reserved; std::string track, handler; };`
  - `class Catalog`:
    - `static bool load(const std::string& path, Catalog* out, std::string* error);`
    - `const OpSpec* by_code(int code) const;`
    - `const OpSpec* by_name(std::string_view name) const;`
  - `struct NameFns { std::function<prefab::Json(const std::string& names_kind, long long value)> to_name; std::function<bool(const std::string& names_kind, const prefab::Json& v, long long* out, std::string* error)> to_number; };`
    Task 8 supplies these. Tests pass identity functions (numbers stay numbers).
  - `bool decode_instructions(const Catalog&, const NameFns&, const uint8_t* bytes, size_t size, int block_offset, prefab::Json* out, std::string* error);`
  - `bool encode_instructions(const Catalog&, const NameFns&, const prefab::Json& instructions, std::vector<uint8_t>* out, std::string* error);`
  - `instructions` is an array of `{"id": "i%04x", "op": name, <arg>: value…, "reserved"?: {"<offset>.<shift>": value}}`:
    - `id` is the instruction's offset in its block;
    - `branch` and `branch_back` arguments hold the target instruction's `id`;
    - `enum` arguments hold the value's name, or the number when no name matches;
    - `boolean` arguments hold true/false;
    - arguments with `names` set go through `NameFns::to_name`;
    - `raw_0xNN` ops hold `"bytes": [..]` (all bytes after the opcode).
  - `encode_instructions` lays instructions out in array order, recomputes branch distances from ids (new ids `n<k>`
    allowed), and writes reserved bits from `reserved`.
  - Errors:
    - a branch target that is not an instruction start → `"i%04x: branch to 0x%04x is not an instruction"`;
    - an unknown op → `"<id>: unknown op <name>"`;
    - a value outside its segments → `"<id>.<arg>: <value> does not fit <bits> bits"`;
    - an unknown target id → `"<id>.<arg>: no instruction <target>"`.

- [ ] **Step 1: Write the failing tests** (synthetic bytes, no disc):
  - `roundtrip_simple`: `wait_frames` then `finish_event_ff` (codes and lengths from the catalog) encode back to the same
    bytes;
  - `branch_by_id`: a forward branch over one instruction decodes `"target": "i0006"`; inserting a `wait_frames`
    before the target and encoding grows the distance by the new instruction's length;
  - `reserved_bits_kept`: an `0x70` with bits set at byte 4 bits 5–7 decodes them into `reserved` and encodes them back;
  - `signed_args`: `transform_palettes` red −8 decodes `-8` and encodes `0xF8`;
  - `enum_names`: mode 6 decodes `"grey_base"`;
  - `out_of_range_errors`: `mode: 16` fails with `does not fit 4 bits`;
  - `branch_into_instruction_errors`.
- [ ] **Step 2: Run them.** `ctest --test-dir pc/build -R event_codec`. Expected: FAIL.
- [ ] **Step 3: Implement** `event_codec.cpp`. A value is assembled across its segments as each segment's bits shifted
  by `value_shift`, little-endian within `width` bytes, then sign-extended over the total bits when `is_signed`.
- [ ] **Step 4: Run them.** `ctest --test-dir pc/build -R event_codec`. Expected: PASS.
- [ ] **Step 5: Commit.** `E1: catalog-driven event instruction codec`.

### Task 7: Block codec: header, lossless dialogue markup, frame styles, vibrations, layout (E1)

**Files:**
- Create: `pc/src/event_text.h`, `pc/src/event_text.cpp`
- Modify: `pc/src/event_codec.h`, `pc/src/event_codec.cpp`
- Modify: `pc/tests/event_codec_test.cpp`

**Interfaces:**
- Consumes: Task 6.
- Produces:
  - `std::string evt::text_to_markup(const uint8_t* s, size_t max, size_t* used);` and
    `bool evt::markup_to_text(std::string_view markup, std::vector<uint8_t>* out, std::string* error);`
    - The grammar is ported from VS-NativePort's `GameTextCodec` (CC0, at 4b7495a7e): printable characters,
      `{glyph:XX}`, `{code:XX}` / `{code:XX,YY}`, and their named controls (`{confirm}`, `{spacing:N}`, newline as
      `\n`).
    - It must be lossless for every byte sequence ending in the terminator `0xE7`.
    - `{glyph:XX}` is for values below 0xE5 only; `{code:XX}` for 0xE5..0xEB except 0xE7; `{code:XX,YY}` exactly
      from 0xEC. Hex is exactly two digits.
    - The exception to "the text ends at 0xE7", as the game's printers do it: a control from 0xEC takes the next
      byte as its parameter whatever it is, so an 0xE7 right after one is a parameter and the text runs to the next
      0xE7. A line with no terminator before the next line or table (a parameter past the end included) is refused.
  - `enum class DocKind { Evt, RoomEntry, Door, Subroutine };`
  - `bool evt::import_block(const Catalog&, const NameFns&, DocKind, const std::string& id, const std::string& source, const uint8_t* bytes, size_t size, prefab::Json* doc, std::string* error);`
  - `bool evt::compile_block(const Catalog&, const NameFns&, const prefab::Json& doc, size_t capacity, std::vector<uint8_t>* out, std::string* error);`
    The output is padded to `layout.size`. It fails `"<id>: <n> bytes, the buffer holds <capacity>"` when larger.
  - The document shape:

```json
{"schema": "rood.event-script", "schema_version": 1, "id": "evt-0041", "kind": "evt",
 "source": "EVENT/0041.EVT", "source_sha256": "…",
 "header": {"reserved": "0000000000000000"},
 "script": {"instructions": [], "text": [{"id": "line-0", "markup": "…"}],
            "frame_styles": {"9": {"base_vertices": 0, "vertices": [], "faces": [], "parts": []}},
            "vibrations": {"0": {"small_motor": {"steps": [], "end_level": 0}, "large_motor": {"steps": [], "end_level": 0}}}},
 "layout": {"size": 6144, "gaps": {"after_instructions": "", "after_text": "", "after_frame_styles": "", "after_vibrations": ""}}}
```

  - Notes on the shape:
    - The header keeps only its 8 reserved bytes; the used size and the three table offsets are recomputed.
    - `kind: "subroutine"` has no `header`, `text`, `frame_styles` or `vibrations`.
    - An argument of kind `text` (`show_dialog_text.text`) holds a line id from `script.text` (`"line-3"`), never an
      index: reordering the lines keeps every instruction showing the same line. The compiler writes the id's
      index; an unknown or repeated id is refused.
    - `gaps` holds hex of non-zero bytes only. A gap of zeros is recorded as its length:
      `{"zeros": n}`.
    - The dialogue table, frame-style and vibration binary layouts follow VS-NativePort's `EventScript.cpp` decoder at
      4b7495a7e (CC0; port it).

- [ ] **Step 1: Write the failing tests.**
  - `markup_lossless`: for each byte value b in 0..0xEB except 0xE7, `[b, 0xE7]` → markup → bytes is identical. Also
    every pair `[0xEC..0xFF, x, 0xE7]` for x in 0..255, a control whose parameter is the last byte (refused as
    unterminated), and the encoder's refusals of misplaced `glyph:` / `code:` values and loose hex.
  - `block_roundtrip_synthetic`: a hand-built 6,144-byte EVT (header, three instructions, two lines, one frame style,
    one vibration pattern, zero padding) imports and compiles to identical bytes.
  - `block_nonzero_gap_kept`: a non-zero byte between text and frame styles survives.
  - `capacity_refused`: `compile_block` with capacity smaller than the content fails with the message above.
- [ ] **Step 2: Run them.** `ctest --test-dir pc/build -R event_codec`. Expected: FAIL.
- [ ] **Step 3: Implement** `event_text.cpp` and the block functions.
- [ ] **Step 4: Run them.** `ctest --test-dir pc/build -R event_codec`. Expected: PASS.
- [ ] **Step 5: Commit.** `E1: event block codec with lossless dialogue markup (markup grammar and table layouts from
  VS-NativePort 4b7495a7e, CC0)`.

### Task 8: Name resolver with numeric fallbacks (E1; the seed of survey D4)

**Files:**
- Create: `pc/src/data_names.h`, `pc/src/data_names.cpp`
- Create: `pc/assets/names/vs/flag.json` (seed: `{"schema": "rood.names", "schema_version": 1, "kind": "flag",
  "names": {"story-step": 130}}`). The full committed tables, seeded from VS-NativePort's ids, are N1, which follows
  this plan and is unblocked; the resolver reads whatever tables exist.
- Create: `pc/tests/data_names_test.cpp`; CTest `data_names`
- Modify: `pc/CMakeLists.txt`, `pc/tools/build_boot.py`

**Interfaces:**
- Consumes: `data::layers()` (Task 2), to find plugins' `data/names/<kind>.json`.
- Produces (namespace `names`):
  - `class Resolver`:
    - `bool load(std::string* error);` reads `pc/assets/names/vs/*.json`, then each enabled plugin's
      `data/names/*.json` (namespace = plugin id). In this plan a plugin's table maps its names to numbers it states; fresh numbers from the
      registry are survey D4. A resolved number wider than the argument's operand bits is refused by the codec's
      encode (Task 6, `does not fit <bits> bits`), naming the instruction and argument.
    - `bool to_number(const std::string& kind, const std::string& name, const std::string& writer_ns, long long* out, std::string* error) const;`
    - `std::string to_name(const std::string& kind, long long value) const;`
  - `evt::NameFns make_name_fns(const Resolver&);`
  - Full names are `<ns>/<kind>.<name>`. Short names (`flag.story-step`) resolve in `writer_ns`, then `vs`, then a
    unique match across namespaces; otherwise the error names the candidates. A `<name>` starting with a digit is a
    fallback:
    - `flag.0x82`, `item.26`;
    - `room.9-5` (zone-room);
    - `actor.model-0x83` (value `0x0083`), `actor.slot-2` (value `0x1002`), `actor.0x2003` (raw).
  - `to_name` returns the table name if one exists, else the fallback, always with the `vs/` prefix. Actors: top nibble
    0 → `model-`, 1 → `slot-`, else raw.

- [ ] **Step 1: Write the failing tests.**
  - `seed_name`: `to_number("flag", "vs/flag.story-step")` is 130, and `to_name("flag", 130)` is
    `"vs/flag.story-step"`.
  - `fallbacks_roundtrip`: for every flag 0..1023, item 0..511, actor 0..0xFFFF, zone 0..255 and room (zone, room)
    pair, `to_number(to_name(v)) == v`.
  - `short_name_order`: with the plugin `a.b` declaring `flag.story-step` = 130 too, from writer `a.b` the short name
    resolves to `a.b`'s, and from writer `c.d` to `vs`'s.
  - `unknown_name_errors`: `vs/flag.storystep` fails with `no flag named vs/flag.storystep`.
  - `kind_mismatch_errors`: `vs/item.0x1a` given for a flag argument fails.
- [ ] **Step 2: Run them.** `ctest --test-dir pc/build -R data_names`. Expected: FAIL.
- [ ] **Step 3: Implement** `data_names.cpp`.
- [ ] **Step 4: Run them.** `ctest --test-dir pc/build -R data_names`. Expected: PASS.
- [ ] **Step 5: Commit.** `E1: name resolver (vs/<kind>.<name>, plugin namespaces, numeric fallbacks) with a seed table`.

### Task 9: Import into the content root with the round-trip gate (E1)

**Files:**
- Create: `pc/src/event_import.h`, `pc/src/event_import.cpp`
- Create: `pc/assets/schemas/events/event-script.schema.json` (adapted from VS-NativePort's
  `event-script.schema.json`: our envelope from Task 7, instruction ids, no labels)
- Modify: `pc/src/import_data.c` (call `pc_events_import_startup()` after `pc_status_catalog_load()`)
- Modify: `pc/src/boot_runtime.c` (`--events-import` flag near the other argv flags at line ~1165)
- Modify: `pc/src/asset_catalog.h` / `.c` (add `const char* pc_asset_path_by_lba(unsigned lba);` if absent, for the
  zone files' MPD lists)
- Create: `pc/tests/event_roundtrip_test.py`; register `Suite("event_roundtrip", …)` in `pc/tests/run.py`

**Interfaces:**
- Consumes: Tasks 1, 6, 7, 8.
- Produces:
  - `struct evt::ImportReport { int published = 0, unchanged = 0, failed = 0; std::vector<std::string> failures; };`
  - `evt::ImportReport evt::import_all(bool force);` holds `content::TreeLock` and writes `content::tree()/events/<id>.json` and the manifest entries
    `events/<id>.json`, with codec string `"rood-event-codec <N>; catalog <hash>; names <hash>"` (N is
    `kCodecVersion`, bumped on any change to event_codec or event_text output; 2 since lines are addressed by id).
    A document is published only when
    `compile_block(import_block(bytes)) == bytes`. A failure line reads
    `"<id>: compiled bytes differ at 0x%04x (%02x, disc %02x)"`. It does not stop the other documents.
  - `extern "C" void pc_events_import_startup(void);` imports when any expected entry is not `current()`, and prints one
    line `rood: events: <published> published, <unchanged> unchanged, <failed> failed`.
  - `--events-import` runs `import_all(true)`, prints the same line and the failures, and exits 0 only when
    `failed == 0`.
  - The documents:
    - `evt-NNNN` for each `EVENT/NNNN.EVT` whose bytes 16..63 are not all zero, 6,144 bytes each;
    - `room-ZZZ-RR` for each zone file `MAP/ZONEzzz.ZND`'s rooms (MPD list at the header offsets; LBA → path) whose
      MPD header has a script section (offset at +16, length at +20);
    - `door-ZZZ-RR-N` for each door script, where the door section (offset at +24, length at +28) is an `int16` offset
      table. A script's span is from its offset to the next larger offset or the section end;
    - `subroutine`: 132 bytes at `BATTLE/BATTLE.PRG` file offset `0x8135C`.
  - Zones and EVTs of the developers' test rooms are included.

- [ ] **Step 1: Write the failing suite.** In `event_roundtrip_test.py`, run `<binary> --events-import` with a temp
  `ROOD_CONTENT` and assert:
  - exit 0 and `failed` = 0;
  - the published count equals the number of documents the test counts from the disc itself, with the same rules in
    Python (`story_scan.load` plus the debug zones and EVTs);
  - at least 93 `evt-`, 386 `room-` and 250 `door-` documents, and one `subroutine`;
  - every document validates against `event-script.schema.json` (a minimal validator in the test for `required`,
    `type`, `enum` and `pattern`: jsonschema is not installed);
  - `test_stale_manifest_reimports`: edit one manifest entry's sha256, start the game to `title` with the same
    `ROOD_CONTENT`, and assert the log line shows `1 published` and the entry is current again.
- [ ] **Step 2: Run it.** `nice -n 15 python3 pc/tests/run.py -j 1 event_roundtrip`. Expected: FAIL (unknown flag).
- [ ] **Step 3: Implement** `event_import.cpp`, the schema, the startup call and the flag.
- [ ] **Step 4: Run it until it passes.** `nice -n 15 python3 pc/tests/run.py -j 1 event_roundtrip`. Expected: PASS
  with 0 failed. A script that fails the round trip is a codec bug to fix in Task 6 or 7, never an exclusion.
- [ ] **Step 5: Commit.** `E1: event scripts imported into the content tree's events/, byte-for-byte round trip gate,
  --events-import`.

### Task 10: The load seam: every script runs from its document (E2)

**Files:**
- Create: `pc/src/event_scripts.cpp`, `pc/src/event_scripts.h`
- Modify: `pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c` (declare `int pc_event_install(int source, int file, u_char* buffer, unsigned capacity);`
  next to `pc_event_setBase`; as built also `pc_event_script`, `pc_event_door_section`, `pc_events_install_subroutine`)
- Modify: `game/battle/vs_event_updateEventPlayback.zig`:
  - source 1 before line 31's `vs_event_initializeEventScriptData`;
  - source 2 before line 37;
  - state 3 before line 56, after the chained `memcpy`.
  As built: source 1 is not compiled again here (the room load installed it); sources 0 and 2 hand the interpreter
  `pc_event_script`'s answer; phase 2 reinstalls the subroutine.
- Modify: `game/battle/load_mpd_cleared_script_door_sections.zig` (the room load's copy of the entry script becomes an
  install, so the buffer holds the same bytes at the same frames as before; refused: `_mpdScriptSection` 0, no entry
  script; the door section's length goes to `pc_event_door_section`; with `vs_event_roomChangeState` 1, which installs
  no entry script, `_mpdScriptSection` is cleared so no earlier room's script can start)
- Modify: `pc/src/import_data.c` (after the regions are filled: install the subroutine)
- Modify: `pc/src/dev_state.c` (`pc_event_loaded_room`: `_zoneContext`'s zone and room, which the room load sets before
  it copies the scripts), `pc/src/rood_studio_host.c` (its no-room answer)
- Create: `pc/tests/event_seam_smoke.py`; register `Suite("event_seam_smoke", …)` in `pc/tests/run.py`

**Interfaces:**
- Consumes: Tasks 2, 6–9.
- Produces:
  - `pc_event_install(source, file, buffer, capacity)` returns 1 when installed. Its arguments:
    - `source`: 0 EVT, 1 room entry, 2 door;
    - `file`: the EVT number for 0 (`_evtFile`, which `vs_event_commandLoadNextEvent` sets for chains too), the door
      index for 2, unused for 1 (the host reads the current zone and room as `dev_state.c`'s `current_room` does);
    - `capacity`: 0x1800 for sources 0 and 1; unused for 2. As built: `buffer` for a door is the room's door section;
      the door's offset comes from its table and must lie inside the section, whose length the room load records
      (`pc_event_door_section`). The door's place is its base document's `layout.size`, the span the import measured,
      refused when it runs past the section after the offset. A layer cannot widen it.

    It builds the document's effective form through `data::effective("events/<id>.json", ctx, …)` (ctx `Play` until
    Task 11 adds the window's context), then `compile_block`, and copies the bytes into `buffer`.
  - On a refusal it writes nothing and returns 0. Refusals: base missing, compile error, oversize. It logs
    `rood: event <id> refused: <reason>`. There is no raw disc fallback. As built, the event then ends through the
    normal path: `pc_event_script` hands the interpreter a script that is only `finish_event`, so the field camera
    is restored (a refused chain too), the completion mask is awaited and the actors are released. A refused chain
    also lets go of what its parent held for it, as the chain's own ending would: the player's group flags back to
    0x47 (equipment bits kept, attached) and the HUD shown.
  - `int pc_events_install_subroutine(int at_start);` (as built) compiles `subroutine` and writes its 132 bytes to
    `&vs_event_specialSubroutineScript`, at startup and at each event's start (plugin and user layers apply). A layer
    that breaks it is dropped with a log line and the base alone compiles; only a base that does not compile to 132
    bytes fails startup (later, the installed bytes stay).
    Checked: the symbol lies in BATTLE.PRG's overlay data section (`rood_ovl_battle_battle_prg_data`, writable), which
    an import region fills from the disc; the install runs after that and before `pc_overlay_modules_init` takes the
    overlay's initial statics, so every reload of BATTLE.PRG restores the compiled bytes.
  - The EVT file's disc read stays (its timing is the game's, and the digests must not move), and the compiled bytes
    replace what it read; the chained buffer's copy into the script buffer is gone.
  - `extern "C" unsigned long long pc_event_last_digest(int source);` returns the sha256's first 8 bytes of the last
    install, for tests and E4's take digests.

- [ ] **Step 1: Write the failing smoke.** In `event_seam_smoke.py`:
  - `identity`: play the story scenes `room-001-00-s000`, `evt-0041`, `room-009-05-s002` and `door-025-04-0-s077`
    (entry, EVT, entry, door) through RPC `cutscene start`. Assert per-vsync state digests over 600 frames equal those
    recorded by the same script on main's binary (the test records them with `--record` into `pc/build/event_seam/`
    and compares on later runs).
    As built: each scene from a fresh game at the title, stepped one vsync at a time. The digests are every
    save-state range plus VRAM, a word that is exactly a function's or a static's address hashed as the symbol's name
    (the seam moves the game's code), the host statics that point into host data left out (as finally built: only game functions are named). Only the two entry
    scenes are compared by state: the viewer reaches a trigger (door) scene and a chain scene by playing the room's
    script before it unpaced, which stops on a different frame each run even on main's binary. The door scene is
    compared by its events and the script places its take visits; `evt-0041` is not an identity scene (a parent's
    take stops before its chain), and the refusal lane loads it.
  - `refused_on_corrupt_base`: write a broken `events/evt-0041.json` into a temp `ROOD_CONTENT`. Starting `evt-0041`
    logs `event evt-0041 refused` and no thread runs (RPC `cutscene` status, `event.running` false).
    As built, also: the event ends, the event camera is back at the field camera's place, and the player moves;
    `door_refused` does the same for a base door document whose `layout.size` runs past the door section;
    `layer_shows` edits one line of room-009-05 through a user layer and checks that the entry script's compiled
    digest (RPC `cutscene` `event.digests`, from `pc_event_last_digest`) changes; `chain_runs` checks that EVT 41,
    reached through its parent's chain, runs from its document.
  - `oversize_refused`: a user-layer merge that appends 7,000 bytes of text to `room-009-05` logs
    `bytes, the buffer holds 6144`.
- [ ] **Step 2: Record and fail.**
  - Record the baseline on the main checkout's binary:
    `nice -n 15 python3 pc/tests/event_seam_smoke.py --record --binary <main checkout>/pc/build/boot64/rood_host`.
  - Then run `nice -n 15 python3 pc/tests/run.py -j 1 event_seam_smoke`. Expected: FAIL (the refusals are not
    implemented).
- [ ] **Step 3: Implement** `event_scripts.cpp`, the Zig calls and the subroutine install.
- [ ] **Step 4: Run the E2 gate.**
  `nice -n 15 python3 pc/tests/run.py -j 1 event_seam_smoke cutscene_viewer_smoke cutscene_player_smoke classic_parity golden_frames`.
  Expected: PASS, with digests identical.
- [ ] **Step 5: Commit.** `E2: every event script runs from its compiled document (EVT, chains, room entry, doors,
  subroutine); refusal instead of fallback`.

### Task 11: The event patcher on D0's engine (E3)

**Files:**
- Create: `pc/src/event_patch.cpp`, `pc/src/event_patch.h`
- Create: `pc/assets/schemas/events/event-patch.schema.json`
- Create: `pc/tests/event_patch_test.cpp` (CTest `event_patch`); `pc/tests/event_patch_smoke.py` (`Suite`)
- Modify: `pc/src/event_scripts.cpp` (register the patcher at startup; use `Context::Preview` while a Cutscene window
  take runs; set the editing plugin from RPC)
- Modify: `pc/src/lua/lua_api_data.cpp` (add `rood.event.on_load` and `rood.event.compile`), `pc/src/cutscene.cpp`
  (record `pc_event_last_digest` per script start in the take; a replay compares it)
- Modify: `pc/docs/Extensions.md`, `pc/docs/Cutscene_Player.md`

**Interfaces:**
- Consumes: `data::register_patcher`, `Context`, `set_editing_plugin` (Task 2); `pc_event_install` and
  `pc_event_last_digest` (Task 10).
- Produces:
  - `bool evt::apply_patch(prefab::Json& doc, const prefab::Json& patch, data::Context ctx, std::string* error);`
    registered for prefix `"events/"`. The patch is `{"schema": "rood.event-patch", "schema_version": 1, "target":
    "events/<id>", "base_sha256", "apply": "play"|"preview", "edits": [...]}`.
    - Edits are applied in order:
      - `{"set": path, "value": v}`;
      - `{"remove": path}`;
      - `{"insert": array_path, "after"|"before": id, "value": v}`.
    - A path is a JSON pointer whose segments may be `@<id>`, selecting the array element with that `id`.
    - It returns false (the layer is skipped) when:
      - `base_sha256` ≠ the document's `source_sha256` → `"base changed"`;
      - `apply` is `"preview"` and `ctx` is `Play` → `"preview only"`;
      - a path does not resolve → `"<path>: no such element"`;
      - an inserted id already exists → `"<id> exists"`.
    - The edits are applied all-or-nothing per file (on a copy).
  - RPC `cutscene {action: "edit_plugin", id}` calls `data::set_editing_plugin`, so the editor (E5) can say which
    plugin it edits.
  - Lua:
    - `rood.event.on_load(fn)`: `fn(doc_id)` before each install;
    - `rood.event.compile(doc_id)` returns `{size=, digest=}` or `nil, reason` (for the "Play" context).

- [ ] **Step 1: Write the failing unit tests** in `event_patch_test.cpp`:
  - `set_by_id`: setting `/script/instructions/@i0010/frames` to 40 changes only that value;
  - `insert_after_and_branch`: inserting `wait_frames` after the instruction before a branch target, then
    `compile_block`, gives branch distances that include the new length;
  - `remove_by_id`;
  - `text_by_line`: `/script/text/@line-0/markup`;
  - `patch_base_mismatch_refused`;
  - `preview_only_in_preview`;
  - `all_or_nothing`: a file whose third edit fails leaves the document unchanged.
- [ ] **Step 2: Run them.** `ctest --test-dir pc/build -R event_patch`. Expected: FAIL.
- [ ] **Step 3: Implement** `event_patch.cpp` and register it.
- [ ] **Step 4: Run them.** `ctest --test-dir pc/build -R event_patch`. Expected: PASS.
- [ ] **Step 5: Write the failing smoke** in `event_patch_smoke.py`, with a temp plugin `test.scenes` in a temp
  `ROOD_PLUGINS` folder:
  - `play_patch_retimes`: `data/events/evt-0041.json` doubles the first `wait_frames` (`apply: "play"`). The scene's
    first dialogue box opens later by exactly that many frames than in the unpatched run (RPC `cutscene` `take_event`).
  - `preview_and_disabled_layers`:
    - With `apply: "preview"`, ordinary play (the event started through the story boot, not a take) runs unpatched, and
      a Cutscene window take runs patched.
    - With the plugin disabled, the take runs unpatched, unless `cutscene {action: "edit_plugin", id: "test.scenes"}`
      was sent.
  - `unedited_identical`: `room-009-05-s002`'s digests equal the Task 10 baseline with the plugin present.
  - `replay_exact`: a patched take seeks back to frame 0 and replays to its head with identical per-vsync digests.
    Then changing the patch file and replaying reports a divergence naming `evt-0041`.
- [ ] **Step 6: Run the smoke.** `nice -n 15 python3 pc/tests/run.py -j 1 event_patch_smoke`. Expected: FAIL, then
  implement the take digest record and comparison in `cutscene.cpp`.
- [ ] **Step 7: Run the E3 gate.**
  `nice -n 15 python3 pc/tests/run.py -j 1 event_patch_smoke event_seam_smoke cutscene_player_smoke` and
  `ctest --test-dir pc/build -R "event_|data_"`, plus the Windows build check. Expected: PASS.
- [ ] **Step 8: Commit.** `E3: rood.event-patch registered on the data layer engine (id-addressed edits, base pinning,
  play/preview), take digests per compiled script`.

## After this plan

- E4 (trace, `on_instruction` hooks, live revisions) and E5 (the timeline, Save into plugin X, Use in play) are planned
  next, from the design's D6, D7 and D9.
- N1 (the committed name tables, seeded from VS-NativePort's ids, no dialogue text) is unblocked and can start once
  Task 8 lands.
- Plugin-added content beyond the original tables is allowed (T12: heap capacity lifted by default, the original size
  kept as a test profile); the registry that hands out fresh numbers, and widening the state flags and item records,
  are survey D4. Until E-VM, a number must fit its script operand.
- Survey D1 is this plan's E-phases; D3 (`rood.presence`) follows E7.
