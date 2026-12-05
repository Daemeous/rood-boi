# AI-assisted material layers for weapons (a trial)

`pc/tools/material_agent.py` asks Codex (`codex exec`) to propose material layers for a weapon in one game material, and builds them in rood-studio's material layer stack (`pc/docs/Model_Studio.md`, "Material layers"). Its results ship ("Shipped", below); the tool itself is not part of the game or the studio, no suite calls Codex, and it never touches the real `pc/user` (every studio it starts runs on temporary trees: the stacks, the maps, the user catalog, the lights and the studio overlay).

```
material_agent.py inputs WEAPON MATERIAL OUT/        pictures and facts of one weapon in one game material
material_agent.py ask OUT/ [--model M] [--effort E]  codex exec reads them, writes OUT/plan.json
material_agent.py apply OUT/ STAGING/                builds the plan's layers in a staging tree and bakes them
material_agent.py sheet STAGING/... OUT.png          before / after contact sheet, each layer's reasons under it
material_agent.py hints [WEAPON [MATERIAL]]          dry run: the merged hints (no studio, no Codex)
```

`WEAPON` is a catalog id or name (`Arbalest`, `90`); `MATERIAL` a game material by name or number (Wood 1, Leather 2, Bronze 3, Iron 4, Hagane 5, Silver 6, Damascus 7: the number the game's item menu counts, `studio.json` `model.weapon_material`). A weapon file holds seven palettes and a material takes one of them, so each material is a different texture page of the same model; rood-studio shows a weapon alone in the palette `model.weapon_material` names (the RPC `studio look set=model.weapon_material value=N`, then `summon`). The tool needs a built `pc/build/boot64/rood-studio` (`ROOD_ARCH=64`, or `$ROOD_STUDIO_BINARY`) and the disc image.

## inputs

Written to `OUT/`:

- `texture.png`: the weapon's page, cropped to its used part and enlarged with nearest filtering, every distinct opaque colour of the model's texels numbered in a legend (swatch, number, RGB, texel count; most used first); clear texels are a checker, texels no triangle uses are dimmed.
- `islands.png`: the same page with each UV island (the model's triangles joined by a shared UV edge, `uv_tris`) outlined in its own colour and numbered at the middle of its texels.
- `lit_{front,back,left,right,three_quarter}.png`: five lit renders on the `strips` look (the studio's own orientation, so a shield comes up face-on), framed to the model, 512 px. The camera names are the camera's, not the weapon's.
- `colours_*.png` and `islands_*.png`: the same five views with flat ID colours, built with the studio's own ID colour view: one temporary layer for each texture colour (or each island) with its mask painted by `paint texels`, `view show=id`. A legend under each picture gives the ID swatch, the true colour's swatch (colours) and the number.
- `facts.json`: the weapon, its group and game material, the colour list (number, RGB, texel count, the islands it is in), the island list (number, triangles, texels, the colours in it), the presets with their values, and the pictures in the order Codex gets them; `data.npz` and `frames.json` are what `apply` and `sheet` use.

A texel is "on the model" when a triangle touches it (five sample points of the texel) and it is opaque (`get_plane target=texture`: a 255).

## ask

`codex exec - -m MODEL -c model_reasoning_effort=EFFORT -s read-only --skip-git-repo-check --ephemeral -C OUT --output-schema pc/tools/material_agent_schema.json -o OUT/plan_raw.json -i IMAGE...` with the prompt (`pc/tools/material_agent_prompt.md` filled with the facts) on stdin. Codex runs read-only, so it can run nothing and edit nothing; the call is logged in `OUT/codex_log.txt` and its seconds in `codex_seconds.txt`. The plan (`plan.json`):

```
{layers: [{name, colours: [int], only_islands: [int]|null, minus_islands: [int]|null, preset: string|null,
           values: {metal, roughness, emissive, emissive_rgb: [r, g, b]}|null (each field null to keep the preset's),
           confidence: "high"|"medium"|"low", reason}],
 unclear: [string], notes: string}
```

A layer's mask is the union of its colours, inside `only_islands` when given, minus `minus_islands`. Structured output wants every field present, so the optional ones are nullable.

The model asked for in the trial (`gpt-6.2-sol`, the one in `~/.codex/config.toml`) is refused by the account: `The 'gpt-6.2-sol' model is not supported when using Codex with a ChatGPT account` (`model_not_in_accessible_catalog`). The tool's default is the closest model the account's catalog lists, `gpt-6.1-sol`, at medium reasoning effort.

## apply and sheet

`apply` computes each layer's mask in Python (`layer_mask`), then in a studio on `STAGING/{stacks,materials,catalog.json}` makes a layer for each plan entry (name, an ID colour), paints the mask with `paint texels`, applies the preset and the value overrides (`set attr flat`, `set emissive_rgb`) and bakes; it refuses a page that is not the one the plan was made for. `STAGING/applied.json` has the layers, the texels in them and the colours in no layer. One staging tree for each weapon/material: a weapon's two materials share the model's stack key.

`sheet` renders each staging tree twice on the strips look (its own dark surround, so polished metal has the softboxes to mirror; only the pictures for Codex use a black backdrop, for cropping) from two angles, the pictures' own framing: before (no stack, no catalog entry) and after (the baked maps and catalog entry alone, an empty stacks tree), and lists each layer's name, colours, preset, overrides, confidence and reason, then Codex's `unclear` notes.

## Hints (glow and special parts)

### Game material presets and steering

`paint-presets.json` also supplies `game_wood`, `game_leather`, `game_suede`,
`game_bronze`, `game_bronze_oxide`, `game_iron`, `game_iron_oxide`, `game_hagane`,
`game_silver`, `game_damascus`, `game_rope` and `game_gem`. These are the
[TextureCan survey](plans/2026-12-04-texturecan-materials.md)'s artistic starting
values, **not measured statistics**. Each records TextureCan source asset ids in
`provenance` with `statistics_status: not_measured`. Swatches identify presets for
painting; they never replace game colour. There is no detail-image binding.

| Main material | Preset | Metal | Roughness (range) |
| --- | --- | --- | --- |
| Wood | `game_wood` | 0 | .72 (.55–.88) |
| Leather | `game_leather` | 0 | .60 (.45–.80) |
| Bronze | `game_bronze` | .35 | .40 (.28–.68) |
| Iron | `game_iron` | .35 | .62 (.45–.82) |
| Hagane | `game_hagane` | .40 | .32 (.20–.52) |
| Silver | `game_silver` | .40 | .22 (.14–.38) |
| Damascus | `game_damascus` | .40 | .38 (.25–.55) |

Hagane is polished; Damascus is slightly rougher patterned steel; Iron is darker
and rougher; Bronze keeps the palette's warmth; Silver is brightest and smoothest.
Wood and leather are dielectric. No verified Damascus or elemental-silver source
was found: the source sets are finish proxies. Any Damascus band mask must follow
the existing art; scalar presets alone do not add a pattern.

Top-level `by_material` in `agent-hints.json` maps each game material name (or
number) to `{main_presets: [id, ...], notes: text}`. `inputs` includes the selected
steer in `hints.json` and the prompt even when the weapon has no hint entry;
`hints Arbalest 5` shows it without starting anything. Top-level `notes` and
`part_presets` add shared guidance and optional finishes. Later hint files replace
each material entry independently; names and numbers are equivalent. They replace
top-level notes and part presets only when those fields are present. `--hints`
still replaces both default files. Weapon-specific decided layers take priority.

Main parts should use their game's preset, with leather, suede, rope, gems and
other suitable finishes for secondary parts. Bronze and iron oxide are separate
dielectric masks **only in existing painted corrosion**. Do not infer oxide from
decorative inlay. The prompt forbids new colour, glow and emissive, including gems.
The reviewed Hoplite selections and values remain unchanged.

The game presets use the survey's authored metal values/ranges at or below .4,
rather than generic full-metal values. Noise is zero: the stack adds noise outside
the authored ranges, so a preset already at .4 could otherwise exceed that cap.
`cap_metal` leaves them alone at the shipped `max_metal: .4`, preserving their
ranges. Generic metal presets still receive the
existing cap, which makes metal flat when lowered. Explicit overrides and
`apply --flat` still flatten the corresponding attributes. No shipped maps or
catalog entries are regenerated by adding presets or steering.

### Weapon-specific decisions

Codex reads most weapons well and misses what 16-colour art does not say (the Hoplite Shield's glowing veins were "rust"), and two runs can differ. `pc/assets/materials/agent-hints.json` holds what the people who know a weapon tell the tool; the user's `pc/user/materials/agent-hints.json` (`$ROOD_AGENT_HINTS_USER`) is merged over it, and `inputs --hints FILE` (and `hints --hints FILE`) uses that one file in place of both. An entry is a weapon file by the id names.json and the studio `list` use (`OBJ/61.WEP`; `name` is for reading, and the dry run finds an entry by either):

```
{"format": 1, "weapons": [{
  "id": "OBJ/61.WEP", "name": "Hoplite Shield",
  "notes": "text for the prompt",
  "lock": ["glow"],                       Codex layers whose name holds one of these words are dropped (case-insensitive)
  "layers": [{
    "name": "Gold inlay", "about": "for readers and the sheet",
    "preset": "dark_iron",                an id of paint-presets.json
    "values": {"metal": 0, "roughness": 0.6, "emissive": 0.8, "emissive_rgb": [1, 0.38, 0.03]},
    "by_material": {"Bronze": {"preset": "bronze_brass", "emissive_rgb": [0.35, 0.95, 0.8]}},   per game material (name or number): a preset and/or values
    "materials": ["Bronze", "Iron", "Damascus"],   the game materials it applies to (none: all)
    "select_material": "Iron",            the palette whose colours the selections read (a weapon's palettes share the texels' places and differ in colour)
    "select":   [{"by": "colour", "colours": [[98, 24, 0], ...], "colour_tolerance": 0, "contiguous": false}],
    "subtract": [{"by": "rect", "rect": [0, 0, 8, 8]}, "Inlay edges"]     a string is another hint layer: its selection comes off this one
  }]}]}
```

A selection is the studio's own Fill (`studio layers fill`, nothing reimplemented): `by` `colour` (`colour` [r, g, b] of a texel of the model in `select_material`'s palette, or `colours` for several, or `at` [x, y]; `colour_tolerance`, `contiguous`), `island` or `polygon` (`at`), `region` (`at`, `tolerance`), `rect` ([x, y, w, h]) or `all`; a layer's mask is the union of its selections less its `subtract`, inside the model's opaque texels. `inputs` makes the masks (two scratch layers in the studio, gone again), counts them against the numbered colours and stores `hints.json` (the entry as it applies to this material, the prompt section, warnings) and the masks in `data.npz`; `ask` puts the section in the prompt (the notes, each decided layer with its preset, values and the colour numbers it holds, the lock) so Codex does not repeat them; `apply` drops Codex layers that name a locked part, makes Codex's layers and then the hint layers on top, so they win where they paint, and `sheet` lists them as `[hint]`. Merging, entry by entry, file after file: `name`, `notes` replaced; `lock` joined; `layers` by name (the same name replaces the whole layer, `"disabled": true` drops one, a new name is added after); `"disabled": true` on an entry drops it. A colour no texel of the model has is a warning and an empty layer.

The shipped entry is the Hoplite Shield. Its face is a decorative inlay pattern, the same texels in every game material: Iron's palette shows it orange-red (the first trial called it rust; a later version made it glowing lava, which read badly), Damascus amber, Bronze blue-green, the others plain. In Bronze, Iron and Damascus three layers: `Shield body` (every texel but the veins, `dark_iron`, `bronze_brass` or `worn_steel`, at metal 0.3 and roughness 0.6), `Inlay edges` (the two dark red colours, 242 texels, `gold` at metal 0.25, roughness 0.5) and `Gold inlay` (the eight bright vein colours, 313 texels, `gold` at metal 0.35, roughness 0.35): the art kept, a little shinier. Nothing glows. The other materials are Codex's alone.

**max_metal.** A fully metallic layer shows only reflections: on the painted 16-colour art it mirrors the room, so a shaft facing a softbox goes white and gold facing the dark surround goes black, and the painting is lost. `apply` therefore lowers every Codex layer's metal (its own value, else its preset's) to `max_metal`, a top-level setting of the hint files (shipped 0.4; the user's file may set its own; `apply --max-metal` overrides). Hint layers set their own values and are not capped; the sheet marks a capped layer.

Presets now vary by the texture (a range per attribute and `Vary by texture` on the layer, `pc/docs/Model_Studio.md`), and the tool gets that through the studio's `preset` op like any other caller. A value the plan or the hints give (`values`, `by_material`, a hint layer's metal and roughness) is meant as that value, so `apply` sets it flat and takes that attribute's range away: the capped metal and the Hoplite Shield's 0.3 and 0.6 stay exactly as they were. A layer that only names a preset keeps the preset's ranges. Because a varied preset keeps its dark texels low and its bright texels smooth instead of one mirror value, the `max_metal` cap (0.4 in `agent-hints.json`) may be raised, or Codex layers allowed to take the preset's metal range, once the varied look has been judged on the sheets; it is left at 0.4 for now.

`pc/tests/material_agent_hints_smoke.py` (suite `material_agent_hints_smoke`, with the disc and a rood-studio build) checks the masks with the studio: disjoint, 1430 texels together, the glow only on vein colours, each selection method.

## Proof

`pc/tests/material_agent_test.py` (suite `material_agent`, offline): the mask maths on a synthetic page (coverage, islands, colour numbering, layer masks), the plan schema, the hints (merge, matching, per material, the prompt, the lock, the order).

## What the first trial showed (2026-12-01)

Three weapons, two materials each (Arbalest in Bronze and Iron, Broad Sword in Bronze and Hagane, Hoplite Shield in Bronze and Iron), `gpt-6.1-sol` at medium effort: one call of 17 to 23 seconds each (35 s at high effort), two or three layers a plan, every colour in a layer or listed as unclear.

- It reads the material from the picture and the texture: wood grain, a metal ramp, a leather-brown band; it chooses a sensible preset and separates the bowstring (a thin island) from the bow by island. It states what it cannot tell (cord or wire, leather or metal grip) and marks those layers medium or low.
- It does not find glow. The Hoplite Shield in Iron has lava-like red, orange and yellow veins; Codex called them iron oxide (rusted iron, a plain matte layer) at both efforts and said there is no evidence of glow. A glow is a design decision the 16-colour art does not state.
- Materials are shared: a weapon's page and texture keys are the same in every game material, so the maps a stack bakes for the Bronze palette would show on the Iron one. A plan is per palette, the catalog is not (an engine question, not the tool's).
- The mask maths is exact (the same colour number is one layer, an island split divides the bowstring from the bow); what is approximate is the reading of 16-colour pixel art.

## Shipped: every weapon blade and shield (2026-12-02)

`pc/tools/weapon_materials.py` ran the tool over every weapon blade and shield of the studio's `list` (90 blades, 16 shields: the models of the group `blade` and `shield`; the unnamed `Weapon 70` to `7F` files are not items) in each game material the weapon exists in (first the weapon kind's guess, then the table of "Which pairs exist"), and ships the result so anyone building the game has it with no tool run.

