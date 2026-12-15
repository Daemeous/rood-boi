# A game-wide data layer: what a mature modding layer does, what rood-boi lacks (design survey)

Status: survey, 2026-12-15; the owner's answers to section 5 are applied (section 6). No product code. Estimates are
agent time.

The owner wants a game-wide Lua and data layer like the modding layer of another community native port of a PS1 game.
Its modding guide (manifest, data, assets, scripting, events, Lua API, tools, editor, versioning) and its architecture
notes were read for this survey. It is GPL-3.0-or-later and rood-boi is CC0, so only **designs** are taken: no code, no
text, no file of its game data; credit for the design ideas in section 1 goes to that project's author. VS-NativePort (CC0, its `origin/main` 4b7495a7e) is the other source: it has already converted much
of Vagrant Story's content to JSON, CSV and glTF, and its schemas can seed ours. Nothing listed in its `THIRD_PARTY.md`
is used.

Related: the event scripts design (`pc/docs/plans/2026-12-15-event-scripts-as-data-design.md`, branch `event-data`),
`pc/docs/Extensions.md`, `pc/docs/ContentCatalogs.md`, `lighting/README.md`, `pc/docs/plans/2026-12-04-t22-native-saves.md`,
`pc/docs/plans/2026-12-14-enemy-spawn.md`, `pc/docs/PS1_Ties.md`.

## 1. The reference modding layer as design principles

Restated in our words, as rules we could adopt. Each one ends with what it would mean for us.

1. **The engine knows nothing it can learn from data.** Behaviour that depends on a particular thing (a character, a
   weapon, a map) is a key in that thing's data file, not a branch in code. *For us: the rule we already hold for
   tunables, extended to content.*
2. **A mod is a folder plus a manifest.** The manifest has an id (which is also the namespace), a semantic version,
   dependencies, optional dependencies, conflicts, ordering hints, and flags that say "runs scripts" and "changes
   gameplay". A mod carries data and Lua only, never native code. *For us: this is our plugin already, minus the data
   half and the gameplay mark.*
3. **A mod's files mirror the game's data tree.** A mod puts a file at the same relative path as the game's file it
   affects, so "what does this mod touch" is a directory listing. *For us: a plugin's `data/` folder mirrors the
   generated content tree.*
4. **Each file kind says how layers combine.** Three verbs: *replace* (the last layer's file wins whole; pictures,
   models, sounds), *patch* (every layer applies in order; per-thing files such as one item), *merge* (JSON trees
   combined by key). Whole replacement of a structured file must be declared in the manifest, and two declared
   replacements of one path are a conflict, not a silent winner.
5. **One generic JSON merge.** Objects merge by key, recursively; `null` deletes a key. Arrays of records merge by a key
   field (a per-file table names it, else `id` or `name`), with directives to insert before or after a record, or to
   remove one. Arrays of plain values replace whole unless an append, prepend or remove directive is used. Directive
   keys never reach the result. A broken patch is skipped with a log line; the others still apply. The log counts what
   each patch changed. A value with a readable form and a fixed-point twin drops the twin when only the readable one is
   patched, so stale copies cannot hide an edit.
6. **"extends".** A new thing may name an existing thing and hold only its differences, resolved after all layers, with
   cycles and missing parents refused by name.
7. **Names, not numbers, with namespaces.** Every item, weapon, character, flag, sound, message and menu is a name
   `namespace:Name`. The base game has its own namespace; a mod's namespace is its id. Short names resolve in the
   writer's namespace first, then the base, then a unique match; ambiguity is an error. A file at a base thing's path
   patches it; any other file adds a thing in the mod's namespace, so two mods never collide. Internal numbers are
   assigned deterministically at load and never written anywhere, except where an original byte table still needs one.
8. **Saves hold names.** Flags, items and the active story are saved by name. A save made with a mod that is gone
   loads, dropping what nobody declares with a log line. A save records the mods it was made with (id, version,
   gameplay mark) and the engine version; a save from a newer engine is refused; old save formats convert once, with a
   backup and a read-back check.
