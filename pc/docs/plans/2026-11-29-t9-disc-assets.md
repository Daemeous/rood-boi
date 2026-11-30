# T9: disc reads by asset, not sector (2026-11-29)

Companion to PS1_Ties.md T9 and [2026-11-29-t10-overlays.md](2026-11-29-t10-overlays.md) (T10 steps 1-3 are in). Measured on main aebb93975.

## What there is, from the code

- **One queue, one reader.** `main.c`: 32 `vs_main_CdQueueSlot`s (`{state, priority, vs_main_CdFile{lba,size}, unkC, vram}`),
  `vs_main_allocateCdQueueSlot(file)` -> `vs_main_cdEnqueue[Priority](slot, dest)` -> `_processCdQueue` (each frame)
  -> `_diskInitRead(lba, size, dest)`. `pc_cd_queue_load` (charge skip) calls the same. On the PC `_diskInitRead` is
  synchronous: T10's restart/skip check, then `pc_disc_read` (boot_runtime.c: fopen the image, per-sector copy of 2048 data bytes
  out of 2352-byte sectors). `vs_main_diskLoadFile(lba, bytes, dest)` is the blocking form (5 calls in `main.c` for the sound
  waves, 1 in INITBTL).
- **Who names a file by sector.** 561 distinct `VS_*_LBA` constants in C and Zig; 33 files allocate queue slots (main.c 8,
  MENUF 5, MENU7 4, MENU5 3, ENDING 3, TITLE/MENUE 2, 20 more with one each, incl. 17 Zig loaders). The tables: `vs_main_zndFiles`,
  `_menuLbas`, `_gimLbas`, `_plgFiles`/`_fbcFiles`/`_fbtFiles`, `_musicLBAs`, `_seLBAs`, `_soundLBAs`, `_zudLbas`, `_sydLbas`,
  `_illustLbas`, and computed ones: `load_wep.zig` and `load_etm.zig` add a model id to a base sector (104024, 104351),
  `vs_battle_pFileLoadContext.lba` (BATTLE 6F014.c), `squashLba` words (`lba << 8 | size >> 11`). So a sector is not always a file's
  first sector: a read can start inside an archive.
- **The disc image is opened directly by five other readers**: `cd_drive.c` (CD-DA, XA, STR movies, raw 2352-byte sectors: T19/T21),
  `room_catalog.c` (zone headers by sector), `ui/item_names.c`, `rood_studio.c`, and `boot_runtime.c` (the executable at start,
  `data/SLUS_010.40` for the sound LFO bytes). `menu_bridge.c` reads queue slots (`cdFile.lba == VS_MAINMENU_PRG_LBA`).
- **The disc's own table is on hand at build time**: `build/config/SLUS-01040_LBA.txt` (mkpsxiso's log: path, first sector,
  sector count, bytes, kind File/XA/STR/Dummy; 5220 lines) and `build/src/include/lbas.h`. The extracted tree `data/` holds the
  same files (242 MB, 10k+ entries counting links) with the paths of that log.

## Design

A generated **asset catalog** (`pc_assets[]`: path, first sector, sectors, bytes, kind; sorted by sector) is the one table. `pc_asset_at(lba)`
gives `{id, sector offset into the file}` (so an archive-interior read has an owner). The queue slot carries the asset id (the
unused `unkC` becomes `asset`, set when a file is enqueued). Everything that was keyed by sector (overlay restart, menu_bridge's
MAINMENU test, the reads) is keyed by the id. Later the same catalog says where a file comes from: the disc image today,
`data/<path>` (an extracted tree) next, so the runtime no longer needs the 650 MB raw image for anything but streams (T19/T21).

## Steps (each lands alone)

| # | Step | Proof |
|---|---|---|
| 1 | The catalog: generated from the log by `build_boot.py` (both targets), `pc_asset_at` / `pc_asset_path`; a test that every `VS_*_LBA` the game references resolves to an asset and that assets do not overlap. | new `asset_catalog_test`; build; no game change |
| 2 | The slot carries the id: `unkC` -> `asset`, set at enqueue from the slot's lba; `_diskInitRead` takes it; overlay restart and `menu_bridge.c` use the id; the overlay table's `lba` column and `overlay_file_lba` go (T10). Reads that begin inside an archive keep their sector. | T10's suites (`plugin_images`, `snapshot_equivalence`, `snapshot_resume`, `ui_text`, `ui_menus`, `damage_numbers`, `opening`); rooms/menus state lane of `build_compare --states`; Windows link |
| 3 | `pc_disc_read` becomes `pc_asset_read(id, offset, size, dest)`; the image open moves behind it (it still opens the image per read: a kept handle has to survive the save-state and engine-reload paths, which close the CD handle on purpose). | the same suites plus load-heavy `rpc_smoke`; save states unchanged |
| 4 | An extracted-tree source behind `pc_asset_read`: `data/<path>` when present (`ROOD_ASSETS=files`), else the image. Queue loads then need no disc image. | a run with the image absent, `build_compare --states` equal to the image run |
| 5 | (first: the catalog table becomes its own generated file, `asset_catalog_table.o`, linked into every executable that links `asset_catalog.o` incl. rood-studio, which now stubs an empty one in `rood_studio_host.c`; the build has 6 link lists and Windows twins to touch). Then `room_catalog`, `item_names` (it walks the ISO directories itself: `find_file`, `read_sector`, `pc_ui_disc_read*`), `rood_studio`, the executable read go through `pc_asset_read` / a path-keyed whole-file call (each its own commit). | their own suites (`room_catalog`, item names, studio smoke) |
| 6 | Loaders name assets: the 33 allocation sites and the tables carry asset ids (generated), the arithmetic ones (`load_wep`, `load_etm`, `pFileLoadContext`) become `asset + index`; `lbaMacros.h` `squashLba` words go. | per-screen: rooms, menus, casts (`build_compare --casts`), sound |
| 7 | The queue itself: a loader that owns the timing; the game's wait-for-loaded loops become explicit per overlay. Large, last. | every lane |

