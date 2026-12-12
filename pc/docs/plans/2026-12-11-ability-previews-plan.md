# Ability Previews Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Each spell, break art and battle ability's modern detail card loops a 3-second clip, recorded on the player's machine in a separate step and stored as AV1.

**Architecture:**
- **Recording:** a recorder mode of the game executable (`rood --record-previews`) runs headless with the full Vulkan renderer. It never runs alongside play. It builds its own game state with no save, stages each entry with the same internal calls the RPC's `room_goto`, `snapshot` and `action` use, and captures presented frames.
- **Encoding:** the frames are encoded with vendored libaom into `previews/<kind>/<id>.ivf` under the data root.
- **Playback:** the modern Magick and Abilities cards decode the highlighted entry's clip on a worker thread and loop it.

**Tech Stack:** C23 and C++, libaom (BSD-2, vendored, built through the CMake third-party path `build_boot.py` uses for SDL), Vulkan offscreen (EGL headless, as the test runner uses), ImGui textures for the card.

**Spec:** [2026-12-11-ability-previews-design.md](2026-12-11-ability-previews-design.md). It depends on [the setup plan](2026-12-11-first-run-setup-plan.md) Task 3 (`pc_data_root`), and on its Task 4 for the setup screen's step 4.

## Global Constraints

- No footage in the repository or releases. Clips are made only on the player's machine.
- The recorder never reads or writes saves (`pc/save`, `pc/user`) or `settings.cfg`. It reads the look settings and doesn't change them. An entry it can't stage without a save is skipped and logged.
- It is never started automatically, and never in the same process as play.
- A missing or unreadable clip leaves the card exactly as today.
- Cards play clips only for entries the menu already shows (learned entries).
- Teleport and other non-combat magick get no clip.
- The only new dependency is libaom, approved by the owner on 2026-12-11. **Before downloading it, name the release tag, the URL (the official `aomedia.googlesource.com` tag archive) and the size to the owner.** It's built without assembly (`AOM_TARGET_CPU=generic`) if the assembler isn't present.
- Clip size, frame rate, length and camera framings are data (`pc/data/ui/previews.json`), not constants.
- The Windows cross-build must link at every landing.

## Review Focus

1. The player opens Magick while the recorder is running in another process: the game reads finished clips, and never a half-written one (clips are written as `.part` and renamed). Tested in Task 3.
2. The settings change (resolution, interface size) after clips were made: the card scales the clip and doesn't remake it. Tested in Task 4.
3. A clip file is corrupt or truncated: the card falls back to today's look, with no crash or black box. Tested in Task 4.
4. Scrolling fast through the list: only the highlighted entry decodes, older decodes are cancelled, and there are no stalls. Tested in Task 4 (frame-time check).
5. The recorder is cancelled or killed mid-run: the next run keeps finished clips and continues. Tested in Task 3.

---

### Task 1: Vendor libaom and build it everywhere

**Files:**
- Create: `pc/third_party/libaom/` (the source at the pinned tag, plus a `ROOD_SOURCE.txt` with the URL, tag and SHA-256 of the archive)
- Modify: `pc/tools/build_boot.py` (a `build_libaom()` beside the SDL CMake build, through the shared cache. Options: `-DCONFIG_AV1_ENCODER=1 -DCONFIG_AV1_DECODER=1 -DENABLE_TESTS=0 -DENABLE_EXAMPLES=0 -DENABLE_DOCS=0 -DENABLE_TOOLS=0 -DCONFIG_REALTIME_ONLY=1`; static. Linked into the game for Linux and the Windows cross-build.)
- Create: `pc/src/av1_clip.c`, `pc/src/av1_clip.h`
- Test: `pc/tests/av1_clip_smoke.py`

**Interfaces:**
- Produces (in `av1_clip.h`):
  - `struct pc_clip_writer* pc_clip_open_write(const char* path, int w, int h, int fps);`
  - `int pc_clip_write_rgba(struct pc_clip_writer*, const unsigned char* rgba);`
  - `int pc_clip_close_write(struct pc_clip_writer*);` writes IVF to `<path>.part` and renames it on success.
  - `struct pc_clip_reader* pc_clip_open_read(const char* path);` returns NULL on a bad file.
  - `int pc_clip_info(struct pc_clip_reader*, int* w, int* h, int* fps, int* frames);`
  - `int pc_clip_next_rgba(struct pc_clip_reader*, unsigned char* rgba);` returns 0 at the end; `pc_clip_rewind`, `pc_clip_close_read`.
  - Command line: `rood --clip-selftest <dir>` encodes 90 generated 480×270 frames (moving gradients), decodes them, and prints `{"frames":90,"bytes":n,"psnr":x}`.