**The pairs.** The pairs are the ones the game can draw (below, "Which pairs exist"): 106 weapons in `pc/assets/materials/weapon_materials.json`, 540 pairs (444 blade, 96 shield). `weapon_materials.py plan WORK` lists them from the studio's `list` and that table, `run WORK` takes every pair through inputs, ask (Codex, up to 8 calls at once), `apply --flat --no-glow` and `sheet` (at most two studios at once, `ROOD_AGENT_CORES` the cores), the state of each pair kept in `WORK/plan.json` so a stop resumes; `contact WORK` makes the review sheets; `keys WORK` asks the game for each pair's palette key (below); `ship WORK` writes the repo files. Yesterday's pairs (Codex's plans reused, not asked again) went through the same `apply --flat`. The first run made 606 pairs by weapon kind (a guess: hafted weapons also in Wood, shields in all seven); the 66 that the table drops were marked `skipped` in the work plan and `ship` replaced the shipped entries and map folders with the 540.

**Which pairs exist (2026-12-04).** The game has no table of the materials an item comes in: an item's material is a field of the item (`vs_main_inventoryBlade.material`, `vs_main_inventoryArmor.material`), and the weapon model takes it through `_loadMaterialPalette` (`game/battle/load_material_palette.zig`: the file's palette `_weaponMaterialPaletteMap[material]`, 0 Iron, 1 Bronze, 2 Hagane, 3 Silver, 4 Damascus, 5 Wood, 6 Leather of the file's seven; material 0 takes palette 0, so it draws as Iron). So "a pair exists" is decided by what the game's data can put in a player's hands. `weapon_materials.py table` reads that from the disc (and `pc/tests/weapon_materials_test.py` derives it again when a disc is there):