9. **Load order: later wins.** One registry decides, at start, which mods are active and in what order: identity
   clashes, version ranges, disabled state, dependencies and conflicts (repeated to a fixed point), then a sort by
   dependencies, the player's order, a priority, and the id. New mods start **off**, so a fresh install plays as the
   original. The player's order is a small file the mods screen writes.
10. **"Gameplay change" is declared.** A mod that changes rules, balance or story says so; looks-only mods do not. The
    mods screen and the save list show it. Some files (looks-only keys of a character) are exempt by rule.
11. **Gentlest means first.** The documented ladder: event handlers, then script layers that wrap a function by name,
    then data merges, then an explicit API between mods, and last whole replacement. The gentler, the better mods stack.
12. **One event bus.** Named events with typed fields; each field is marked read-only or mutable, each event cancellable
    or not. Handlers run by priority, then load order. A faulting handler is removed and logged; the event goes on. The
    game only builds an event when someone listens, so no mods means no change. Mods name their own events in their
    namespace. There is a published catalogue of game events (boot, new game, load, save, tick, map load and room
    enter, item pickup and use, damage, death, spawn, flag set, menu open, cutscene start and end, input action).
13. **Script layers.** A mod's Lua at the path of a game Lua file runs after it in its own environment and can wrap a
    named function, chaining across mods.
14. **Every data file can describe itself.** A top-level description for modders that loaders ignore.
15. **An in-game editor writes into a mod.** Create a mod from the editor, place objects (triggers, spawns, pickups) on
    the current map, save: the editor writes the mod's data files, text and flag declarations and a generated script
    region it owns, keeping hand-written code outside the region. Reload applies the change in place, keeping the
    player's state.
16. **Hot reload by kind.** Text reloads at once; scripts rerun next frame; data reparses and the map reloads in place;
    files read only at start say so.
