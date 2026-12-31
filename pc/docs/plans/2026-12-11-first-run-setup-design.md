# First-run setup screen: design (2026-12-11)

## Why

Getting rood-boi running today takes a terminal: put the image at `disks/SLUS-01040.bin` (or set `ROOD_DISC`), run
`pc/tools/extract_disc.py` (Python), and set `ROOD_ASSETS=files` to play from the unpacked files. That works for the owner, but
a player who isn't used to the terminal can't get past it. Another port's launcher showed that picking your image and options in a
window is a much better first experience. The owner approved a mockup of the setup screen on 2026-12-11.

The preview clips ([2026-12-11-ability-previews-design.md](2026-12-11-ability-previews-design.md)) need a place to start their
one-time recording step, and this screen is that place.

## Goals

- A player with only the built game and their own disc image gets to the title screen without a terminal, Python, or flags.
- The screen is in the game's own executable and in the modern UI's look: the dark panel, serif titles, spaced capitals, the red
  selection bar. It's drawn with the same ImGui draw code as the modern menus, so it doesn't look like stock ImGui.
- Unpacking replaces the disc image: after setup the game reads only the unpacked files, and the image can be deleted.
- It works with a controller as well as mouse and keyboard, like the modern menus.

## Non-goals

- No launcher app, no `recomplauncher.json`, and no listing in any public catalogue (the owner keeps a low profile).
- No downloads, updates, accounts or mod browser.
- No support for other releases (Europe, Japan) or formats (ISO, CHD, PBP): the screen says so plainly when given one.
- No change to how a developer runs from a checkout: flags and environment variables keep working and take precedence.

## Anti-goals (failure even if it works)

- It looks like stock ImGui or a debug panel.
- It writes anything outside the game's own folder and its settings file, or sends anything anywhere.
- A check failure is a hash or an exception string instead of a sentence that says what to do.

## Approaches considered

| Approach | Trade-off | Decision |
|---|---|---|
| A. A third-party launcher manifest, as Longshot does with Recomp Launcher | Cheap (one JSON file plus progress events), but depends on someone else's app and on a public catalogue listing | Rejected: low profile, and another party controls the experience |
| **B. A first-run screen inside the game** | Our own work, but it reuses the modern UI's drawing code and needs no second app | **Chosen by the owner** |
| C. A separate setup app (Slint or ImGui) | A second executable to build, sign and ship on every platform, with nothing gained over B | Rejected |

Longshot (GPL-3) was studied for ideas only. Its manifest's shape (inputs checked against a known build, a labelled prepare step,
settings presets, folder buttons, plain-English exit codes) informs this design. No code is taken from it.

## What the owner decided

- The four steps as mocked: **1 Your disc · 2 Unpack · 3 Display · 4 Previews**, with a step list on the left and one panel on the
  right, plus QUIT and NEXT buttons.
- Step 1 checks the image as soon as it's chosen and shows each check as a green line: release (SLUS-01040, USA), format (raw BIN,
  2352-byte sectors), and the start-up files matching.