- *Seeds, as found.* Every enemy of a zone's enemy table (`MAP/ZONE*.ZND`, `_loadZndEnemies`: a count, 8 bytes of ZUD file each, then a `vs_battle_charInitData` of 0x464 bytes whose weapon and shield carry their `material`; 455 enemies) and every chest (the loot section of `MAP/*.MPD`, `_loadMpdLootSection`: a `vs_battle_loot` with a weapon, a blade and a shield; 144 chests). Enemy weapons (`_dropWeaponRand`) and shields are what a defeated enemy drops, so they are items. Their materials: blades Bronze, Iron, Hagane, Silver and Damascus only (and 0 for a few natural weapons, drawn as Iron); shields Wood, Bronze, Iron, Hagane, Silver and Damascus. The ZUD files' own weapon and shield materials (the model an enemy is shown with, `MENU9.PRG/592C.c`) say the same.
- *The forge.* `_combineBlades` (`src/MENU/MENUC.PRG/168.c`): the result's id is `BLADE.SYD`'s table by the two ids (96 x 96), its material the table by `(first.material - 3)`, first category, `(second.material - 3)`, second category, and nothing else: the result never depends on the weapon's file, so any material the table gives can come out for any result id, but its inputs are materials 3 to 7 (Bronze to Damascus) and its results are 3 to 7 too (a Wood or Leather blade would index before the table). `_combineShields`: ids 17 x 17, materials 8 x 8 by the two shields' materials; it gives Wood, Bronze, Iron, Hagane, Silver and Damascus and never Leather (0, 2). The workshop's material mask (`_workshopMaterials`) is shared with armour, so its Wood and Leather bits say nothing about a blade.
- *Closed over the forge.* Starting from the seeds, every result of any two existing items exists. That gives every blade Bronze, Iron, Hagane, Silver and Damascus, except two whose result id the forge table reaches from one pair of ids only (blade 34, weapon 34, Holy Win: Damascus only; blade 70, weapon 68, Hand of Light: Bronze, Iron and Hagane), and every shield Wood, Bronze, Iron, Hagane, Silver and Damascus.

