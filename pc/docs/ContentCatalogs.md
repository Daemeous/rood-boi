# Content catalogs

## Battle status timings

On first game startup, the game generates `pc/catalogs/local/status-timings.json`
from the verified original executable. This uses the normal game asset reader and
works with a disc image or the extracted tree (`ROOD_ASSETS=files`). The generated
file stays local because the defaults come from the original disc. Set
`ROOD_CATALOGS` to use a different base directory. Remove the local file to
regenerate it from the disc at the next startup.

The [JSON Schema](../assets/schemas/catalogs/battle/status-timings.schema.json)
accepts patch files at its root. Use the schema's `#base` anchor to validate a
complete catalog. Values count eligible status updates, which occur when the
living actor's vitals counter reaches a multiple of 60. Durations accept 0–255.
Poison and regeneration pulse intervals accept 1–255 and also drive AI planning.

Set `ROOD_CATALOG_OVERRIDES` to a directory containing a second
`status-timings.json` to replace selected fields for a playthrough. Restart the
game after editing. Each file has a 8,191-byte limit. Here is an example patch with an authored test value.

```json
{
  "schema_version": 1,
  "table": "status-timings",
  "timings": {
    "timing.poison-pulse": 1
  }
}
```

Lua plugins can call `rood.game.status_timings()` to get a read-only table keyed
by timing ID with the effective counts. The query returns `nil` during plugin
initialization if the startup import has yet to run. Use it from a game event
or tick hook.

## Battle status rules

The game generates `status-rules.json` beside the timings catalog. It reads the
applicability masks from the verified executable and the limb rules from
`BATTLE/BATTLE.PRG`. The [JSON Schema](../assets/schemas/catalogs/battle/status-rules.schema.json)
defines the authoring format. The base requires all 104 fields.

Each `status.N` uses the original effect ID, from 0 through 31.
`subject-mask` selects the bits checked against immunity and current status,
`replacement-mask` selects existing statuses to replace, and `blocking-mask`
selects statuses that prevent application. Masks are unsigned 32-bit integers.
Each `limb.N`, from 0 through 3 in battle limb order, has an `injury-status`
effect ID and an `expiry-mask` used when the limb recovers.

Place an optional `status-rules.json` in `ROOD_CATALOG_OVERRIDES`. Set
`schema_version` to 1 and `table` to `status-rules`, and include the fields
to override in the `rules` object. A mod directory can override any subset of
catalogs. Lua plugins can read the resulting fields with
`rood.game.status_rules()`.

## Break Art learning

`break-art-learning.json` contains 40 kill thresholds imported from the verified
executable. Keys use `weapon.N.art.M` with weapon category modulo 10 and a
zero-based art index from 0 through 3. Category 0 is bare hands. The catalog
feeds kill counting, unlock checks, and the classic and modern menu counters.

The [JSON Schema](../assets/schemas/catalogs/battle/break-art-learning.schema.json)
accepts a partial `thresholds` object in an override. The base requires all
40 fields. `rood.game.break_art_learning()` returns the effective thresholds.
The placeholder actor name has its own verified text range and is independent
of threshold overrides.

## Battle ability learning

`battle-ability-learning.json` contains the 22 total-kill thresholds imported
from the verified executable. Each `ability.N` key uses its original zero-based
progression index, from 0 through 21. Battle reward checks, chain and defense
progress, and both abilities menus use the effective threshold.

The [JSON Schema](../assets/schemas/catalogs/battle/battle-ability-learning.schema.json)
accepts a partial `thresholds` object in an override. The base requires all
22 fields. Lua plugins can read the thresholds with
`rood.game.battle_ability_learning()`.

## Item names and help

`items.json` is generated from the verified item name and help assets and the
eight inventory category boundaries in BATTLE. Item IDs and help indices keep
their existing numbering. Classic menus and equipment name copies use the
encoded catalog strings directly. Modern menus and Lua decode the same strings.

An optional `items.json` in `ROOD_CATALOG_OVERRIDES` can replace individual
fields. Keep `schema_version` at 1 and `table` set to `"items"`. The `fields`
object accepts `name.<item id>` (a 24-byte lowercase hexadecimal record),
`help.<help index>` (a lowercase hexadecimal string ending in byte `e7`), and
`category-end.<category index>` (an exclusive item-ID boundary). Each hex pair
represents one glyph or control byte. Keep the stock control operands when
editing a template. The complete base has 512 names, 679 help entries and
eight strictly increasing boundaries.

Lua plugins can query `rood.game.item_catalog("names")`, `"help"`, or
`"category_ends"` for read-only tables indexed from zero. Inventory queries use
the same effective item names. Authored names stored on individual weapons
remain part of the saved inventory.

## Materials and workshop access

`materials.json` is generated from the verified executable and workshop
overlay. It contains each material's signed strength, intelligence and
agility additions for a combine result, and each workshop's allowed
materials. The current room's workshop ID selects the mask for classic setup,
modern workshop, and Lua combine previews.

Use `table: "materials"` and `schema_version: 1` in an override file.
Set individual `material.<id>.strength`, `.intelligence`, or `.agility`
fields in `fields`. A `workshop.<id>.material-mask` uses bits 1 through 7
for material IDs. Workshop 0 is the outside-workshop sentinel and has mask 0.
Lua plugins can read the effective fields with `rood.game.material_catalog()`.
The original record's other bytes have no gameplay readers. Class, affinity
and durability values remain on individual equipment records.

## Workshop recipes

`workshop-recipes.json` contains the workshop's three ordered pair matrices,
three material matrices and result templates. It is generated from the
verified blade, shield and armor recipe files on first start. Classic and
modern Combine and the player preview use the same calculation.

Use `<kind>.pair.<slot>` to change a result row and
`<kind>.material.<slot>` to change a resulting material. The input order
matters. In the formulas below, A and B are the first and second inputs, and
material and category are their numeric IDs.

| Kind | Pair slot | Material slot | Pair slots | Material slots | Result rows |
| --- | --- | --- | ---: | ---: | ---: |
| blade | `A.id * 96 + B.id` | `(A.material - 3) * 500 + A.category * 50 + (B.material - 3) * 10 + B.category` | 9216 | 2500 | 96 |
| shield | `A.subId * 17 + B.subId` | `A.material * 8 + B.material` | 289 | 64 | 17 |
| armor | `(A.subId - 16) * 65 + B.subId - 16` | `A.material * 128 + (A.category - 2) * 32 + B.material * 4 + B.category - 2` | 4225 | 1024 | 81 |

Use `<kind>.result.<row>.<field>` for individual template fields such as
`blade.result.14.strength`. The result row supplies the item identity
directly for blades and with a 126 offset for shields and armor. Studio
uses the blade and shield model fields for its labels. The schema lists
the editable fields. `rood.game.workshop_catalog()` returns the effective
fields as a read-only table.
