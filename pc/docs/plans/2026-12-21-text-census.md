# Text census: where game text still reaches the screen the PS1 way (2026-12-21)

Part of `2026-11-08-off-the-ps1.md`. The owner found the battle's floating status labels over Ashley ("Attack -50%") still built from
picture pieces in screen space; that one is being fixed on its own branch. This census finds every other place like it. Measured,
not guessed: `pc/tools/text_census.py` over real routes on the 64-bit build, test card, classic menus (`ui_menus 0`), `ui_text font`.

## How it was measured

The RPC `item_census` (`draw_items.c`) already tallies each frame's draw items by the game functions that made them (the stack's
return addresses, named from the binary's symbols). It now also recognises an item that is a glyph of the game's font pages or one of
its word pictures (`ui_text.c` identify, `ui_labels.h`; new `pc_ui_text_glyph_style_at`) and sorts it:

- **free**: the item itself is drawn. The game built the quad, at the game's rate, in PS1 screen space; the typography only paints the
  font into that quad's box (or, for dialogue and menu rows with `ui_text_layout line`, re-spaces the string's quads). This is the
  PS1 way the census looks for.
- **claimed**: a native presenter's record holds it (`pc_frame_ui_add`, `pc_frame_ui_add_ordered`: damage numbers, gauges, dialogue,
  the menus' moving rows and windows, screen art). The presenter draws it at the display's rate from data; the item is not drawn.

Claimed is necessary but not sufficient: a presenter can still draw the game's picture pieces (the status labels over Ashley are
claimed by the actor-word presenter, which rebuilds them from label pieces: the owner's case). Those are listed apart below.

Rerun: `ROOD_ARCH=64 pc/tools/text_census.py [route ...] --json FILE` (routes: title, opening, field, menus, workshop, battle,
casters, spell, ending). A site is named `printer < caller < caller` (the first three game functions past the item helpers; the
Zig units inline some, so a chain can stop at `vs_battle_exec`). The text a site drew is printed, never committed.

A game frame is two vsyncs. "Glyphs" are quads a frame while the site draws; "share" the frames of the route it draws in.

## Remaining PS1-style text, most seen first

| # | What the player sees | Where | Game function (site) | Glyphs a frame | How often |
|---|---|---|---|---|---|
| 2 | Menu rows: the command list, item, equipment, ability, option, plugin, score, manual and workshop rows, screen titles (ITEMS, STATUS, MAP...) | every classic menu screen at rest | `vs_battle_renderMenuItem` > `vs_battle_printVariableWidthFontChar` | 40-115 | 97% of every menu screen's frames. Only a row that moves or changes its band becomes a record (`publish_menu_row`); at rest the game's quads are drawn (string-level typography, game rate) |
| 3 | Stat and class words in the status views: the affinity classes, STR / INT / AGL, DP / PP, ATTACK / DEFENSE | Items' status view, Equip, Status detail, Storage, loot | `vs_battle_renderTextRawColor` (raw small-caps printer, called from MAINMENU and MENU4/MENUD) | 34-87 | 97% of those screens |
| 4 | The numbers in those views (stats, DP / PP, counts, Storage capacities) | Items' status view, Equip, Status, Storage, loot | `vs_mainMenu_renderIntColor` > `vs_battle_renderTextRawColor` | 18-48 | 97% of those screens |
| 5 | Category and column headings (WEAPON / BLADE / GRIP / SHIELD / ARMOR / MISC, GET) | Storage, loot | `vs_battle_renderTextRawColor` (MENUD, loot) | 52-65 | 97% |
| 6 | Limb names on the Status figure and the equipment slots column | Status, Status > equipment | `vs_menu4_exec` > `vs_battle_renderTextRawColor`; `vs_battle_renderMenuItem` > `vs_battle_renderTextRawColor` | 43-48 | 97% |
| 7 | Status attribute names (strength, intelligence, agility words) | Status | `vs_battle_renderTextRawColor` (MENU4) | 34 | 97% |
| 8 | The target sphere's limb list beside the enemy | battle, sphere open | `vs_battle_updateSphereTargetLabels` > `vs_battle_drawSphereTargetLabel` > `vs_battle_renderTextRawColor` | 21 | every sphere opening (15% of a cast's frames); the rows' plates are a record, their text is not |
| 9 | The info box's first lines in item views (the item's class line) | Items' status view, Equip, Status detail, Option and Plugins pages | `vs_battle_printVariableWidthFontChar` (19-39 free beside 41-69 claimed: part of the box's text is drawn outside the dialogue record) | 19-39 | 97% of those screens |
| 10 | Item material letters and the small markers beside items | item lists, Equip, Status, loot | `vs_battle_spriteItem` (MAINMENU `_renderItemMaterial`) | 2-10 | 97% of item screens |
| 13 | The Magick / Break Art menu's info line (MP cost, target, accuracy) | battle command menus | `vs_menu_updateTextBoxes` > `vs_battle_printVariableWidthFontChar` | 17 | each cast or art chosen from the menus (measured with the modern menus on: the spell route's harness) |
| 14 | Play time and rank words (the clock, RISK BREAKER RANK) | Data, Score | `vs_battle_maskItem` > `vs_battle_renderTextRawColor` | 19-27 | 93-97% of those screens |
| 15 | NEXT, and the RISK cost in the ability list | Abilities | `vs_menu2_exec`, `vs_mainMenu_renderScreen` > `vs_battle_renderTextRawColor` | 5-8 | 93-97% |
| 16 | Map screen captions (ROTATION and the other controls), its SAVE icon word | Map | `vs_menu5_exec` > `vs_battle_renderTextRawColor`; `_renderIcon` | 24, 1 | 97% / 63% |
| 17 | SORT in the quick item list, the STATUS button word | quick list (L2 + Up), Items, loot | `vs_mainMenu_miscItemsShortcutMenu`, `vs_battle_spriteColor` > `vs_battle_renderTextRawColor` | 4-6 | 97% of those screens |
| 18 | A slider's number on our Option pages | Options > Graphics and the other port pages | `vs_battle_tileItem` > `vs_battle_printVariableWidthFontChar` | 2 | 97% of those pages |

