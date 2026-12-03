# The resident storage container (999 per category)

Prerequisite for two later features: sending items from the bag to storage, and sending loot that does not fit to storage. This plan
makes the container a thing the game holds during play and widens its limit; it does not build those features, only the bag-to-container
API they call. Written 2026-11-28 from the code at the commit that adds it. "(mine)" marks a call I made, not one the user made.

User decisions: cap 999 per category, a data setting (setting + dev-tools field + RPC, never a constant); one container per save, not
global; saves may stop round-tripping to emulator memory cards but existing card saves (container included) must import, export is not
required; key items are never stored (they are flags).

## What there is now

- The container is not in RAM during play. Each save slot carries a `containerData` section (`savedata_t`, MENU7 260.c, 0x3C00 bytes at
  0x1DE0 of 0x5C00): 32 weapons, 32 shields, 64 blades, 64 grips, 64 armor, 192 gems, 256 misc, in the game's records. It is stored
  compacted in display order with the references remapped (`_copyContainer`).
- Only `vs_menu7_saveContainerMenu` (the save room) touches it: it finds the journey's current save, loads that file's container into
  `vs_menu_inventoryStorage->unkFB0`, MENUD edits it (`unkC430` data + display indices, `unk105B0` the bag widened), `_copyContainer`
  packs it back and saves. An ordinary save carries the container of the slot it overwrites (260.c 691, 740), or an empty one for a
  journey's first save.
- The limits sit in three tables (MENUD 234.c, MENU7 260.c, `pc_ctr_caps` in ui/container_ops.c) and in the records: a weapon's blade and
  grip are `u_char` (255), its own index and a shield's are `char` (127), a gem's shield link is `index | 0x80` masked `0x7F`.
- Fixed buffers sized to 256 rows: MENUD's list text, the stat-sort scratch arrays, counts and gauges, MENU7's `_copyContainer` loops, the
  native screen's `PC_UI_CTR_ROWS`.

## Design

### The resident store (`pc/src/ui/container_store.[ch]`, pure C)

A host-native object, not in the game's RAM image and not a game struct. Per category an array of items in **display order** (the canonical
form `_copyContainer` already writes, so there is no separate order list); an item is the game's record bytes (so stat reads, names and
the existing sort callbacks work on it after a conversion) plus **wide references**: a weapon's blade, grip and three gems, a shield's three
gems, a blade/grip's weapon, a gem's parent and its kind (weapon or shield), all `int`, 1-based as the game writes them. The game's
narrow reference bytes inside the record are not trusted in the store; they are written on conversion and refused (the conversion reports
it) if a value does not fit. Limits: none but the capacity; 999 needs no record change.

Resident means one global store (`pc_store_resident()`), valid or not, for the journey being played. Counts and capacity come from the
capacity accessor.

### Capacity (a data setting)

`container_capacity` in the settings file (project_settings.cpp), default 999, 1..999, adjustable live from the dev-tools Gameplay panel
and by the `settings` RPC (`{apply: "container_capacity 500"}`). One accessor, `pc_ctr_cap(category)` (ui/container_caps.[ch]), replaces
the three tables. Misc stacks keep their 100 limit (a stack is not an item count) and the transfer list its 64 entries. **Interim
ceiling (mine):** until the game's working buffers are grown (step 4 below) the accessor also clamps to the working struct's size
(`PC_CTR_WORK_CAPS`, the one place the old 32/64/64/32/64/192/256 survive), so a setting of 999 never overruns MENUD's arrays. The
store itself has no such ceiling; tests exercise it at 999.

### Save format and versioning (mine)

The card image keeps its container section exactly as today (the legacy window: what fits the old limits, in the game's records), so every
build and emulator still reads the save and nothing about the card layout changes. The full container additionally goes to a **native
sidecar** next to the card file: `<card file>.container<N>` for save file N (0..4), little-endian, explicit field writes (no struct
dumps): magic `RCTR`, version u32 (1), the digest (FNV-1a 64) of the card's 0x3C00 container bytes the sidecar was written against,
per-category count u32, then each item (64 record bytes, 5 wide refs, parent, parent kind). Unknown versions are ignored (the card
import runs), a version bump is a new reader plus the old one kept.

Loading a save: if a sidecar exists, its version is known, and its digest matches the card's container bytes, the store is the sidecar's
(no truncation). Otherwise (no sidecar, another build or an emulator wrote the card since, a digest mismatch) the store is the **card import**: the
card's container records widened, references copied up, the order taken from the packed order. The card's bytes always win a
disagreement, so an old save with a container imports unchanged and a card edited elsewhere is never overwritten by a stale sidecar.
Saving: the card image gets the store converted to the legacy window (items beyond the old limits are not in the image; they are in the
sidecar, and the digest ties the two), the sidecar is rewritten, in that order.

### Whose container, and when it is read and written (mine)

The store belongs to the journey: hydrated by loading a save (`_applyLoadedSaveFile` with write), emptied by `_initEnvironment` (new
game), written into every save made from it (replacing "carry the overwritten slot's container": the container goes with the journey,
whichever file it is saved to; this is what "one per save" means once it is resident). The save room's container menu keeps its flow
(find the current save, load, edit, save), and what it edits is what it loads: after MENUD the packed result updates the store and
the save writes it. While the working struct is the old size the menu sees the whole store; step 4 widens it.

### The classic menu and MENUD, past 256 (step 4)

MENUD, `_copyContainer` and the native screen work on `vs_menu_containerData` (records with narrow references). Past the old limits the
working container must be wide too: the plan is to keep MENUD's code on the game's records for what is displayed and edited at once and
convert on use, a record at a time, from the store (the references a row needs are the store's wide ones; the conversion renumbers into
the working struct and back). The fixed buffers (list text for 256 rows, the three sort scratch arrays, counts and gauges, the copy
loops, `PC_UI_CTR_ROWS`) become capacity-sized. The classic UI at large capacities shows the game's own sprites and layout with counts in
the PC's text where a number outgrows its sprite digits (`PC_CLASSIC_SITE_STORAGE_COUNTS`).

### The move between the bag and the container (step 5)

`pc_move_to_store(store, bag, category, slot, count, &moved)` and `pc_move_to_bag(store, bag, category, index, count, &moved)`
(`ui/container_move.[ch]`, pure C): the item with its parts (a weapon its blade, grip and gems (3 gem bytes: `gems[3]` is the QoL slots'
byte and is carried), a shield its gems; the bag's records keep their slots, its display order closes up or appends; the store's
references are wide), a misc stack poured into the destination's stacks of the same item to 100 and the rest in a new one (`count`:
part of a stack). Checked first and all or nothing: `PC_MOVE_FULL` (a category of the item or its parts is at capacity, the bag's
or the setting's), `NO_ITEM`, `ASSEMBLED` (a part of a weapon or shield: move that), `EQUIPPED`, `KEY` (misc ids from 0x1CA: flags
of the journey; the container menu always refused them), `NO_STORE` (callers that find the store).

