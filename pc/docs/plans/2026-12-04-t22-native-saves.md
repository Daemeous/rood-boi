# T22: native saves instead of memory cards

Status: step 1 (this store, the game's card calls served from it) done 2026-12-04. The load/save screens' redesign
is the owner's, later; until then the game's own screens keep working unchanged.

## How the game reaches the card

- The game (MENU7.PRG `260.c`, TITLE.PRG `22C.c`) calls the BIOS: `_card_info`, `_card_load`, `_card_clear`,
  `_card_format` (events, completing at once), `open`/`read`/`write`/`close`/`rename`/`erase`, and
  `firstfile`/`nextfile` over `bu00:*` (slot 1) and `bu10:*` (slot 2). `pc/src/memory_card.c` serves them from a
  128 KiB PS1 card image per slot (15 blocks of 8 KiB, a directory in frames 1..15).
- A save is the file `BASLUS-01040VAG<1..5>`: 3 blocks (24 KiB), the game's `savedata_t` (`sizeof` 0x5C00): the card
  header frames ("SC", the title, the icon), then at 0x180 a key and the enciphered rest (per-256-byte checksums, the
  summary: play time, HP/MP, location, counts), and the 5 slots' pictures. A save writes `BASLUS-01040VAG<A..E>` first,
  erases the old file, then renames. Load reads the first 0x2000 bytes for the list (`_readSaveFileInfo`) and the
  whole file for the container (`pc_memory_card_read_file`); `ui/container_resident.c` keeps a sidecar
  (`<card>.container<n>`) for the storage container's extended items, valid only against the card's own bytes.
- So the screens list "card blocks" through `firstfile` sizes and `_card_info` events, and nothing else of the card
  (the directory's block numbers, the icon) is read by the game outside those bytes.

## T13 here

The save bytes are PS1-layout structs (`savedata_t`, 32-bit fields) held in the file in the PS1 order, enciphered and
checksummed by the game itself. They are not host memory: they stay byte for byte as the game writes them. That is
what keeps old saves loading, and it is why this step stores the game's bytes inside the native file unchanged. Making
the save's fields native (a different layout, no cipher) belongs with the screens' redesign and T13's remaining
work, and would add a version to the native header; it does not need the card.

## The native store

- `pc/src/save_store.c`: pure C. One file per save, `<name>.rsav`: a 128-byte header (magic, version, header size,
  data size, FNV-1a digest, saved-at time, name, and a summary read from the save's own header: play time, location,
  HP/MP, save counts, map completion, clear count, generation) followed by the game's bytes. The summary is what a
  redesigned load screen will list without the card; the game's own screens still read the bytes.
- Folder: `<save dir>/slot1` and `slot2` (`save_dir` setting, default `pc/save/saves`; `ROOD_SAVE_DIR` for a run).
  A slot's container sidecar is `<name>.container` beside the save.
- `memory_card.c` keeps the card in memory, built from the folder when the slot is taken on; each change the game
  makes (create, write, rename, erase, format) is written back as a file write or removal. Writes are a temp file
  renamed into place; only files whose bytes changed are written. A file that fails to load (bad digest, newer
  version, does not fit 15 blocks) is left alone, never removed.
- Slot 1 is always inserted (its folder made by the first save); slot 2 only when its folder exists (as a card file
  had to exist).

## Import, export, portability

- Import: once per slot and per card file (`imported.txt` in the slot's folder lists what was imported), when the
  slot starts natively: the setting's card (`card1`/`card2`, else `pc/save/cardN.mcd`). Only the game's saves
  (`BASLUS-01040*`) are copied, files already there are never overwritten (a save deleted natively stays deleted),
  and the card file is only read, never changed or deleted. Its container sidecars come along.
- Export: `pc_save_export_card` (overlay File > Memory cards, RPC `card {slot, export}`) writes the slot's saves to a
  new raw 128 KiB image (never over a file that exists). Card -> native -> card keeps every save's bytes; a card the
  port made comes back as the same image (tested). Other games' saves on an imported card stay on the original.
- A slot with `ROOD_CARDn` set (the tests' and any user's explicit override) stays a card file exactly as before.

## Default

`native_saves` is 1 by default. Import was proven non-destructive on copies (unit test: the card's bytes and mtime
unchanged; game smoke through the title's Continue, the DATA > SAVE screen, export and a second start), nothing
deletes a card, and `native_saves 0` returns to card files at once. A player's first start imports their cards, so
nothing is lost.

## Left for the owner / later

- Where players' saves live (`pc/save/saves` beside the old cards today; a user-data folder would be the platform
  convention) and whether to keep emulator portability (export stays small; dropping it would remove the card code).
- When card files and `native_saves 0` go: after the load/save screens are redesigned over the native list; then
  `memory_card.c`'s card format code shrinks to the importer/exporter.
- Native save fields (T13) and pictures/titles of saves for the redesigned screens.