### Claimed, but still built from picture pieces (the owner's case)

| What the player sees | Presenter | Status |
|---|---|---|
| Combat labels over Ashley ("Attack -50%", "STR down", "Parry 50%") | actor word (`hud 13`, `ui_damage.cpp` `pc_ui_actor_word_cells`: label pieces from the look's data) | text since the status-text branch: one line of the labels style (`pc_ui_text_label_line`) |
| MISS | the same | text since the status-text branch: one word of the small capitals |

## Already native

| What | Presenter (record) | Measured |
|---|---|---|
| HP / MP / RISK numbers, their HP / MP / RISK words, RISK ZERO | gauges (`hud 8`) | field and battle, 97-99% of frames, 0 free |
| Damage, heal and MP numbers; stat-change captions (STR down) and level-up gains through the same label | damage (`hud 4`, `pc_ui_damage_cells`) | battle, casters |
| Talk bubbles and narration (the opening) | dialogue text | opening: 35-43 glyphs a frame, 0 free |
| The information box's text, its INFORMATION header | dialogue text, dialogue header | every menu screen with the box |
| Technique and spell names (the name window: Break Art, Spell) | dialogue text | battle, casters |
| The menu hand's MENU word | menu hand | workshop |
| The battle-mode word over the HUD (the picture reads BATTLE MODE; was row 1) | battle mode (`hud 11`, `publish_hud_text`: one line of the labels style) | status-text branch: `status_labels_smoke`, 0 free |
| Timing words (TOO FAST! ... COOL! ...) and the chain count (was row 11) | status, chain (`hud 1`, `hud 2`: words of the status style from the record's glyphs) | status-text branch: `status_labels_smoke`, 0 free |
| The equipment stat change, BODY FIRE +3 (was row 12) | buff (`hud 3`: one line of the labels style, the sign and digits set with the words) | status-text branch: `status_labels_smoke`, 0 free |
| Game Over's choices, the Workshop's and Storage's pulsing OK | screen art | (code; Storage measured: 2 claimed) |
| The title menu's labels | title menu (`PC_UI_TITLE_MENU`) | code: the title draws at once, see below |
| Pictures of text: the intro quote and NOW LOADING; the briefing pages and the staff cards with the player's own text pack | `gim_text.cpp` (real text from a pack) | `gim_text_smoke`; without a pack those stay pictures |

## Not measured (and what the code says)

- **Title and its Continue (load) screen, Game Over, the ending's MISSION COMPLETE score:** drawn at once (`DrawPrim`), so no frame
  of items reaches the census (1 frame, nothing counted; the ending showed only one word picture, claimed). The ending's score and map
  completion are `sprintf` digits drawn by `ENDING.PRG` from its own images: likely PS1-style, to check with a census of immediate draws.
- **MENUF (after-fight congratulations, time attack, cube puzzle):** the census saw only the gauges; its screens are pictures
  uploaded to VRAM (`PC_HUD_MENUF`). To check by eye.
- **Workshop submenus (Assemble, Gems, Repair, Rename grid):** the route's openers failed (`reequip: a menu is open`); the Setup
  screen's rows are row 2 above, and the rename grid's letters are game quads (`PC_HUD_RENAME_GRID`, a classic-only kind).
- **Room-name banners, boss names, item pickup and trap messages, tutorials, cutscene captions:** not reached (room warps run without
  scripts). They go through text boxes (`vs_battle_setTextBox`, `vs_battle_initInformationTextBox`, the name window), the dialogue
  record's path: native if they take it like the opening's bubbles did.
- **Level-up / stat gains:** `vs_battle_queueActorStatChangeNumber` draws through the damage label (claimed, native).

## Order of work this suggests

The menu rows (2) and the status views' words and numbers (3-7) are the bulk of the glyphs; the sphere's limb list (8) is the battle's
remaining floating text (the battle-mode word, the status words and the stat-change label, rows 1, 11 and 12 as measured, are text since
the status-text branch).

## Progress

**2026-12-21, menu rows at rest (root cause).** A menu row was a record (`publish_menu_row`) only in a game frame in which it moved or
its band changed; at rest it returned before publishing, so the game's own quads were drawn (the guard from 842e8a3c6, when a held row
differed from the game's drawing by whole-pixel edges). Every row is a record now, at rest as in motion, its text the typography's
(`draw_menu_row`). A row's words of the raw printer (the Status equipment's slot column) are marked as words (`pc_ui_menu_row.word`) and set
by the typography as the HUD records' are (`ui_word`), not drawn as the game's sprites. Census: the rows' sites draw no free glyph on any
screen of the tour (`pc/tests/text_native_smoke.py`; on main it fails on every screen with rows, 10-96 free glyphs a frame).

**2026-12-21, the game's text no other presenter holds.** The other sites (rows 3-10 and 13-18 of the table) were the same shape in
the large: the T2 presenters publish what moves, and text that is not part of a record stayed the game's quads. Rather than a
publisher per screen, the printers' output is a presenter's: before the walk draws a frame's items, `draw_items.c` `sweep_text` takes
each run of items that are glyphs of the game's printers (the font's cells, `vs_battle_printVariableWidthFontChar`; the raw printer's
small capitals, `vs_battle_renderTextRawColor`; the small digits, `_renderDigit`; the words baked into the UI's pictures) that no record
holds, and publishes it as a text record (`PC_UI_TEXT`, `hud_bridge.c` `pc_ui_text_run`), drawn by the present pass as a HUD element's
cells are: the font's glyphs through the typography's layout, the raw printer's words set as words. A run that slides by a motion of its
own (`pc_frame_ui_slide_from`: a target row's name) is lifted as its plate is; text that fades by one (`pc_frame_text_opacity`) or
whose element is drawn by phase lists is left to them. A record's font glyphs take the string, advance and alignment their printer
gave them (the tag the printer set on its item: `draw_items.h` `pc_item_text`), as the game's own quads are laid out (a label and its value are two strings, a value set
to its right edge keeps it). Census on the tour and the targeting sphere: no free glyph (the stat and class words, the numbers, the
Storage and loot headings, limb names, attribute names, the sphere's limb list, the info box's first lines, the clock and rank words,
NEXT and RISK, the Map's captions and SAVE, SORT and STATUS, the sliders' numbers). The before/after captures at the owner's settings
match at rest (the text was the typography's either way; now it is drawn from data at the display's rate).

The census itself hid sites: its table held 768 sites (a battle room with its enemies lost thousands of items a frame), and its reply
dropped the sites past its buffer, which was larger than an RPC line (a reply past 256 KiB had no end: its client waited for good). The
table holds 4096 now, the reply tells the sites that drew glyphs first and counts the ones it leaves out (`untold`, `untold_glyphs`), its
buffer fits a line, and the smoke fails a screen whose census lost or left out a site that drew glyphs.

The battle-mode word, the status words and the stat-change label (rows 1, 11 and 12) have records of their own (the battle's floating
words); the sweep leaves the items any record holds, and the status words, set from the game's packets by `status_rect`, are never swept.