### Save states and rewind

The store, the staged one and the working containers are statics of game units, so they are in the `rood_state` sections that a save
state and a rewind save and restore: the container goes back with the journey. (Not a design choice: it is what the build does with a
static of a game unit; `snapshot_equivalence` passes with them.) The cost is the size of the state sections, about 3 MB more of
mostly zero pages.

## Steps

1. This note.
2. The capacity accessor and the setting, the three tables gone.
3. The resident store, its sidecar, the card import, the game's hydrate/emptied/saved hooks; the save room menu on it.
4. The working container, its screens and its lists at 999.
5. The move API and its probe.
6. Send to storage from the bag's menus, and from the loot.

## Status

2026-11-29. Steps 1-6 are done, on branch `storage-999-clean` (the first attempt's WIP commit is on `storage-999`, unchanged).

- Store (`container_store.c`): items in display order with wide references; the working container (`vs_menu_containerData`) converts to
  and from it, the card section (`vs_menu_cardContainer`, the PS1 layout) takes the window the old limits hold, the sidecar
  (`<card>.container<file>`, native, versioned, digest of the card section) holds all. Probe: 999 of everything, the native format
  (truncated, unknown version, count past 999, a reference past its array), the window, the card import and the sidecar rules.
- Resident (`container_resident.c`, hooks in MENU7 / TITLE / memory_card.c): hydrated by a load (sidecar if its digest matches, else the
  card's records), emptied by a new game, written into every save, staged by the container menu until its save is verified (leaving
  without saving loses nothing). `container_resident_check`, `container_journey_check`, `ui_container_smoke` (the saved sidecar).
- The working container is 999 slots of every category in a host block (`pc_resident_working_storage`: not the game's heap, not an
  overlay static, which starts again at every overlay load). The records are the game's; the references between them are wide arrays
  beside them (a gem set in a shield carries bit 15: the original's 0x80 read a weapon past 127 as a shield, and masked a shield's gem
  with 0x7F), the records' own reference bytes read 0. MENUD's data operations are `container_ops.c`'s now (one implementation); a
  transfer entry is `category << 12 | slot + 1`; MAINMENU's row list keeps its page in a short, its text in host memory, and the
  cursor memory's page past a byte beside it; the classic list's row and screen row are packed 16 bits apart. `ui_container_smoke`
  set 8: 999 per category (700 weapons, 500 shields) from a sidecar, the 700th weapon reached by Up at the top of its list, details,
  taken into the bag, saved: the sidecar written is sound, the same bytes from MENUD and from the native screen.
- Move API: both directions, probe-tested at 999 with references past 255 (998, 999), refusals changing nothing.
- (2026-11-29: Send to storage and the Take all overflow ask are optional; since 2026-12-03 they are the shipped plugin `rood.storage` (off by default) on the general menu-extension API (pc/docs/Extensions.md), the setting `qol_storage_anywhere` is gone; the container is stock.)
- Send to storage: an action of the bag's menus (after Sort, greyed with a reason), a third row of the loot's Organize menu for rows
  that do not fit, and Take all asks before it leaves rows behind that the container could take (Yes: the rest goes to storage; No:
  only what fits; Cross: nothing). Classic (items2.h, MENUB 260.c: the game's sprites, layout and capital labels, PC-authored text) and
  modern. `ui_items_smoke` and `ui_loot_smoke` compare the original and the modern menus byte for byte, the container's counts too.

Not done / known:

- The container menu's save-room-only entry is unchanged: the container is still edited there (the player can also send from the bag
  anywhere). Fetching from storage outside the save room has no menu yet (`pc_move_to_bag` exists, tested).
- `ui_container_smoke` and the probe cover the classic container screen and the native one at 999, but a classic list that long is
  not looked at in a screenshot; the native screen's 999 rows build their texts every rebuild (not timed).
- Send to storage moves a whole misc stack (no quantity picker).
- The Windows build is checked per landing; the 32-bit build is retired (the working container is a 64-bit host block).