So no blade exists in Wood or Leather, and no shield in Leather, whatever the file's palettes hold: 51 of the 90 blade files' Wood palette and 48 of their Leather palette are a copy of another of the file's seven (the first trial's Bardysh in Wood, a blown-out white page of 14 colours, was one), where the shields' Leather palette is authored but nothing the game gives uses it. This is the one judgment in the table: a Leather shield from a source the scan does not reach (a scripted gift) would be missing; every route the code has to put an item in the container, its loot, and the forge, is covered. `weapon_materials.py table` rewrites the file (disc needed); `plan` fails for a weapon the file lacks.

**The form.** Catalog entries and derived maps under `pc/assets/materials`, as the shipped metal and roughness maps already are:

- `catalog.json`: one entry for each texture of a model in one game material, `PT-<texture key>-m<model key>-c<palette key>` (`where: weapon_materials`), `match {key, size, clut}`, `object {models: [key]}` and the fallback values (metal 0, roughness 1, specular 0, flat relief). Per palette, so a weapon's Bronze never shows on its Iron (`materials::find_object_match`).
- `<texture key>/@m<model key>-c<palette key>/metal.png` and `roughness.png`: single-channel 8-bit, the weapon's texture's size (at most 62 x 62), no chunk but the pixels. A map that is the default (roughness 255, metal 0 all over) is not written.

