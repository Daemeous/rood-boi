# Content catalogs

## Where catalogs live

The game generates each catalog from the player's disc on first start, into the
per-user content root's `catalogs/` folder:

| Platform | Content root |
| --- | --- |
| Linux | `$XDG_DATA_HOME/rood-boi/content` (default `~/.local/share/rood-boi/content`) |
| Windows | `%LOCALAPPDATA%\rood-boi\content` |
| macOS | `~/Library/Application Support/rood-boi/content` |

`ROOD_CONTENT` overrides the root. Under it, `<disc id>/v1/` is one content tree:
the disc id is the executable's name and the first 12 hex digits of its sha256,
and `v1` the content format. Every build and worktree of one user shares it,
and its `manifest.json` records each generated file's disc sources and their
sha256. The files are never committed because they come from the original disc.
Generation uses the normal game asset reader and works with a disc image or the
extracted tree (`ROOD_ASSETS=files`). Remove a catalog file to regenerate it at
the next startup.

Catalogs are read through the data layers (`pc/docs/Extensions.md`, "Data
layers"). A partial file at the same relative path patches the generated base:

- `pc/assets/data/catalogs/<name>.json`, shipped defaults;
- `<plugin>/data/catalogs/<name>.json`, from each enabled plugin, in load order;
- `$ROOD_USER_DATA/catalogs/<name>.json` (default `pc/user/data/catalogs/`), the
  player's own.

Fields merge by key. The game checks the catalog against the rules below
after each layer. A layer after which it fails (a value out of range, an
unknown field, a `null` that removes a required field), or a file that is not
valid JSON or repeats a key, is skipped and named in the log, for example
`rood: data: catalogs/status-timings.json: skipped user: <file>:
timings.timing.poison-pulse: expected an integer in 1..255`; the game starts
without it. Only a generated base that fails the rules stops the game at
startup. A base that does not parse, or whose disc files changed (their
sha256 in the manifest), is generated again. Restart the game after editing.

## Event scripts

The same tree's `events/` folder holds every event script of the disc as a document
(`rood.event-script`, [schema](../assets/schemas/events/event-script.schema.json)):
`evt-NNNN` for each `EVENT/NNNN.EVT` with a script, `room-ZZZ-RR` for a room's entry
script, `door-ZZZ-RR-N` for its door scripts and `subroutine` for BATTLE.PRG's
built-in one. Instructions use the opcode catalog's names
(`pc/assets/events/opcodes.json`), each with a stable id (its byte offset in the
original, `i01a4`) that branches use. Dialogue is lossless markup, and content
numbers are names (`vs/flag.story-step`, or a numeric fallback such as
`vs/flag.0x82`; `pc/assets/names/vs/`). The game imports them at startup when a
manifest entry is missing or stale. It publishes a document only when it compiles
back to the disc's exact bytes. A script that fails is named in the log
(`rood: events: ...`). The game started with `--events-import` imports them all again
and exits nonzero when any fails.

The game runs every script from its document, never from the disc's bytes. When it
reaches an event file, a room's entry script or a door script, it reads the
document through the data layers and compiles it into the place the script runs:
the 6,144-byte script buffer for event files and entry scripts (an entry script when
the room loads), and the script's own place in the room's door section for a door
script (as long as the disc made it, and never past the section). BATTLE.PRG's
subroutine is compiled at startup and again as each event starts, so plugin and user
layers apply; a layer that breaks it is dropped and named, and the game does not start
without a base that compiles. A script whose document is missing, does not parse, does
not compile or does not fit is refused: the log says `rood: event <id> refused:
<reason>`, none of the script runs, and the event ends the way every event ends (the
field camera back, the actors released). Nothing is cut to fit. A layer file that
changes which document it is (its `schema`, `id` or `kind`) is skipped and named in
the log.

Rood Studio started without a disc or extracted tree reads no catalogs: item
names and help are empty there until the game has the disc.

## Battle status timings

`status-timings.json` is generated from the verified original executable.

The [JSON Schema](../assets/schemas/catalogs/battle/status-timings.schema.json)
accepts patch files at its root. Use the schema's `#base` anchor to validate a
complete catalog. Values count eligible status updates, which occur when the
living actor's vitals counter reaches a multiple of 60. Durations accept 0–255.
Poison and regeneration pulse intervals accept 1–255 and also drive AI planning.

Put a partial `catalogs/status-timings.json` in a data layer to replace selected
fields. Here is an example patch with an authored test value.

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

Place an optional `catalogs/status-rules.json` in a data layer, with the
fields to override in the `rules` object. A plugin can patch any subset of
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

An optional `catalogs/items.json` in a data layer can replace individual
fields. The `fields`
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

In a data layer's `catalogs/materials.json`, set individual `material.<id>.strength`, `.intelligence`, or `.agility`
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
