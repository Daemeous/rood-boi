# First-run Setup Screen Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A player with only the built game and their own disc image reaches the title screen through an in-game setup screen. No terminal, Python or flags are needed.

**Architecture:**
- **Disc work, no UI:** checking and unpacking the disc are C, in `pc/src/setup_disc.c`. They are exposed both as a command-line mode (JSON lines, for tests and developers) and to the UI.
- **When setup runs:** `main()` in `boot_runtime.c` runs a pre-boot setup app when no verified tree or usable image exists. This is the same takeover point the studio app uses, before the first asset read. It then continues into the normal boot.
- **Reading the tree:** the asset catalog reads the verified tree by default.

**Tech Stack:** C23 and C++ (the modern UI's ImGui draw code), SDL3 (`SDL_ShowOpenFileDialog`, `SDL_GetPrefPath`), the existing RPC (`dev_rpc.c`), and Python tests under `pc/tests/` run by `pc/tests/run.py`.

**Spec:** [2026-12-11-first-run-setup-design.md](2026-12-11-first-run-setup-design.md)

## Global Constraints

- No new dependencies. SHA-256 is written in-tree.
- Write nothing outside the data root (the game's folder, or the `SDL_GetPrefPath` folder when the game's folder can't be written) and the existing `settings.cfg`. Never read or write saves (`pc/save`, `pc/user`).
- Never commit game bytes, game text, or images of the game. Digests and sizes are allowed, as `pc/names/import_files.tsv` already does.
- Flags and environment variables keep precedence: `ROOD_ASSETS` and `ROOD_DISC` behave exactly as today when set.
- The modern UI's look: the dark panel, serif titles, spaced capitals, the red selection bar, controller glyphs. It must not look like stock ImGui.
- Every failure is one plain sentence that says what to do. Never a hash, errno or exception text.
- Step 4 (Previews) is hidden until the previews recorder lands.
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
  - the 91 digests of `import_files.tsv` equal the same paths' digests here;
  - when `data/` exists, 20 sampled files' `hashlib.sha256` equals the table.
- [ ] **Step 2: Run it** with `python3 pc/tests/asset_digests_test.py`. Expected: FAIL, no `pc_asset_digests`.
- [ ] **Step 3: Write `asset_digests.py`** (`--image` or `--tree`; streams are hashed as raw sector bytes 16..2352 of each sector). Generate the TSV from the owner's image, and emit the array from `asset_ids.py`.
- [ ] **Step 4: Build and rerun.** Run `python3 pc/tools/build_boot.py --arch 64 --battle`, then the test. Expected: PASS.
- [ ] **Step 5: Commit** the tool, TSV, generator and test, and add the test to `run.py` and an `affected.toml` rule for `asset_ids.py` / `asset_digests.tsv`.

### Task 2: Check and unpack in C, with a command-line mode

**Files:**
- Create: `pc/src/sha256.c`, `pc/src/sha256.h`
- Create: `pc/src/setup_disc.c`, `pc/src/setup_disc.h`
- Modify: `pc/src/boot_runtime.c` (`--setup check|unpack` arguments run before the window opens and exit with the result code)
- Modify: `pc/tools/extract_disc.py` (also writes `X` assets as 2336-byte sectors, so both unpackers make the same tree; update its stale "XA streams stay on the image" comment)
- Test: `pc/tests/setup_disc_smoke.py`

**Interfaces:**
- Consumes: `pc_assets[]`, `pc_asset_count`, `pc_asset_digests[]` (Task 1).
- Produces (in `setup_disc.h`):
  - `enum pc_setup_result { PC_SETUP_OK, PC_SETUP_NO_FILE, PC_SETUP_ISO, PC_SETUP_NOT_RAW, PC_SETUP_WRONG_RELEASE, PC_SETUP_STARTUP_MISMATCH, PC_SETUP_BAD_FILE, PC_SETUP_NO_SPACE, PC_SETUP_WRITE_FAILED, PC_SETUP_CANCELLED };`
  - `struct pc_setup_report { enum pc_setup_result result; char serial[16]; int mismatched; char path[256]; unsigned long long bytes_needed; };`
  - `enum pc_setup_result pc_setup_check(const char* image, struct pc_setup_report* out);` (accepts a `.cue`; checks the sector size, the `SYSTEM.CNF` serial, and the 91 start-up files)
  - `typedef void (*pc_setup_progress)(void* user, unsigned long long done, unsigned long long total, const char* path);`
  - `enum pc_setup_result pc_setup_unpack(const char* image, const char* root, pc_setup_progress progress, void* user, const volatile int* cancel, struct pc_setup_report* out);`
    - writes `<root>/data/<path>`, each file to `<path>.part` and renamed only after its digest matches;
    - skips files already present with the right size and digest, so an interrupted unpack resumes;
    - writes `<root>/data/.unpacked` (`build=<git hash>\nfiles=<n>\n`) last.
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
- [ ] **Step 3: Implement `sha256.c`** (FIPS 180-4) with `void pc_sha256(const void*, size_t, unsigned char out[32])` plus init, update and final. Test it with the three FIPS vectors in the smoke test through `rood --setup sha256-selftest`.
- [ ] **Step 4: Implement `setup_disc.c`, the command-line mode, and `extract_disc.py`'s stream output.**
- [ ] **Step 5: Run the smoke test and `asset_catalog_test`.** Expected: PASS.
- [ ] **Step 6: Commit**, registering the test in `run.py` and `affected.toml`.

### Task 3: The verified tree is the default source, in a writable data root

**Files:**
- Modify: `pc/src/asset_catalog.c` (`source()`, the tree path, a reset)
- Modify: `pc/src/asset_catalog.h`
- Test: `pc/tests/asset_source_smoke.py`

**Interfaces:**
- Produces:
  - `const char* pc_data_root(void);` resolves, in order:
    1. `ROOD_DATA_ROOT` if set;
    2. the executable's folder, if `<exe>/data/.unpacked` exists or that folder is writable;
    3. otherwise `SDL_GetPrefPath("noprompt", "rood-boi")`.
  - `int pc_asset_tree_verified(void);` (`<root>/data/.unpacked` present)
  - `void pc_asset_source_reset(void);` (forget the cached source; setup calls it after unpacking)
  - `source()` becomes: `ROOD_ASSETS` when set, as today; else FROM_FILES when `pc_asset_tree_verified()`; else FROM_DISC.
  - Tree reads use `<pc_data_root()>/data/<path>`.
  - The missing-image message adds: "or start rood-boi without arguments to set it up".

- [ ] **Step 1: Write the failing test** `asset_source_smoke.py`, using `ui_menus_smoke`'s boot and the `[disc]` read log:
  - With `ROOD_DATA_ROOT` set to a tree with `.unpacked` and `ROOD_DISC` set to a missing file, the game reaches the title.
  - Without `.unpacked`, the same run exits and names the image.
  - `ROOD_ASSETS=check` still compares against the image.
  - With an executable folder made read-only in a temp copy, `pc_data_root` is the pref path, printed by `rood --setup where`.
- [ ] **Step 2: Run it.** Expected: FAIL.
- [ ] **Step 3: Implement.** Expected after: PASS. Also rerun `stream_smoke`, `room_browser_smoke` and `asset_catalog_test`, both unset and with `ROOD_ASSETS=files`.
- [ ] **Step 4: Commit.**

### Task 4: The setup screen (steps 1–3), before boot

**Files:**
- Create: `pc/src/ui/ui_setup.cpp`, `pc/src/ui/ui_setup.h` (the screen, drawn with the modern UI's helpers in `ui_draw.cpp`: `text`, `fit`, `measure`, `glyph`, `focus_band`)
- Create: `pc/data/ui/setup.json` (step titles, texts and layout sizes, as data)
- Modify: `pc/src/boot_runtime.c` (`main()`: after `pc_lua_init()` and before `pc_asset_find("SLUS_010.40")`, `if (pc_setup_needed()) pc_setup_run(SETUP_FIRST_RUN);` then `pc_asset_source_reset()`)
- Modify: `pc/src/dev_rpc.c` (method `setup`)
- Test: `pc/tests/setup_screen_smoke.py`

**Interfaces:**
- Consumes: Task 2's check and unpack calls (run on an SDL thread, with progress posted to the UI); Task 3's `pc_data_root`, `pc_asset_tree_verified` and `pc_asset_source_reset`.
- Produces:
  - `int pc_setup_needed(void);` (no `ROOD_ASSETS` set, no verified tree, and the image named by `ROOD_DISC` or `disks/SLUS-01040.bin` doesn't pass `pc_setup_check`)
  - `enum pc_setup_mode { SETUP_FIRST_RUN, SETUP_FROM_OPTIONS };`
  - `int pc_setup_run(enum pc_setup_mode);` (its own frame loop on the already-open window: SDL events, the RPC poll, the ImGui frame, present; returns 0 when finished, and quits the program on QUIT)
  - RPC `setup` with `action`:
    - `state` → `{step, image, checks:[{ok,text}], progress:{done,total}, result, message}`
    - `image` (with `path`) / `next` / `back` / `cancel`
    - `display` (with `fullscreen`, `width`, `height`, `menus: "classic"|"modern"`)
    - `finish`
  - Step 3's choices save through the existing settings (`settings.cfg`). Use the same keys the Options page writes; don't add new ones.
  - The chosen image's path is saved as one new setting, `setup_image`, so Options can re-unpack later.
  - An image found at `ROOD_DISC` or `disks/SLUS-01040.bin` is filled in and checked when the screen opens.

- [ ] **Step 1: Write the failing test** `setup_screen_smoke.py`. Launch with `ROOD_DATA_ROOT=<empty tmp>` and `ROOD_DISC=<missing>` in a window (EGL headless).
  - RPC `setup state` → step `disc`, no image.
  - `image path=<real image>` → three ok checks.
  - `next` → the unpack runs until `result OK`.
  - `display fullscreen=0 width=1600 height=900 menus=modern` then `finish` → the game reaches the title (wait for the title as `checkpoints.launch_at` does), and `settings.cfg` has the chosen values.
  - Each Task 2 failure image shows its message in `state.message`, and the screen stays on step 1.
  - Relaunch with `ROOD_DISC=<real image>` but no tree → the setup opens with that image filled in and its checks shown.
  - Pad input (the RPC's pad method) moves the focus and confirms `next`.
  - `cancel` during unpack → no `.unpacked`. A relaunch shows step 1 again, and the next unpack resumes.
  - Screenshots (`present_screenshot`) of each step at interface sizes 100 and 150 are written for the proof.
- [ ] **Step 2: Run it.** Expected: FAIL.
- [ ] **Step 3: Implement the screen**, matching the approved mockup (a step list on the left, one panel on the right, QUIT and NEXT, green check lines, the progress bar in step 2), plus the file chooser (`SDL_ShowOpenFileDialog`, filter `.bin;.cue`) and a typed path field.
- [ ] **Step 4: Run the smoke test**, plus `ui_scale_smoke` and `ui_menus_smoke`. Expected: PASS.
- [ ] **Step 5: Real-play proof.** In a window at 1920x1080 with a copy of the owner's settings, capture each step at 100% and 150%, plus the unpack midway. Send the captures to the owner.
- [ ] **Step 6: Commit.**

### Task 5: Setup from Options, and the docs

**Files:**
- Modify: `pc/src/ui/ui_settings.cpp` (System › Setup row opens `pc_setup_run(SETUP_FROM_OPTIONS)` in the menu's frame, not pre-boot)
- Modify: `pc/src/ui/ui_setup.cpp` (from-Options mode)
- Modify: `README.md` ("Getting the game data": start the game and follow setup; the Python route moves under "For developers")
- Test: extend `pc/tests/setup_screen_smoke.py`

**Interfaces:**
- Consumes: Task 4's screen and RPC.
- Produces: in from-Options mode:
  - step 1 shows "Unpacked, <n> files, checked" and a **Check again** button, which re-hashes the tree against `pc_asset_digests` and reports the first bad path;
  - step 3 edits the same settings as the Options page;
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