**The palette keys are the game's, not rood-studio's.** rood-studio's native loader and the game's own studio give the same weapon in the same material different palette keys (Battle Knife in Bronze: `9a83ec537d` in rood-studio, `b2f0c3a9c6` in the game; every pair differs), and an entry matches the palette key the running game computes. So the entries `apply` bakes in rood-studio would never match a weapon drawn by the game (in the in-game studio: 0 pixels different from no entry at all), and `ship` re-keys every entry and map folder to the key `keys` read from the game's studio (one game process, `studio layers open`, `scope.picture_palette_key`). Two materials of a weapon that share a palette (6 pairs: Wood and Leather of the Circle Shield, Wood and Damascus of the Gastraph Bow and the Lug Crossbow, Wood and Iron of the Sabre Mace, the Summoner Baton and the War Hammer) keep the metal's look (`PRIORITY`). Entries made in rood-studio and installed in a user layer (the first trial's) carry rood-studio's keys and so show in rood-studio only.

**One key in the studio and in play.** A model's palette key (`emissive::object_palette_key`) is the key of the colours its textures index, not of the CLUT's whole 256 entries: a weapon's palette is 48 colours laid in a CLUT row that holds, next to it, the shield's palette and whatever else the game keeps there (zeros in the studio), so a key of the whole row differed from the studio's the moment the weapon was drawn in a room (and with the shield beside it, from one equipment to the next). The extent is the highest palette index of any texture the model draws with that CLUT (`emissive::palette_extent`), the same textures in both. The model key leaves out the texture slot's column too (`pc_model_content_key(..., u_add)`: the game draws a shield in odd weapon slot 1, 64 columns right of a weapon's slot 0, and the studio shows it in an even one). Proof: `pc/tests/weapon_held_smoke.py` (a Short Sword and a Tower Shield in Hagane in play: the polygons carry the entries' variants, the studio's keys are the entries'). Re-key with `keys` then `ship` when either definition changes.

**The stacks ship too (2026-12-05).** Each shipped pair's editable layer stack ships in `pc/assets/materials/stacks/<model key>-c<palette key>/` (the studio's own stack file, `stack.json` and its planes; the base planes are flat values, the masks the tool's own layout; the PNGs are re-encoded small, same pixels), keyed by the game's palette key so the game's studio finds it. The Material layers panel opens it as "shipped"; an edit saves a copy of it into `pc/user/paint/stacks` (the shipped files are never written; the user's stack wins), and "Revert to shipped" removes the copy. `weapon_materials.py ship` writes the stacks with the maps (540 stacks, about 3 MB); `pc/tests/shipped_stacks_test.py` re-bakes a weapon of each game material from its shipped stack and compares the pixels with the shipped maps. The panel's words are `layers.labels` in `studio.json`; `weapon_materials.py regame DIR/work` (after `shipped_stacks_test.py --all --out DIR`, about 45 minutes) adds the entries and maps the game's own bake makes and the ship step lacks: rood-studio and the game cut a few small textures of a model in other boxes, so a content key, and a bake makes only the boxes its process has drawn (599 + 1 entries added 2026-12-05; `ship` alone would drop them, so run `regame` after it). A few shipped maps are ones the game's bake never makes (`pc/tests/shipped_stacks_unbaked.json`, kept: the test fails on any change to that list). `ROOD_SHIPPED_STACKS` moves the shipped stacks alone (else they are under `ROOD_MATERIALS_SHIPPED`'s `stacks/`); the layer tests point it at an empty folder.

