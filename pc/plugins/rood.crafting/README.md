# rood.crafting

An optional plugin (off by default: Options > Plugins). At a workshop it replaces **Setup > Combine** (the classic menus)
and the Workshop's **Combine** command (the modern menus) with a screen organised around results. Everything it makes is
the game's own combine: each step is the original's single combine on the same records, one effect a tick
(`rood.game.effect`), and a route is checked whole before the first step.

## The screens

As the classic look shows them; the modern look is under The two looks.

| Screen | What it shows |
|---|---|
| **Make** | one section per kind the game's Combine makes (**Blades**, **Shields**, **Armor**: the Items screens' category strip with the section lit, L1 / R1 move between them): the pieces the bag and the container can reach here, each a list row as the game's lists show an item (its icon, material mark, name). The focused row's result is shown by the game's own stat panels (the DP / PP gauges, the class / affinity / type page with Square's page flip, the ORG / EQP numbers: set from the result's record, as the Items and Equip screens set them for a part), and its route in the information band (`A + B + (C + D) -> R`: the pieces joined by `+`, a piece made on the way in parentheses), with the step count and `(Storage, Nx)` when a step needs the container. Each row ends in its number of steps (the game's item-count place), the game's scroll arrows mark rows above and below, and a row with other routes says so under INFORMATION ("N other routes (Right)"; the name stays the item's): Right opens them, Left or Cross closes them. When the lines under INFORMATION have room they also give the pad's controls |
| **Any weapon** | classic: inside every section (R2); modern: the fourth section: pick a type of the section's kind the game can make (Left / Right the material), then every route to it with "N of M ready"; the items still missing are greyed (and what can be made of what you own is said). Circle crafts the steps that are ready |
| **Confirm** | **Requires** (the items a route uses up, `(Storage)` and `, equipped` tagged), **Result**, and an **After** line only when a weapon is taken apart: *Reassemble* (the new blade gets the old grip and gems back, and is equipped if the old weapon was) or *Leave loose*; Left / Right switch it, the last pick is remembered. Circle crafts the whole route |

Pad, classic look (the game's names): Circle selects, Cross goes back, L1 / R1 change the section, Select opens the game's sort
list (its own criteria and By name, and one row more: STEPS, the planner's order, which is the default), R2 opens Any weapon,
Start hands the screen to the original Combine. Square is the game's: it flips the class / affinity / type page. Triangle
closes the menu everywhere.

Pad, modern look:

| Button | Does |
|---|---|
| L2 / R2 | the section: Blades, Shields, Armor, Any weapon (wraps; not on a type's routes); each starts at its top, sorted by Steps |
| Up / Down | the row; Right opens a row's other routes, Left closes them |
| Circle | Make: the result's route (Confirm); Any weapon: the type, then its routes; Confirm: craft |
| Select | the sort card: Steps, the game's criteria for the kind (Category first), Name; Up / Down, Circle applies, Cross or Select closes. An empty section has none |
| Square | Details: the result's class, affinity and type bars, the held part's values as ticks; Square or Cross closes |
| Left / Right | Any weapon's picker: the material; Confirm: the After pick |
| Start | the original Combine |
| Cross | back; from Make and from the Any weapon picker it leaves the screen |

Triangle closes the menu everywhere.

## Files

| File | |
|---|---|
| `main.lua` | the screen hook (`menu.workshop_screen`): state, input, one planner slice or runner effect a tick |
| `screens.lua` | the wording (pure functions the tests call: `route_text`, `confirm_lines`, `compare`) and the draw of each page, handed to the look's file |
| `classic.lua`, `modern.lua` | the draw of each page in the classic look (the game's own menu pieces) and in the modern one (Items' rows and card) |
| `look.lua` | `M.look`: every string and both looks' geometry and styles, plain data |
| `plan.lua`, `run.lua` | the route planner and the route runner |
| `tests/` | Lua tests (`rood.test`): `python3 pc/tests/crafting_smoke.py --only plan_unit`; the live screens: `--only craft_screens`; a large inventory's search: `--only search`; a full bag's route: `--only overflow` |

## The two looks

Classic (modern menus off): the menus' own pieces in the game's 320 x 240 pixels (no text box window: that is the
dialogue's): the heading and the blue list rows by the game's own row emit (`d.menu_item`), its hand, the Items
screens' category strip, the Equip screen's gauges, class / affinity / type page and ORG / EQP numbers, the bag's sort list,
and the words under INFORMATION by the game's information box (`d.information`); only the typography may be upgraded.
In 16:9 the strip and the gauges hold the left edge, the list and the panel the right, as the game's own. Confirm has
no stat panels (its rows take their room). Modern (`modern.lua`): the modern Items screen's look in the modern menus' own theme (colours, text sizes, fonts and margins are the
menus' live ones, so editing the theme changes it), under the Workshop tab. A strip of sections (Blades, Shields, Armor, Any weapon,
each with its count) sits over the rows, which are Items' (an icon in a ring, the name, a sub line of the category and steps, a STORAGE
tag at the right), and the focused result's card sits beside them: its name, DP / PP, STR / INT / AGL as changes, RANGE / RISK and the
damage type, the ROUTE a line a step, the storage it takes and how many other routes it has. Select swaps the card for the sort list,
Square for the class, affinity and type bars. Any weapon's picker lists the blade types with the material on the card; its routes say how
far along each is ("2 of 3 ready"). Confirm lists Requires, Result and the After pick. A word stands in the list's place while the planner
works ("Looking...") or when a section has nothing to make. The footer's prompts and the breadcrumb change with the page. Item and material names, the
class / affinity / type words and the step results all come from the game at run time; nothing of the game's text is in
this folder.

## Searching and running

The list fills while the planner searches: the rows found so far are shown (the focus stays on its row as more come), and
a cue says more are being looked for: dots after the section's heading (classic: the game's title bar), a dimmed
LOOKING and dots at the right of the section strip (modern). "Looking..." stands in the list's place only until the first
rows are found. The search runs a few milliseconds a tick (`look.step_s`), so the menu never stops drawing or answering;
leaving the screen or crafting cancels it. A finished answer is kept by what it was asked of (the bag, the container, the
workshop and the query): opening the screen again with nothing changed lists it at once. What the game's recipes taught
(what two types make, what two materials make of a type) is kept per workshop for the next search.

A route does not stop because the bag is full. Before a fetch (or Reassemble) the bag has no room for, the runner sends
something of that category the route does not use to storage, as Send to storage does: a loose part first, then a whole
weapon or shield that is not worn. The route stops only when the storage is full too ("No room for the blades in the bag
or the storage"), or when nothing but what the route uses is left. Done says how many items went to storage.

Tunables (plain data, read when a search starts): `look.lua`'s `step_s` (the search's time a tick), `slice`, `stream_s` and
`stream_growth` (the first snapshot of the list, and how the wait between snapshots grows), `cue_frames` and `cue_s`;
`plan.lua`'s `M.look` (`max_steps`, `keep`, `budget`, `pump_every`, `cache_entries`, `cache_rows`, `memo_workshops`, ...).
With developer tools on, the Crafting search window shows them as sliders, the last searches' timings, and forgets what was
learned; RPC `lua eval` reads and sets the same tables (`require("plan").look`, `.stats`).