- [ ] **Step 1: Ask the owner** to approve the download (tag, URL, size). Wait for a yes.
- [ ] **Step 2: Write the failing test** `av1_clip_smoke.py`:
  - the self-test reports 90 frames, `psnr > 35` and `bytes < 400000`;
  - a truncated copy of the file → `pc_clip_open_read` fails cleanly (self-test `--read <file>` exits 2, not a crash).
- [ ] **Step 3: Run it.** Expected: FAIL, unknown flag.
- [ ] **Step 4: Vendor, build, and implement `av1_clip.c`.** Encoder settings: realtime usage, `cpu-used` 8, CQ 32. Each is a key in `previews.json`.
- [ ] **Step 5: Run the test**, the Linux build and the Windows cross-build link. Expected: PASS, and both link. Note the build-time cost of libaom in the commit message.
- [ ] **Step 6: Commit.**

### Task 2: The recorder stages and captures one entry

**Files:**
- Create: `pc/src/preview_recorder.c`, `pc/src/preview_recorder.h`
- Create: `pc/data/ui/previews.json` (`clip: {w: 480, h: 270, fps: 30, seconds: 3}`, the encoder keys, the camera per kind, the staging room `[zone, room]` from `build_compare`'s `smoke.ROOM`, and the skip list: Teleport, Analyze and the other non-combat spells, by id)
- Modify: `pc/src/boot_runtime.c` (the `--record-previews [--only kind:id,...]` argument: forces a window on the headless path, skips the intro, and doesn't load saves)
- Modify: `pc/src/dev_rpc.c` (factor the bodies of `room_goto`, `snapshot` and `action` into callable C functions the recorder shares; the RPC keeps the same replies)
- Test: `pc/tests/preview_record_smoke.py`

**Interfaces:**
- Consumes: Task 1's clip writer; setup Task 3's `pc_data_root()`.
- Produces:
  - `int pc_preview_record(const char* only);` (0 means all done)
  - Progress is printed as JSON lines: `{"clip":n,"of":m,"kind":"spell","id":id,"name":"..."}` then `{"done":n,"skipped":[...]}`.
  - Output: `<data root>/previews/{spell,art,ability}/<id>.ivf`, plus `previews/index.json` (`{"build": "<git hash>", "look": "<settings digest>", "clips": {"spell/12": {"frames": 90}, ...}}`).
  - Staging:
    - a new game in memory → the staging room with an enemy;
    - a snapshot taken once;
    - each entry restores the snapshot, starts the action by id, and captures `seconds × fps` frames from the present path at the clip size ×2, downscaled to the clip size.
    - Break arts need the weapon category's weapon equipped in memory (by item id, from the in-memory inventory, not a save).

- [ ] **Step 1: Write the failing test** `preview_record_smoke.py`:
  - `rood --record-previews --only spell:<Lightning Bolt id>,art:<one break art id>,ability:<one battle ability id>`, with `ROOD_DATA_ROOT=<tmp>` and a verified tree;
  - three `.ivf` files, each with 90 frames per `--clip-selftest --read`;
  - `index.json` lists them;
  - the save folder's and `settings.cfg`'s modification times are unchanged;
  - in each clip, frame 45's mean differs from frame 0's by more than a threshold (something happened);
  - `--only spell:<Teleport id>` → skipped, with no file written.
- [ ] **Step 2: Run it.** Expected: FAIL.
- [ ] **Step 3: Implement the recorder and the dev_rpc factoring.** Run `rpc_smoke` to show the RPC is unchanged.
- [ ] **Step 4: Run the tests.** Expected: PASS.
- [ ] **Step 5: Look at the three clips** (decode them to PNG strips in scratch) and send a strip to the owner as proof.
- [ ] **Step 6: Commit.**

### Task 3: The full run: every entry, progress, cancel and resume

**Files:**
- Modify: `pc/src/preview_recorder.c`
- Modify: `pc/tests/preview_record_smoke.py` (adds `--full`, kept out of the default list for time)

**Interfaces:**
- Consumes: Task 2.
- Produces:
  - The work list is every spell, break art and battle ability id in the game's tables, minus the skip list.
  - An existing clip whose `index.json` entry matches the current build is skipped, so the run resumes.
  - `--remake-old` redoes clips from another build.
  - The progress line also carries `"eta_s"`.

- [ ] **Step 1: Extend the test:**
  - kill the recorder after 5 clips, rerun with the same `--only` list of 8 → it finishes, writing only the 3 missing clips, and finished clips aren't rewritten (their modification times are unchanged);
  - no `.part` files remain;
  - while the recorder runs, a second process reads `index.json` and lists only completed clips.
- [ ] **Step 2: Run, implement, rerun.** Expected: PASS.
- [ ] **Step 3: Run `--full` once** with the owner's look settings (copied), timed under the CPU lock. Record the measured minutes and total size in the design doc's storage table, replacing the estimates. If it takes over 20 minutes or over 60 MB, stop and report before Task 4.
- [ ] **Step 4: Commit.**

### Task 4: The cards play their clips

**Files:**
- Create: `pc/src/ui/ui_preview_clip.cpp`, `pc/src/ui/ui_preview_clip.h`
- Modify: `pc/src/ui/ui_magick_draw.cpp`, `pc/src/ui/ui_abilities_draw.cpp` (the detail card's top area)
- Test: `pc/tests/ui_preview_clip_smoke.py`

**Interfaces:**
- Consumes: Task 1's reader; the clips from Task 2/3.
- Produces:
  - `bool pc_ui_preview_clip(const Frame& f, const char* kind, int id, float x, float y, float w);` draws the looping clip at full card width with a 16:9 height, and returns the height used. It returns 0, drawing nothing, when there is no clip, the entry isn't learned, or the file is bad.
  - Decoding is on one worker thread. When the highlighted entry changes, the old decode is cancelled.
  - The texture is uploaded once per clip frame at the clip's fps, through a ring of 3 textures.

- [ ] **Step 1: Write the failing test** `ui_preview_clip_smoke.py`:
  - with Task 2's three clips in `ROOD_DATA_ROOT`, open modern Magick on Lightning Bolt → two `present_screenshot`s 0.5 s apart differ in the clip area, and the card's text below has moved down by the clip height;
  - with no clips, the screenshot equals main's (same card, pixel-equal outside the dynamic background);
  - with a truncated clip, the same as with no clips, and the game is still running;
  - scroll through 20 entries at 1 per frame → frame time p99 under 1.5× the menu's p99 with no clips;
  - the interface size goes 100 → 150 → the clip scales with the card;
  - an unlearned entry shows no clip.
- [ ] **Step 2: Run it.** Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the test, `ui_scale_smoke` and `modern_present_smoke`. Expected: PASS.
- [ ] **Step 5: Real-play proof:** the owner's settings at 1920x1080, Magick and Abilities cards playing, at 100% and 150%. Measure the CPU and GPU cost with the menu open (the `perf` RPC) and send the captures plus the numbers.
- [ ] **Step 6: Commit.**

### Task 5: Make previews from Options and from setup

**Files:**
- Modify: `pc/src/ui/ui_settings.cpp` (System › Make previews: starts `rood --record-previews` as a child process at low priority, shows its JSON progress, Cancel stops it, and shows the clip count when done)
- Modify: `pc/src/ui/ui_setup.cpp` (un-hide step 4: **Make now** runs the same child process with progress; **Later** finishes setup)
- Modify: `README.md` (one paragraph: what previews are, where they're stored, how to make or delete them)
- Test: extend `pc/tests/ui_preview_clip_smoke.py` and `pc/tests/setup_screen_smoke.py`

**Interfaces:**
- Consumes: Task 3's command line and progress lines; setup's screen (setup plan Task 4).
- Produces:
  - `int pc_preview_job_start(void);`
  - `int pc_preview_job_poll(int* done, int* of, char* name, int name_len);` returns 1 while running, 0 when done, and -1 on failure.
  - `void pc_preview_job_cancel(void);`
  - Starting it is refused while a game is loaded and unpaused. Opening Options pauses the game, so this only means "not during play".

- [ ] **Step 1: Extend the tests:**
  - from Options, start with the `ROOD_PREVIEW_ONLY` env passed to the child for 3 clips → progress reaches 3 of 3, and the card plays the clip without a restart;
  - Cancel at 1 of 3 → the child is gone (`pgrep -x` of its PID), and the finished clip is kept;
  - in setup step 4, **Later** → the title, with no child started.
- [ ] **Step 2: Run, implement, rerun.** Expected: PASS.
- [ ] **Step 3: Run the Windows cross-build** (the child-process start uses `SDL_CreateProcess`). Expected: links.
- [ ] **Step 4: Commit.**
