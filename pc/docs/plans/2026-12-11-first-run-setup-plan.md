# First-run Setup Screen Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A player with only the built game and their own disc image reaches the title screen through an in-game setup screen. No terminal, Python or flags are needed.

**Architecture:**
- **Disc work, no UI:** checking and unpacking the disc are C, in `pc/src/setup_disc.c`. They are exposed both as a command-line mode (JSON lines, for tests and developers) and to the UI.
- **When setup runs:** `main()` in `boot_runtime.c` runs a pre-boot setup app when no verified tree or usable image exists. This is the same takeover point the studio app uses, before the first asset read. It then continues into the normal boot.
- **Reading the tree:** the asset catalog reads the verified tree by default.

**Tech Stack:** C23 and C++ (the modern UI's ImGui draw code), SDL3 (`SDL_ShowOpenFileDialog`), the existing RPC (`dev_rpc.c`), and Python tests under `pc/tests/` run by `pc/tests/run.py`.

**Spec:** [2026-12-11-first-run-setup-design.md](2026-12-11-first-run-setup-design.md)

## Global Constraints

- No new dependencies. SHA-256 is the in-tree `pc/src/lua/sha256.h`.
- Write nothing outside the data root (the game's folder, or the user's folder (`content::user_dir()`) when the game's folder can't be written) and the existing `settings.cfg`. Never read or write saves (`pc/save`, `pc/user`).
- Never commit game bytes, game text, or images of the game. Digests and sizes are allowed, as `pc/names/import_files.tsv` already does.
- Flags and environment variables keep precedence: `ROOD_ASSETS` and `ROOD_DISC` behave exactly as today when set.
- The modern UI's look: the dark panel, serif titles, spaced capitals, the red selection bar, controller glyphs. It must not look like stock ImGui.
- Every failure is one plain sentence that says what to do. Never a hash, errno or exception text.
- Step 4 (Previews) is hidden until the previews recorder lands.
- Step 3's Original, Enhanced and Custom (added 2026-12-31, GitHub issue 66) write only keys the Options page writes. The one new key is `setup_image`. The sets live in data.
- Gameplay changes (`qol_fast_travel`, `qol_skip_charging`) are offered only under Custom, and Enhanced writes them as off. No option about motion or frame interpolation anywhere.
- Tunables (step texts, layout sizes) live in data or the theme, not as constants, following the modern menus' pattern.
- The Windows cross-build must link at every landing.

## Review Focus

1. A path with spaces or non-ASCII characters (Windows user folders): checking and unpacking work, and the path shows unmangled. Tested in Task 2 and Task 4.
2. A `.cue` file chosen instead of the `.bin`: the `.bin` its `FILE` line names is used. Tested in Task 2.
3. The disk fills mid-unpack: a sentence with the space needed, no marker, and no complete-looking partial file. Tested in Task 2 (with a size cap env for the test).
4. The game folder is read-only: the tree goes to the per-user folder and the game reads it from there. Tested in Task 3.
5. The window is closed or the game is killed mid-unpack: the next start reopens setup and the unpack resumes. Tested in Task 2 (kill test) and Task 4.

---

### Task 1: Every asset's digest, in the build

**Files:**
- Create: `pc/tools/asset_digests.py` (writes the table from an extracted tree or the image; developer-only)
- Create: `pc/names/asset_digests.tsv` (`# path	bytes	SHA-256`; one row per catalog asset of kind `F` or `X`; for `X` the digest is of the tree form, 2336-byte sectors)
- Modify: `pc/tools/asset_ids.py` (`table_source()` also emits `pc_asset_digests[]`)
- Test: `pc/tests/asset_digests_test.py`

**Interfaces:**
- Produces: `extern const char* const pc_asset_digests[];` (64 lowercase hex characters, or NULL for kinds with no tree form), at the same index as `pc_assets[]`, in the generated `asset_catalog_table.c`.

- [ ] **Step 1: Write the failing test** `asset_digests_test.py`. It checks four things:
  - every catalog row of kind `F` or `X` has a 64-hex digest in the build's `asset_catalog_table.c`;
  - the row count equals the `F`+`X` rows of `disc_files.tsv`;
  - the 90 digests of `import_files.tsv` equal the same paths' digests here;
  - when `data/` exists, 20 sampled files' `hashlib.sha256` equals the table.
- [ ] **Step 2: Run it** with `python3 pc/tests/asset_digests_test.py`. Expected: FAIL, no `pc_asset_digests`.
- [ ] **Step 3: Write `asset_digests.py`** (`--image` or `--tree`; streams are hashed as raw sector bytes 16..2352 of each sector). Generate the TSV from the owner's image, and emit the array from `asset_ids.py`.
- [ ] **Step 4: Build and rerun.** Run `python3 pc/tools/build_boot.py --arch 64 --battle`, then the test. Expected: PASS.
- [ ] **Step 5: Commit** the tool, TSV, generator and test, and add the test to `run.py` and an `affected.toml` rule for `asset_ids.py` / `asset_digests.tsv`.

### Task 2: Check and unpack in C, with a command-line mode

**Files:**
- Modify: `pc/src/lua/sha256.h`, `sha256.cpp` (the functions C calls: begin, add, end)
- Create: `pc/src/setup_disc.c`, `pc/src/setup_disc.h`
- Modify: `pc/src/boot_runtime.c` (`--setup check|unpack` arguments run before the window opens and exit with the result code)
- Modify: `pc/tools/extract_disc.py` (also writes `X` assets as 2336-byte sectors, so both unpackers make the same tree; update its stale "XA streams stay on the image" comment)
- Test: `pc/tests/setup_disc_smoke.py`

**Interfaces:**
- Consumes: `pc_assets[]`, `pc_asset_count`, `pc_asset_digests[]` (Task 1).
- Produces (in `setup_disc.h`):
  - `enum pc_setup_result { PC_SETUP_OK, PC_SETUP_NO_FILE, PC_SETUP_ISO, PC_SETUP_NOT_RAW, PC_SETUP_WRONG_RELEASE, PC_SETUP_STARTUP_MISMATCH, PC_SETUP_BAD_FILE, PC_SETUP_NO_SPACE, PC_SETUP_WRITE_FAILED, PC_SETUP_CANCELLED };`
  - `struct pc_setup_report { enum pc_setup_result result; char serial[16]; int mismatched; char path[256]; unsigned long long bytes_needed; };`
  - `enum pc_setup_result pc_setup_check(const char* image, struct pc_setup_report* out);` (accepts a `.cue`; checks the sector size, the `SYSTEM.CNF` serial, the 90 start-up files, and that the image reaches the last file)
  - `typedef void (*pc_setup_progress)(void* user, unsigned long long done, unsigned long long total, const char* path);`
  - `enum pc_setup_result pc_setup_unpack(const char* image, const char* root, pc_setup_progress progress, void* user, const volatile int* cancel, struct pc_setup_report* out);`
    - writes `<root>/data/<path>`, each file to `<path>.part` and renamed only after its digest matches;
    - skips files already present with the right size and digest, so an interrupted unpack resumes;
    - writes `<root>/data/.unpacked` (`catalog=<SHA-256 of the build's paths, sizes and digests>\nfiles=<n>\n`) last, and removes it first.
  - `const char* pc_setup_message(const struct pc_setup_report* r);` (the sentence the screen and the command line both show)
  - Command line: `rood --setup check <image>` and `rood --setup unpack <image> <root>`. Each prints JSON lines (`{"progress":done,"total":n,"path":...}` then `{"result":"OK"|...,"message":...}`) and exits 0 only on OK.

- [ ] **Step 1: Write the failing test** `setup_disc_smoke.py` (each case in a temp dir; the image comes from `ROOD_DISC` or `disks/SLUS-01040.bin`, and the test skips if there is none):
  - `check` on the real image → OK; on a symlink path with spaces and `é` → OK.
  - `check` on a `.cue` naming the image → OK.
  - A 2048-byte-sector file → ISO, and the message contains "BIN/CUE".
  - A copy of the image with `SYSTEM.CNF`'s serial bytes changed to `SLES_027.54` → WRONG_RELEASE, and the message names "SLES-02754" and "SLUS-01040".
  - A copy with one byte flipped in `BATTLE/BATTLE.PRG` → STARTUP_MISMATCH, `mismatched == 1`.
  - `unpack` → OK. The tree is byte-identical to `extract_disc.py --out <tmp2>` (after Task 2's stream change), `.unpacked` exists, and no `.part` files remain.
  - A copy with a byte flipped in a late, non-start-up file → BAD_FILE naming that path, and no `.unpacked`.
  - `ROOD_SETUP_SPACE_CAP=50000000` (a test cap on bytes written) → NO_SPACE with `bytes_needed > 0`, and no `.unpacked`.
  - Kill the process after the first 30 progress lines, then rerun → OK, and progress starts above 0.
- [ ] **Step 2: Run it** under the test lock (`flock ... python3 pc/tests/run.py --save ... setup_disc_smoke`). Expected: FAIL, unknown `--setup`.
- [ ] **Step 3: Give `sha256.h` its C functions.** Test it with the three FIPS vectors in the smoke test through `rood --setup sha256-selftest`.
- [ ] **Step 4: Implement `setup_disc.c`, the command-line mode, and `extract_disc.py`'s stream output.**
- [ ] **Step 5: Run the smoke test and `asset_catalog_test`.** Expected: PASS.
- [ ] **Step 6: Commit**, registering the test in `run.py` and `affected.toml`.

### Task 3: The verified tree is the default source, in a writable data root

**Files:**
- Modify: `pc/src/asset_catalog.c` (`source()`, the tree path, a reset)
- Modify: `pc/src/asset_catalog.h`
- Create: `pc/src/data_root.cpp`, `pc/src/data_root.h`
- Modify: `pc/src/content_root.cpp`, `content_root.h` (`user_dir()`, the parent of the generated content's root)
- Test: `pc/tests/asset_source_smoke.py`

**Interfaces:**
- Produces:
  - `const char* pc_data_root(void);` resolves, in order:
    1. `ROOD_DATA_ROOT` if set;
    2. the working directory, when `ROOD_ASSETS` is set (a developer's `data/`, as before);
    3. the first with a marked tree: the game's folder (the working directory when `pc/assets` is there, else the executable's), the executable's folder, the user's folder;
    4. without one: the game's folder when a file can be made in it, else the user's folder.
  - `int pc_asset_tree_verified(void);` (`<root>/data/.unpacked` present)
  - `void pc_asset_source_reset(void);` (forget the cached source; setup calls it after unpacking)
  - `source()` becomes: `ROOD_ASSETS` when set, as today; else FROM_DISC when `ROOD_DISC` names an image that opens; else FROM_FILES when `pc_asset_tree_verified()`; else FROM_DISC.
  - Tree reads use `<pc_data_root()>/data/<path>`.
  - The missing-image message names `--setup unpack`. Task 4 changes it to: "or start rood-boi without arguments to set it up".

- [ ] **Step 1: Write the failing test** `asset_source_smoke.py`, using `ui_menus_smoke`'s boot and the `[disc]` read log:
  - With `ROOD_DATA_ROOT` set to a tree with `.unpacked` and `ROOD_DISC` set to a missing file, the game reaches the title.
  - Without `.unpacked`, the same run exits and names the image.
  - `ROOD_ASSETS=check` still compares against the image.
  - With an executable folder made read-only in a temp copy, `pc_data_root` is the user's folder, printed by `rood --setup where`.
- [ ] **Step 2: Run it.** Expected: FAIL.
- [ ] **Step 3: Implement.** Expected after: PASS. Also rerun `stream_smoke`, `room_browser_smoke` and `asset_catalog_test`, both unset and with `ROOD_ASSETS=files`.
- [ ] **Step 4: Commit.**

### Task 4: The setup screen (steps 1–3), before boot

**Files:**
- Create: `pc/src/ui/ui_setup.cpp`, `pc/src/ui/ui_setup.h` (the screen, drawn with the modern UI's helpers in `ui_draw.cpp`: `text`, `fit`, `measure`, `glyph`, `focus_band`)
- Create: `pc/assets/ui/setup.json` (step titles, texts and layout sizes, the Original and Enhanced sets, the Custom pages and the preselected choice, as data; beside `theme.json`, in the tree `windows_dist.py` ships)
- Modify: `pc/src/project_settings.cpp` (the key `setup_image`; a settings file when `ROOD_SETTINGS` is unset and the game was started by a player, since without one nothing the screen sets is saved)
- Modify: `pc/src/boot_runtime.c` (`game_start()`, which runs on the game's thread while the main thread keeps the window: after `pc_lua_init()` and before `pc_asset_find("SLUS_010.40")`, `if (pc_setup_needed()) pc_setup_run(SETUP_FIRST_RUN);` then `pc_asset_source_reset()`)
- Modify: `pc/src/dev_rpc.c` (method `setup`)
- Test: `pc/tests/setup_screen_smoke.py`

**Interfaces:**
- Consumes: Task 2's check and unpack calls (run on an SDL thread, with progress posted to the UI); Task 3's `pc_data_root`, `pc_asset_tree_verified` and `pc_asset_source_reset`.
- Produces:
  - `int pc_setup_needed(void);`: never with `ROOD_ASSETS`, without a window, or for a test (`ROOD_TEST`, `ROOD_HEADLESS`). A player's start (the executable with no arguments) with no verified tree: yes, unless `ROOD_DISC` names an image that passes `pc_setup_check`. A launcher's start: when there is nothing to read the game from. `ROOD_SETUP=1` always opens it, `0` never
  - `enum pc_setup_mode { SETUP_FIRST_RUN, SETUP_FROM_OPTIONS };`
  - `void pc_setup_run(void);` and, over the running game's menu, `void pc_setup_open(void);` (the first: its own frame loop on the already-open window: SDL events, the RPC poll, the ImGui frame, present; returns 0 when finished, and quits the program on QUIT)
  - RPC `setup` with `action`:
    - `state` → `{step, image, checks:[{ok,text}], progress:{done,total}, result, message}`
    - `image` (with `path`) / `next` / `back` / `cancel`
    - `display` (with `fullscreen`, `width`, `height`)
    - `look` (with `choice: "original"|"enhanced"|"custom"`), and under Custom `option` (with `key`, `value`)
    - `state` on step 3 also gives `{choice, detected:{lighting_preset, aa}, pages:[{id, title, options:[{key, label, help, value, choices, enabled, reason}]}]}`
    - `finish`
  - Step 3's choices save through the existing settings (`settings.cfg`). Use the same keys the Options page writes; don't add new ones.
  - `setup.json`, step 3:
    - `"preselected": "enhanced"`;
    - `"sets": {"original": {key: value, ...}, "enhanced": {...}}`: the values as `settings.cfg` spells them, applied with `pc_settings_apply` (`lighting_preset` first). The value `"detect"` is allowed for `lighting_preset` and `aa` only: `pc_lighting_autodetect` and `pc_aa_autodetect` for this graphics card. The values proposed are the design's table;
    - `"custom": [{"id": "picture", "title": ..., "options": [{"key", "help", "choices"}]}, ...]`: the keys of the design's table, one sentence each. Labels, values, availability and reasons come from the settings catalog (`pc_ui_settings_catalog_*`), so an option that cannot run on this machine is greyed with the reason Options gives.
  - A set is applied when NEXT leaves step 3, not as the focus passes over it: looking at Original and going back changes nothing.
  - `const char* pc_setup_look(void);` the set every key of which the current settings match, else `"custom"`. On the first run it is the preselected one. Nothing about the choice is saved.
  - The chosen image's path is saved as one new setting, `setup_image`, so Options can re-unpack later.
  - An image found at `ROOD_DISC` or `disks/SLUS-01040.bin` is filled in and checked when the screen opens.

- [ ] **Step 1: Write the failing test** `setup_screen_smoke.py`. Launch with `ROOD_DATA_ROOT=<empty tmp>` and `ROOD_DISC=<missing>` in a window (EGL headless).
  - RPC `setup state` → step `disc`, no image.
  - `image path=<real image>` → three ok checks.
  - `next` → the unpack runs until `result OK`.
  - On step 3 `state.choice` is the preselected set with nothing pressed. `display fullscreen=0 width=1600 height=900`, `next` once, then `finish` → the game reaches the title (wait for the title as `checkpoints.launch_at` does), and `settings.cfg` has the set's values.
  - `look choice=original` → every key of the set reads back (RPC `settings` `get`) as `setup.json` says; then `enhanced` → every key as that set says, `lighting_preset` and `aa` as `detected` says; then `original` again → the same lines as the first time.
  - `ROOD_GPU_CLASS=integrated` and `discrete` → `detected` differs, and Enhanced writes what it says.
  - Under `custom`, `option key=ui_menus value=1` writes that key and no other; an unknown key, and one not on the pages, is refused.
  - The keys added to `settings.cfg` by a whole run are the sets', the options changed and `setup_image`: no key for the choice.
  - Each Task 2 failure image shows its message in `state.message`, and the screen stays on step 1.
  - Relaunch with `ROOD_DISC=<real image>` but no tree → the setup opens with that image filled in and its checks shown.
  - Pad input (the RPC's pad method) moves the focus and confirms `next`.
  - `cancel` during unpack → no `.unpacked`. A relaunch shows step 1 again, and the next unpack resumes.
  - Screenshots (`present_screenshot`) of each step at interface sizes 100 and 150 are written for the proof.
- [ ] **Step 1b: Write the failing test** `setup_sets_test.py` (no game; it reads `setup.json` and the sources):
  - both sets have the same keys, and every key is a row of `rood.options` (`pc/plugins/rood.options/main.lua`) or `aa`;
  - every key and value is one `project_settings.cpp` accepts (through the headless game's `settings` `apply`, in the smoke test);
  - neither set turns `qol_skip_charging` on (fast travel in Enhanced is the owner's open question), and no set or page names `interpolate`, `present_rate` or another motion key;
  - `"detect"` appears only for `lighting_preset` and `aa`; `preselected` is one of the three;
  - each option of the Custom pages has one sentence of help and appears on one page only.
- [ ] **Step 2: Run them.** Expected: FAIL.
- [ ] **Step 3: Implement the screen**, matching the approved mockup (a step list on the left, one panel on the right, QUIT and NEXT, green check lines, the progress bar in step 2), plus the file chooser (`SDL_ShowOpenFileDialog`, filter `.bin;.cue`) and a typed path field.
- [ ] **Step 4: Run the smoke test**, plus `ui_scale_smoke` and `ui_menus_smoke`. Expected: PASS.
- [ ] **Step 5: Real-play proof.** In a window at 1920x1080 with a copy of the owner's settings, capture each step at 100% and 150%, plus the unpack midway. Send the captures to the owner.
- [ ] **Step 6: Commit.**

### Task 5: Setup from Options, and the docs

**Files:**
- Modify: `pc/src/ui/option_actions.c` (the action `setup.open`), `pc/plugins/rood.options/main.lua` and `pc/src/ui/option_pages.cpp` (its row at the end of Display)
- Modify: `pc/src/ui/ui_setup.cpp` (from-Options mode)
- Modify: `README.md` ("Getting the game data": start the game and follow setup; the Python route moves under "For developers")
- Test: extend `pc/tests/setup_screen_smoke.py`

**Interfaces:**
- Consumes: Task 4's screen and RPC.
- Produces: in from-Options mode:
  - step 1 shows "Unpacked, <n> files, checked" and a **Check again** button, which re-hashes the tree against `pc_asset_digests` and reports the first bad path;
  - step 3 edits the same settings as the Options page, and opens on the set they match, or Custom;
  - step 2 is offered again only after a failed check.

- [ ] **Step 1: Extend the test:**
  - with a verified tree, open System › Setup over RPC → state `from_options` with the file count;
  - `check_again` → OK;
  - flip one byte in a tree file, then `check_again` → names that file and offers unpack;
  - unpack → OK;
  - closing returns to the menu with the game state unchanged (compare the `ui_menus_smoke` state digest before and after).
- [ ] **Step 2: Run it.** Expected: FAIL.
- [ ] **Step 3: Implement**, and rewrite the README section.
- [ ] **Step 4: Run** `setup_screen_smoke`, `ui_menus_smoke` and `options_classic_smoke`, then build the Windows cross-build (`--target windows` as in landings). Expected: PASS, and Windows links.
- [ ] **Step 5: Commit.**

## Progress

### 2026-12-31: Tasks 1, 2 and 3 (branch `first-run`)

- **Task 1.** `pc/names/asset_digests.tsv` (5,162 rows, `pc/tools/asset_digests.py`) and `pc_asset_digests[]` in the generated catalog.
- **Task 2.** `pc/src/setup_disc.c` checks and unpacks; `--setup check IMAGE`, `--setup unpack IMAGE FOLDER`, `--setup where`. Files go through SDL's
  UTF-8 file functions, and on Windows the arguments are read again as UTF-16. `extract_disc.py` writes the two streams too.
- **Task 3.** `source()` and `pc/src/data_root.cpp`. The tree's reader opens a file once per read, not once per 2 KB sector.

What the plan had wrong, corrected above:

- 90 start-up files, not 91 (the table's header line was counted), and 243 MB to unpack, not 650.
- SHA-256 was already in the tree. There is no git hash in the build for the marker, and a build's hash would call a good tree bad after every
  rebuild: the marker has a digest of the catalog instead.
- "The executable's folder" is `pc/build/boot64` in a checkout, and the game reads its own files from the working directory: the game's folder is that one.
- A tree in the user's folder is found before an empty game folder that can be written.
- `ROOD_DISC` naming an image that is there still decides, as the global constraints ask; the plan's own `source()` rule would have ignored it.
- The game's start moved from `main()` to `game_start()`, on the game's thread.
- There is no `pc/data`: the UI's data is in `pc/assets/ui`, which the Windows folder ships.

### 2026-12-31: Tasks 4 and 5 (branch `first-run-screen`)

- **The executable alone.** `pc/src/player_start.cpp`: the game's folder is found from the executable, and a start with no arguments and no
  `ROOD_SETTINGS` keeps its settings there, or in the user's folder. An application manifest makes UTF-8 the code page of every C call on Windows, so
  an image of any name also plays directly.
- **Task 4.** `pc/src/ui/ui_setup.cpp` (steps, the work's thread, sets, RPC `setup`), `ui_setup_draw.cpp` (the picture), `pc/assets/ui/setup.json`
  (words, sizes, sets, Custom's pages).
- **Task 5.** Original, Enhanced and Custom; Custom begins from what was chosen before it (from Options, from the player's own settings when they are neither set), and a choice is written by its first changed option or at the end, never by looking. Options > Display > Setup checks the files again and
  repairs them.

What the plan had wrong, corrected above:

- The screen's loop cannot use `pc_vblank_wait()`: it runs before the game has its stack. It ticks the host itself.
- Options has no System page of its own rows to add to: they are data, in `rood.options`, with a fallback in `option_pages.cpp`.
- The screen's scale goes by the window. The modern menus' goes by the game's picture, which a choice on the last step changes.

Open, the owner's to settle, all in `setup.json`: Enhanced's values (classic menus, fast travel on; Original has it off) and which choice is
preselected.