**Done (2026-11-29):** steps 1 and 2. Step 2's proof: `asset_catalog`, `snapshot_equivalence`, `snapshot_resume_smoke`, `plugin_images_smoke`, `engine_rewind_smoke`, `ui_text_smoke`, `ui_menus_smoke`, `damage_numbers_smoke`, `opening_smoke`; `build_compare --states` (fights 48,10 and 9,18, items, status): states, images and drawing streams equal; the Windows cross-build links. The overlay table has no sector column; `overlay_file_lba` is gone; the standalone studio's host stubs an empty catalog.

**Steps 3 and 4 done:** `pc_asset_read` is the one reader. `ROOD_ASSETS=files` reads `data/<path>` (gaps and missing files from the image); `ROOD_ASSETS=check` reads the image and aborts on any difference from the tree. `run.py` passes `ROOD_ASSETS` through. Proof: `save_menu`, `opening`, `plugin_images`, `damage_numbers`, `ui_menus` pass in both modes; check mode compared 155 reads equal. Not done: a run with the image absent (the CD drive, room catalog, item names, studio and the executable read still open it: step 5).

T19 (XA), T21 (STR movies), T18a (sound samples) stay on raw sectors until the catalog serves streams (`kind` XA/STR already in it).

Estimate (agent time): steps 1-3 about half a day, 4 half a day, 5 half a day, 6 two to three days (33 sites, tables), 7 about a week.
Save-state format: steps 1-5 change none (the slot's `unkC` word is state already and keeps its size; its value is now an id); step 6 may.

**Step 5a done:** the catalog table is its own generated object (`asset_catalog_table.c`/`.o`, no longer inside `overlay_statics_table`), linked with `asset_catalog.o` in every executable: the game's Linux and Windows links, the engine host (`--engine-library`), and rood-studio (Linux and Windows), whose empty stub in `rood_studio_host.c` is gone, so the studio now holds the real catalog. `asset_catalog_test.py` reads the new file. Proof: `asset_catalog`, `rood_studio_smoke`, `ui_menus_smoke`; the Linux, Windows (`rood.exe`, `rood-studio.exe`) and engine-library builds link.

**Step 5b done:** `room_catalog.c` reads through the catalog: zone files by sector (`pc_asset_read` over the covering sectors) and `MENU5.PRG` / `SCENnnn.ARM` by path (`pc_asset_load`, new in `asset_catalog.h`, which also declares the rest of the catalog's calls); its own ISO walk and image handle are gone. `ROOD_DISC` (the image's path) now applies to every catalog read. `pc_asset_source_present()` lets a reader fail softly (the room list says "cannot open the disc image") where `pc_asset_read` stops the process. Proof: `room_browser_smoke` (419 rooms) passes unset, `ROOD_ASSETS=files` and `check`.

**Step 5c done:** `ui/item_names.c` no longer walks the ISO directories: `pc_ui_disc_read` (a file by path) is `pc_asset_load`, `pc_ui_disc_read_sectors` is `pc_asset_read`; its sector reader, directory walk and image handle are gone. Every other caller of those two (score_mon, manual_cache, workshop_bridge, player_bridge, studio.cpp, rood_studio.c) follows without change. Proof: `ui_loot_smoke`, `ui_manual_smoke`, `ui_score_smoke`, `ui_workshop_smoke` pass unset and with `ROOD_ASSETS=files`.

**Step 5d done:** `rood_studio.c` reads models with `pc_asset_load` itself (its error names `ROOD_DISC` and `ROOD_ASSETS=files`), against the real catalog it now links. Proof: `rood_studio_smoke` and `asset_catalog` pass unset and with `ROOD_ASSETS=files`.

**Step 5e done:** the executable read at start (`boot_runtime.c`: the header check and the sound LFO's 72 bytes) is two `pc_asset_read` sectors of `SLUS_010.40` through the catalog instead of `fopen("data/SLUS_010.40")`. Proof: `ui_menus_smoke --no-snapshots` boots the game unset and with `ROOD_ASSETS=files` (log: `[disc] SLUS_010.40 LBA 24` and `LBA 42`, extracted files); `room_entry_sound_smoke`, `ui_menus_smoke` pass in all three modes.

**Step 5 left:** `cd_drive.c` still opens the image itself (CD-DA, XA, STR: T19/T21, raw 2352-byte sectors), and `pc_asset_read` still opens the image per read and exits on a missing source (readers that must fail softly ask `pc_asset_source_present()` first). A run with no image at all (ROOD_ASSETS=files) is therefore not yet possible for streams, only for loads; the full no-image run (`build_compare --states` equal to the image run) was not done here.