**Why these maps hold no art.** A varied preset moves metal and roughness with the texture's brightness (`Vary by texture`), which makes the map a grey copy of the painting's luminance. Shipped maps are baked with `apply --flat`: every layer's metal and roughness are one value (the preset's, lowered to `max_metal` 0.4 for Codex's layers, or a hint's), so a map is the layer's mask times a value: a handful of distinct values (the catalog test allows 12), the segmentation of the painted colours into materials, like the shipped metal masks. No texture, no palette, no render, no colour and no glow ships (`--no-glow` drops Codex's emissive; only hint layers may glow, and none does). What the user's own paint layers show (their own varied maps) is richer; theirs win.

**Below the user's layer.** A user catalog entry replaces a shipped one of the same id and a user map is read before a shipped one, so the user's installed copies of the same pairs (same ids) keep winning; where they have none, the shipped ones show. `find_object_match` indexes object entries that name content-keyed models only (a map of thousands of entries would otherwise be scanned for every polygon of a room).

**Regenerating.** `python3 pc/tools/weapon_materials.py table; ... plan WORK; ... run WORK; ... contact WORK; ... ship WORK` (`ROOD_ARCH=64`, the disc, a built rood-studio, `codex`). Hints (`agent-hints.json`, the Hoplite Shield's gold inlay) apply as ever; `run` bakes against `WORK/_base`, the shipped materials without the weapons' maps and entries (the studio writes only what differs from the game's own materials, so a bake over the shipped weapon maps would leave out every map that already equals one, and `ship` would lose it); a bad pair is re-asked by deleting its `WORK/work/<pair>/plan.json` (or adding a hint) and running again.