17. **Versioning promises.** One engine version, semver with stated meaning: major breaks what a mod sees (a file
    format, a key's meaning, a Lua signature, an event), minor adds, patch fixes. Mods state the minimum engine they
    need; the engine refuses mods it cannot honour and shows why.
18. **The game's own content is extracted from the player's disc on first start** into a tree beside the executable,
    versioned so a stale tree is regenerated. *Theirs differs from ours here: their repository holds the base game's
    data and English text. Ours never will (section 3, M1).*
19. **Stories.** A mod can add a separate campaign beside the main one, chosen at New Game and saved by name. *Noted,
    not proposed.*
20. **Mods carry tests** that tools run inside the live game.

## 2. Gap table

"Today" is main at 9fc8ac7b3 plus the event-data design. "Seed" is what VS-NativePort's `origin/main` offers
(schemas under `Native/Content/schemas/`, pipeline notes under `Docs/pipeline/`). VS-NativePort generally uses CSV tables
with a JSON Schema per table, stable string ids plus a `legacy_id` column, layered compilation (base, patch, mod roots)
and refusal on bad references. Our existing catalog schemas already follow their shape.

| Kind | rood-boi today | Missing | Seed from VS-NativePort |
|---|---|---|---|
| Items (all) | `items.json` catalog generated from the disc (`pc/catalogs/local`): names and help as hex glyph bytes, category bounds; one override folder (`ROOD_CATALOG_OVERRIDES`); `rood.game.item_catalog`, `rood.game.inventory` | stable names; per-item definition (kind, stats, pickup rules); plugin layers; readable text | `catalogs/items/items.schema.json` (id, display_name, legacy_id 1..511, kind) |
| Weapons and blades | blade stats live in item records the game builds; workshop result templates in `workshop-recipes.json` | equipment templates as data (base stats, class, affinity, range, damage type); grip and gem slots | `Docs/pipeline/EQUIPMENT_TEMPLATES.md`, `WEAPONS_AND_ARCHETYPES.md`; `wep-model.schema.json` for the model |
| Armour | as blades: records and workshop templates | armour templates as data | same equipment-template notes |
| Gems | names in the item catalog only | gem definitions (stats, affinities) | equipment-template notes (gems are a kind in their items table) |
| Enemies and bestiary | cross-zone spawn table built from the disc at first use (`enemy_spawn.c`, 78/78 entries); RPC `spawn_enemy`; nothing in data | bestiary and enemy kinds as data; archetypes (body, weapon, shield, animations) by name; spawn records; "seen" state from saves | `catalogs/enemies/bestiary`, `enemy-kinds`, `enemy-source-bindings`, `actor-archetype.schema.json`; Combat Lab presets |
| Rooms and maps | room browser list built from the disc at run time (`room_catalog.c`); per-room lighting packs (generated, authored, user layers by stable item id); `room_settings` keys | room gameplay as data (placements, environment, minimap, sound records); zone and room names by id | `catalogs/world/zones`, `zone-rooms`, `field-locations`, `rooms/room*.schema.json`, `areas/area-map.schema.json` |
| Doors | door table read live for warps; door scripts become documents `door-ZZZ-RR-N` in the event design | door records as data (destination, arrival cell, lock and key) | `room-gameplay` `doors`, `door_scripts` |
| Chests and loot | none | containers and battle loot as data | `room-gameplay` `containers`, `loot` |
| Flags and story state | flag indices in `story.json` (committed: indices only); saves keep indexed script flags | a flag registry with names; plugin flags beyond the original's bits; saves by name | none found; flag names would be ours |
| Events and scripts | the event design: typed JSON documents, id-addressed patch layers (base, plugin, user), `rood.event`, RPC `event` | (designed, phases E0-E8) | `events/event-script.schema.json`, their opcode catalog (E0 converts it) |
| Dialogue and text | item names and help as hex; `gim_text_pack.py` writes game text to `pc/build`; dialogue markup codec designed (E1) | one text table by key for every string (dialogue, items, menus, help); patches by key | `strings.schema.json`, `Docs/pipeline/TEXT.md` |
| Sounds and music | none in data (the original driver; audio work is deferred to the end) | sound and music registry by name; replacement files | `audio-bank.schema.json`, `audio-stream.schema.json` |
| Effects | T24 effect plugins and particles; emitter and prefab JSON; post presets | effect packages as data (timelines, emitters, sprites) | `effects/effect-package.schema.json` |
| Menus | `rood.menu` pages and actions, menu extension kinds (`menu.item_action`, `menu.workshop_screen`, ...), Options > Plugins; modern menus in C++ | menus described as data (the plugin direction's components, bindings, actions) | none |
| Shops and workshops | Vagrant Story has no shops. Workshops: `materials.json`, `workshop-recipes.json` catalogs; `rood.crafting` plugin | names instead of slot formulas; plugin layers | `catalogs/menu/combination-*` (already mirrored), `catalogs/items/materials` |
| Abilities (break arts, spells, chain and defence abilities) | learning thresholds (`break-art-learning.json`, `battle-ability-learning.json`), status rules and timings | the actions themselves as data (costs, power, hits, targets, effects) | `catalogs/battle/actions`, `action-hits`, `action-categories` |
| Characters and models | Model Studio, material layers keyed by texture content, actor materials, `assets/studio/names.json` | named characters as data (model, animations, look keys); model replacement by name | `shp-model`, `wep-model`, `animation-set`, `actor-animation` schemas (glTF) |
| Textures | materials keyed by texel hash (`pc/assets/materials`), painting workflow; textures still addressed in the 1024 x 512 space (T5) | textures as named assets; replacement by name, any size | `Docs/pipeline/IMAGES.md`, `zone-textures` |
| Fonts | the `ui_text` font setting, MSDF text; the fonts folder and per-role picker are planned | fonts from plugins; the picker | `font.schema.json` (the game's own glyph font) |
| Settings | `settings.cfg`, `rood.settings` with schema kinds and plugin settings; look data (`assets/ui/*.json`, `theme.json`) | settings defaults from plugin data layers | none |
| Translations | none | a language as a text layer; font fallback per script | none |

Data packs that already layer (lighting, materials, post presets, prefabs, emitters, looks) live in their own folders
with their own settings keys (`lighting_packs`). None of them can ship inside a plugin yet.

## 3. The mechanisms rood-boi lacks

Each fits the plugin system we have. None replaces it: a plugin stays one folder with one manifest, one sandbox, one
Options > Plugins row, and its hot reload.

### M1. The content tree: generated from the player's disc, never committed

Today three ad hoc places hold disc-derived data: `pc/catalogs/local` (catalogs, first start), `pc/build/events`
(planned), and tables built in memory on first use (`room_catalog.c`, `enemy_spawn.c`).

Decision (owner, Q1): one root per user, shared across builds and worktrees: `$XDG_DATA_HOME/rood-boi/content` on Linux (default
`~/.local/share`), `%LOCALAPPDATA%\rood-boi\content` on Windows, `~/Library/Application Support/rood-boi/content` on
macOS; `ROOD_CONTENT` overrides it, and tests always use a temp root. Inside it, content is keyed by disc identity and
content format: `<root>/<disc id>/<format>/` with its own `manifest.json`. The disc id is the executable's name plus the
first 12 hex digits of its sha256 (`SLUS_010.40-…`), so different discs and regions never collide. The format is the
codec and schema version set (`v1`), so builds of different ages each keep their own tree instead of re-importing over
each other. Writers take a lock file in that folder, and documents are written atomically. The manifest records per document its source file and sha256, and the codec
and schema versions. Folders by kind: `catalogs/`, `events/`, `rooms/`, `enemies/`,
`text/`, later `models/` and `textures/`. The importer is host code. It runs from `build_boot.py`, and at startup when the
manifest is missing or stale, exactly as event design D3 says. Everything is checked by round trip where an encoder
exists. `pc/catalogs/local` moves under it.

**Committed:** schemas, catalogs of facts we author (opcode tables, track categories, field roles), and the name tables
(M3, owner Q2). **Never committed:** anything decoded from the disc, including its text.

### M2. A generic layered data engine (merge and patch)

Host C++ (content loading, not game logic), one implementation used by every kind:

- **Layers, lowest first:**
  1. base (the content tree);
  2. the shipped `pc/assets` defaults where a kind has them;
  3. each enabled plugin's `data/` folder, in plugin load order;
  4. the user layer `pc/user/data/` (what editors save).

  Mirroring rule: `<plugin>/data/catalogs/items.json` patches `content/catalogs/items.json`.
- **Verbs per kind**, declared in one committed table: *replace* for binary assets, *merge* for JSON trees, with record
  keys per file. Kinds that need a richer patch vocabulary register their own patcher on the same layer stack. The event
  documents' `rood.event-patch` (set, insert_after, delete, text, by instruction id) becomes the first such patcher:
  the event design's D4 layer order is exactly this stack.
- **Merge rules:** section 1, items 5 and 6, written fresh for us. Objects merge by key and `null` removes. Record arrays
  merge by key, with `$before`, `$after` and `$remove`. Value arrays use `$append` and `$remove`. Whole replacement
  needs a manifest entry, and a conflict disables the later plugin with a reason on Options > Plugins. Patches carry the
  base sha256 where addressing depends on it (event documents).
- **Refusal, not fallback.** A bad patch is skipped and named in the log. A missing base refuses the feature that needs
  it; it never reads zeros.
- **Lua:** `rood.data.get(path)` returns the read-only effective document; `base(path)` the base;
  `patch(path, tree)` adds a plugin layer from code (dynamic patches); `on_change(path, fn)` listens for changes. RPC
  `data {get | patch | save | reload | revert | list | layers}` shows which layer set each field.
- **Hot reload:** a changed `data/` file reloads like a changed code file. The engine re-merges only the affected kinds
  and tells their owners, which reapply at a safe point (catalogs at once, events at the next script load, rooms on
  re-entry).
- `ROOD_CATALOG_OVERRIDES` is deleted: the user layer replaces it.
- **Translations later, not ruled out (owner, Q7).** Text is addressed by key (dialogue lines by document and line id;
  catalog strings by field), so a language can be a plugin text layer on the same stack, and text documents keep each
  line's markup in one value a layer can replace. D0 must not merge text by position or bake the one language into
  ids.
- **JSON everywhere (owner, Q8).** Every table is JSON on the one merge engine; VS-NativePort's CSV tables come in
  through a converter (`pc/tools`), never as a second format the game reads.

### M3. A namespaced name registry and resolver

- **Form:** `<namespace>/<kind>.<name>`. This uses rood's existing separator: `rood.registry` ids are already
  `<plugin id>/<name>`, and plugin events are `my.plugin/event`.
  - The base game's namespace is a reserved word, `vs` proposed.
  - A plugin's namespace is its id. An example is `my.plugin/item.rusted-falchion`.
  - Short names resolve like the reference layer's: the writer's namespace, then `vs`, then a unique match; otherwise an
    error.
- **Where the names come from (owner, Q2):** a committed table of our own ids, seeded from VS-NativePort's string ids
  per table (`learning.whistle-sting`), so the two ports stay readable to each other. The tables hold identifiers only,
  never dialogue or other game text, and are the same for every disc region.
- **Numbers stay private.** Each base name maps to its original number (`legacy_id`). Plugin-added things get numbers
  assigned deterministically from the active plugin set, above the original ranges, only where game code still indexes
  arrays. Plugins may add things beyond the original tables (owner, Q4): the owner's T12 decision lifts the heap
  capacity by default and keeps the original size as a test profile for exact comparisons. Still bound by fixed tables, and listed so: (1) numbers the compiled bytecode must carry, since an event
  argument holds only its operand's bits (a flag, an item or an event file number above that width cannot be written
  into a script until E-VM's typed operands); (2) the game's fixed-length arrays indexed by number, the state flags
  (`vs_main_stateFlags`) and the item records, until D4 widens them; (3) runtime slots that are not tables (17 actor
  slots per room). Everything else a plugin adds gets a fresh number from the registry.
- **Shape:** the resolver is host C with a small Zig-visible lookup (`pc_name_to_id(kind, name)`), so game logic stays
  Zig and never parses strings in a hot path. Lua sees names only. The registry is rebuilt when plugins change, like
  `rood.registry`.

### M4. Name-based saves

Save JSON v1 (T22) stores indexed flags and catalog item ids. A v2 adds:

- flags, items, equipment templates, learned abilities, bestiary progress and the room cache saved **by name**;
- a `plugins` record listing each active plugin's id, version and gameplay mark;
- the build's data API version.

Decision (owner, Q3): saves move to v2 by name. Loading v1 converts once, with a backup and a read-back check, as T22
already does for card images. A save that names a thing no active layer declares loads without it and says so in the
log and the save list. A save made with a gameplay plugin that is now off (owner, Q5): loading warns, names the plugin,
and lets the player choose between turning it back on and loading without it. This is also the identity
T17 needs: a save state that refers to content by name can outlive a build.

### M5. Plugin data and the gameplay mark

New manifest fields:

- `data` (default `true` when a `data/` folder exists);
- `gameplay` (rules, balance or story);
- `replace` (paths replaced whole);
- `conflicts`.

A plugin with `gameplay` true is `optional` and off by default, which is the rule already followed for gameplay QoL.
Options > Plugins shows the mark and what each plugin's data touches, as a file list from M2. The existing lighting,
materials, post, prefab and emitter packs become plugin data kinds, so one plugin can ship a look, a lighting pack and a
patch. `lighting_packs` becomes the order of those plugins. The look stays exactly what it is with no plugins.

### M6. A game event catalogue

`rood.on` exists, but the core emits only `tick`, `frame`, `plugin.*`, `registry.changed`, `hud.*`, input buttons and a
few menu and cutscene hooks. Add game events with fields marked mutable or cancellable:

- `game.new`, `game.load`, `game.save`;
- `room.enter`, `room.leave`;
- `battle.start`, `battle.end`;
- `enemy.spawn`, `enemy.defeat`;
- `item.pickup`, `item.given`;
- `chest.open`;
- `flag.set` (by name);
- `cutscene.start`, `cutscene.end`;
- `event.instruction` (event-design anchors);
- `damage` (cancellable and mutable, gameplay plugins only).

Events are emitted from Zig through one host call. They are built only when a handler exists, so vanilla pays nothing.
Mutations go back through the game's own logic as effects, as menu actions already do.

### M7. Editors that save into a plugin

The cutscene editor (E5), the lighting editor, the Material windows and the fixture editor all save to user layers
now. Add "Save to plugin": pick or create a plugin folder under `pc/user/plugins/`; the editor writes its patch to that
plugin's `data/` at the mirrored path. The editor owns only what it generated. Reload is the existing hot reload.

### M8. Versioning promise

The manifest's `api_version` already exists; give it a stated meaning, covering data formats and events as well as Lua.

| Change | Major | Minor |
|---|---|---|
| A schema's key or meaning | yes | |
| A Lua signature | yes | |
| An event's fields | yes | |
| An added key, kind, function or event | | yes |

Each schema keeps its own `schema_version`. Plugins state a minimum; Options > Plugins shows why a plugin is refused.

## 4. Phased roadmap

Ordered by overlap with current work and low-hanging fruit. Each phase lands on its own with tests for touched paths,
within the 20-minute landing budget, plus the Windows build. Estimates are agent days.

| # | Phase | Contents | Overlap | Est. |
|---|---|---|---|---|
| D0 | **Content root and layer engine** | M1: the content root and manifest, `pc/catalogs/local` moved. M2: the merge engine, plugin `data/` and the user layer, `rood.data`, RPC `data`, `ROOD_CATALOG_OVERRIDES` deleted. The existing catalogs are its first clients. | the event design's D3 and D4 use it instead of building their own; land D0 before or with E1/E3 | 3-4 |
| D1 | **Event scripts first** | the event design's E0-E3 as planned. `pc/build/events` becomes `content/events`, and `rood.event-patch` becomes a registered patcher on M2. Then E4-E5. | the event-data branch | +0.5 over the event plan's 12.5 |
| D2 | **Training room: enemies and rooms as data** | Converters for the bestiary, enemy kinds and archetypes, and room gameplay records: placements, doors, containers, loot. They are seeded from VS-NativePort's schemas and are read-only at first; the spawn table reads them instead of the disc. A training-room preset format after Combat Lab's (room, enemies by name, passive or aggressive, Ashley's kit), and the training room as an optional plugin reached from Workshops (owner, Q6). | `enemy_spawn.c`; the combat plugins order | 5-6 |
| D3 | **Presence ships as a plugin** | E7a/E7b ship as the shipped plugin `rood.presence`. Its data is `data/looks/presence.json` instead of `pc/assets/looks`, with per-scene keys anchored to instruction ids. At the same time the lighting, post, prefab and emitter packs become plugin data kinds (M5). | the event design's E7 | +1 for packaging; +2 for the pack migration |
| D4 | **Names and name-based saves** | M3: the registry and resolver, names for items, enemies, rooms and flags. M4: save v2 with the v1 migration and the plugin record. M5: the gameplay mark. | T12 (capacity lifted by default; the original size kept as a test profile) and T17 (stable identity for save states) | 5-7 |
| D5 | **Game events** | M6: the catalogue, emitted from Zig, built only when someone listens | the targeting plugin and the training room | 2-3 |
| D6 | **Text by key, then translations** | One text table from E1's lossless markup: dialogue, item names and help, menus. Patches by key. A language becomes a plugin text layer. The font picker lands here. | E1 codec; the text-default work | 3-4 |
| D7 | **De-PS1 T5/T8 riding along** | T5: textures named by asset id make texture replacement by name a plugin data kind. T8: once 2D is records, menus become data (the plugin direction's components). The data-layer share only is estimated here; T5 and T8 are their own tracks. | T5, T8 | 2-3 on top |
| D8 | **Abilities, equipment and effects as data** | Actions and hits, equipment templates, effect packages (T24) | T24 | 6-8 |
| D9 | **Editors save into plugins** | M7 across the cutscene, lighting, material and fixture editors; M8 written down | all the editors | 2 |

Critical path to something the owner can touch: D0 → D1 (E0-E5). D2 and D3 can start once D0 and E3 land. D4 should not
wait long: every content kind added before it carries numbers, which later need migrating.

Every question is answered (section 6).

## 5. Questions for the owner

- **Q1. The content root.** Should it be `pc/build/content` (beside the build, regenerated per build tree) or a per-user
  data folder, so release builds and several build trees share one import?
- **Q2. Vanilla names.** Commit a table of our identifier strings (for example VS-NativePort's ids, such as
  `item.broad-sword`), or derive names from the disc's text at import and never commit them? A committed table is stable
  across disc regions and readable in code review. Derived names keep every trace of game text out of the repository,
  but they differ between the US and PAL discs.
- **Q3. Save v2.** May game saves move to names (flags, items, progress), converting v1 once with a backup?
- **Q4. Plugin-added things.** Should plugins be able to add new items, enemies and flags beyond the original's tables?
  How many depends on the T12 heap-capacity decision, which is still open.
- **Q5. Gameplay plugins in saves.** When a save was made with a gameplay plugin that is now off, should loading warn,
  refuse, or load and drop?
- **Q6. The training room.** Should it be stock (reached from Workshops) or an optional plugin? It counts no kills or
  drops either way.
- **Q7. Translations.** Are they in scope, as plugin text layers?
- **Q8. Data format for tables.** Stay JSON everywhere (one merge engine), or also accept VS-NativePort's CSV tables
  for big catalogs (recipes, actions)? The proposal is JSON, with a converter for their CSV.

## 6. Answers (2026-12-15)

- **Q1, the content root (owner):** a per-user folder shared across builds and worktrees, not `pc/build/content`:
  XDG data dir on Linux, `%LOCALAPPDATA%` on Windows, a `ROOD_CONTENT` override, temp roots in tests; keyed by disc
  identity and content format (M1).
- **Q2, vanilla names (owner):** a committed table of our own ids, seeded from VS-NativePort's ids, with no dialogue
  text in it. Name tables (event design N1) are unblocked.
- **Q3, saves (owner):** v2 by name, converting v1 once with a backup.
- **Q4, plugin-added things (owner):** yes. T12 decided: the heap capacity is lifted by default and the original size
  stays as a test profile for exact comparisons. Plugins may add items, enemies and flags beyond the original tables;
  what is still bound by fixed tables is listed in M3.
- **Q5, gameplay plugins in saves (owner):** warn and let the player choose.
- **Q6, the training room (owner):** an optional plugin.
- **Q7, translations (owner):** later; D0 must not rule them out (M2).
- **Q8, table format (owner):** JSON everywhere, with a converter for VS-NativePort's CSV.
- **Presence once its plugin is enabled (coordinator's rulings):** it applies to every scene with a 0x70 grey aimed at
  actors, one figure or several, with a per-scene opt-out; whole-scene greys (target 1) and background ones (target 2)
  keep the classic look (event design D10).