- Step 2 unpacks with a progress bar. After this the disc image isn't needed, and the screen says so.
- Step 3: window or fullscreen and the resolution, and one choice of how the game looks: Original, Enhanced or Custom (added
  2026-12-31 from GitHub issue 66; [below](#step-3-original-enhanced-or-custom-added-2026-12-31)). Classic or modern menus is one of Custom's options.
- Step 4: "Make previews now" (about 10–15 minutes, with progress) or "Later". "Later" leaves the button in Options.
- The game opens the screen on its own when it has no game data, and Options can reopen it.
- Live in-card staging of spells was parked as a later idea.

## Step 3: Original, Enhanced or Custom (added 2026-12-31)

The options that change the game most are in Options, where many players never look (GitHub issue 66). The setup screen is the one
place every player sees, so step 3 asks one question above the window choices:

- **ORIGINAL**: the game as it looked and played on the PlayStation, from each option's own original value.
- **ENHANCED**: a recommended set. It starts from what the game already detects for the graphics card (the lighting preset, the
  anti-aliasing) and says what it picked.
- **CUSTOM**: the single options, on the pages Picture, Interface and Controls, one plain sentence each.

One of them is already chosen, so a player who just wants to play presses NEXT once.

Rules:

- **Only existing keys.** Every option is a row the Options page has, written with that row's settings key. The choice itself is not
  saved and gets no key: reopened, the screen shows the set the current settings match, or Custom.
- **Both sets name the same keys**, so going from one to the other and back leaves nothing behind. A key a set leaves alone is
  left alone by both. No set touches the window, the volume, the bindings or the saves.
- **Gameplay changes are Custom's.** Fast travel and skipping battle charging are offered only there, as off by default, and both
  sets write them as off. (`qol_fast_travel` is on in the game's defaults, so leaving the key out would turn it on.)
- **No motion option.** Motion is at the display's rate, always. There is no choice about it here, in any of the three.
- **The sets and the pages are data** (`pc/assets/ui/setup.json`), not code.
- Shadows, indirect light, fog and the fine tuning stay in Options.

**What the issue asks for, against the code (2026-12-31):**

| The issue's option | Options row (settings key) | On the Custom pages |
|---|---|---|
| Internal resolution | Render quality (`internal_resolution`) | Picture |
| Lighting | Lighting quality (`lighting_preset`) | Picture, naming the detected preset |
| Frame interpolation and its rate | `interpolate`, `present_rate` | no: the owner's decision, motion is always at the display's rate |
| Widescreen 4:3, 16:9, 21:9 | Aspect ratio (`view_aspect`): 4:3, 16:9, Auto | Picture. The row has no 21:9; Auto fits the window, an ultrawide one too |
| Anti-aliasing | `aa` (the rows Anti-aliasing filter and MSAA) | Picture, one choice, naming the detected one |
| V-sync | Vertical sync (`vsync`) | no: the default Frame pacing (Display) holds it on, so the choice would do nothing |
| Modern or classic menus | Menus (`ui_menus`) | Interface |
| Interface size | `ui_scale` | Interface |
| Pixel font or redrawn font | Text (`ui_text`) | Interface |
| Button prompts | `button_prompts` | Interface |
| Cross confirms | `qol_confirm_cross` | Controls |
| Right-stick camera | `camera_stick` | Controls |
| Analog movement | `analog_move` | Controls |
| Fast travel | `qol_fast_travel` | Controls. It goes between Circles of Magic, not save points |
| Skip battle charging | `qol_skip_charging` | Controls |
| Pause when the window loses focus | none: `pause_unfocused` is a key without an Options row (it is on by default) | no |

**Proposed sets (the owner's to settle).** Enhanced is mostly the game's defaults; what it adds is marked +.

| Key | Original | Enhanced |
|---|---|---|
| `lighting_preset` | `original` | + detected |
| `aa` | `off` | + detected |
| `internal_resolution` | `1` | + `auto` (Match window) |
| `perspective_textures`, `subpixel` | `0` | `1` |
| `smooth_textures`, `dust` | `0` | `0` |
| `environment`, `emissive` | `0` | `1` |
| `view_aspect` | `4:3` | `4:3` |
| `ui_menus` | `0` | `0` |
| `ui_text` | `original` | `font` |
| `ui_lines` | `legacy` | `joined` |
| `ui_wire_width` | `0` | `1.5` |
| `ui_bubbles` | `original` | + `vector` |
| `ui_subpixel` | `0` | + `1` |
| `ui_upscale`, `ui_outline_boost` | `nearest`, `0` | the same |
| `hud_figure` | `sprite` | `auto` |
| `button_prompts` | `original` | `auto` |
| `camera_stick`, `analog_move` | `0` | `1` |
| `action_camera` | `1` (the game's zoom) | `0` (stays put) |
| `qol_map_controls` | `1` (the PlayStation's) | `0` |
| `gameplay_walls`, `gameplay_walls_angle` | `classic`, `45` | the same |
| `occlusion` | `off` | the same |
| `qol_confirm_cross`, `qol_field_cross_attack`, `qol_weapon_slots`, `qol_skip_charging`, `qol_fast_travel` | `0` | `0` |

Preselected: Enhanced.

## Constraints from the code

- **It must come up before the game boots.** `boot_runtime.c` reads `SLUS_010.40` through the asset catalog at start, and
  `asset_catalog.c` calls `exit(1)` when a read needs a missing image. So the setup screen is a host mode that runs before any
  game code: SDL3 window, renderer, and ImGui with the modern UI's fonts and theme, then the normal boot once setup is done.
- **No Python for players.** Checking and unpacking are reimplemented in C from what the game already links:
  - Unpack: the asset catalog (`pc_assets[]`: path, first sector, sectors, bytes, kind) already says where every file lies.
    Writing `data/<path>` from the image is a loop over it. Stream assets (kind `X`) are written as 2336-byte sectors, as
    `extract_disc.py` writes them today (see the T9 plan, step 5f).
  - Check: the start-up files' sizes and SHA-256 digests (`pc/names/import_files.tsv`, what `check_disc.py` reads) become a
    generated table in the build. SHA-256 is written in-tree, about 150 lines, with no new dependency.
  - The Python tools stay for developers, and both implementations must produce byte-identical trees.
- **Reading from the unpacked files becomes the default.** `asset_catalog.c`'s `source()` changes to: `ROOD_ASSETS` if set;
  otherwise the unpacked files when `data/SLUS_010.40` is present and complete; otherwise the image. A tree missing a file still
  falls back to the image, as `files` mode does today.
- **Where things go.** The unpacked files go to `data/` next to the executable (what `files` mode reads now). The chosen
  options are saved through the existing settings file (`settings.cfg`, via `ui_settings`). Setup never touches saves.
- The image path the player picked is remembered in settings, so "Unpack" can be re-run, but it isn't needed once unpacking has
  finished.

## Behaviour details

- **First run:** no complete `data/` tree and no image found → the setup screen. An image found at `disks/SLUS-01040.bin` or
  `ROOD_DISC` is filled in for the player, already checked.
- **Picking the image:** a file chooser. SDL3's `SDL_ShowOpenFileDialog` covers Windows, macOS, and Linux through the desktop
  portal, with no new dependency. Typing or pasting a path also works.
- **Check failures** each get one sentence and what to do, for example: "This is the European release (SLES-02754). rood-boi
  needs the US disc, SLUS-01040." / "This looks like an ISO (2048-byte sectors). Rip the disc again in BIN/CUE mode." /
  "3 start-up files differ from the original disc. The image may be patched or damaged."
- **Unpack:** runs on a worker thread and shows a progress bar by bytes, 243 MB (the 5,162 files the game reads; the rest of the image is padding). Cancelling leaves no half-written
  file that looks complete: files are written to a temporary name and renamed. Out of disk space shows a sentence and the
  free space needed.
- **Re-opening from Options** (System › Setup): steps 1–2 show the current state ("Unpacked, 5,162 files, checked") with a
  "Check again" button. Step 3 is the same settings as the Options page. Step 4 shows the previews' status.
- **Controller:** d-pad or stick moves, the confirm button acts, the cancel button goes back a step. The prompts use the same
  glyphs as the modern menus.

## Calls made after review (the coordinator's, for the owner to check)

- **Where files go:** next to the executable when that folder is writable (a portable folder or a checkout). Otherwise the
  user's folder, for Program Files, a macOS app bundle, Flatpak, and the like: the one the generated content is already in
  (`content_root.h`; not `SDL_GetPrefPath`, which makes its folder whenever it is asked and is in the roaming profile on Windows).
  `source()` looks in the game's folder first, then in the user's. "Writes nothing outside the game's folder" means outside those two.
- **The whole disc is verified, at no extra cost.** The build generates a size and SHA-256 table for every catalog asset, from
  `pc/names/disc_files.tsv` plus digests, as `import_files.tsv` already does for the start-up files. Unpacking reads every byte
  anyway, so it checks each file as it writes it. Only a fully verified tree lets the screen say the image can be deleted.
- **"Complete" means a marker:** after a verified unpack, setup writes `data/.unpacked` (a digest of the catalog the tree was made for, and the file count). No
  marker means the tree isn't used, and the setup screen opens again with the reason, instead of the game exiting mid-play. "Check
  again" re-hashes the tree.
- **Order:** setup ships first, with step 4 hidden until the previews recorder lands.

## Left to the builder

- How the pre-boot host mode is structured in `boot_runtime.c` / the host main loop, as long as no game code runs before it ends.
- The exact text of each message, keeping to the style of the examples above.
- Resolution choices offered in step 3 (from SDL's display modes) and their defaults.
- Proof: tests that drive the screen headless over RPC (pick an image, unpack, check the tree against `extract_disc.py`'s
  byte for byte, every failure message), plus real-play screenshots at 100% and 150% interface size, as for the modern menus.
