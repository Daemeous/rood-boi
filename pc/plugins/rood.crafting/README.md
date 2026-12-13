# rood.crafting

An optional plugin (off by default: Options > Plugins). At a workshop it replaces **Setup > Combine** (the classic menus)
and the Workshop's **Combine** command (the modern menus) with a screen organised around results. Everything it makes is
the game's own combine: each step is the original's single combine on the same records, one effect a tick
(`rood.game.effect`), and a route is checked whole before the first step.

## The screens

| Screen | What it shows |
|---|---|
| **Make** | one section per kind the game's Combine makes (**Blades**, **Shields**, **Armor**: the Items screens' category strip with the section lit, L1 / R1 move between them): the pieces the bag and the container can reach here, each a list row as the game's lists show an item (its icon, material mark, name). The focused row's result is shown by the game's own stat panels (the DP / PP gauges, the class / affinity / type page with Square's page flip, the ORG / EQP numbers: set from the result's record, as the Items and Equip screens set them for a part), and its route in the information band (`A + B + (C + D) -> R`: the pieces joined by `+`, a piece made on the way in parentheses), with the step count and `(Storage, Nx)` when a step needs the container. Each row ends in its number of steps (the game's item-count place), the game's scroll arrows mark rows above and below, and a row with other routes says so under INFORMATION ("N other routes (Right)"; the name stays the item's): Right opens them, Left or Cross closes them. When the lines under INFORMATION have room they also give the pad's controls |
| **Any weapon** | inside every section (R2): pick a type of the section's kind the game can make (Left / Right the material), then every route to it with "N of M ready"; the items still missing are greyed (and what can be made of what you own is said). Circle crafts the steps that are ready |
| **Confirm** | **Requires** (the items a route uses up, `(Storage)` and `, equipped` tagged), **Result**, and an **After** line only when a weapon is taken apart: *Reassemble* (the new blade gets the old grip and gems back, and is equipped if the old weapon was) or *Leave loose*; Left / Right switch it, the last pick is remembered. Circle crafts the whole route |

Pad (the game's names): Circle selects, Cross goes back, L1 / R1 change the section, Select opens the game's sort list (its own
criteria and By name, and one row more: STEPS, the planner's order, which is the default), R2 opens Any weapon, Start hands the
screen to the original Combine. Square is the game's: it flips the class / affinity / type page. Triangle closes the menu
everywhere.

## Files

| File | |
|---|---|
| `main.lua` | the screen hook (`menu.workshop_screen`): state, input, one planner slice or runner effect a tick |
| `screens.lua` | the wording (pure functions the tests call: `route_text`, `confirm_lines`, `compare`) and the draw of each page in both looks |
| `look.lua` | `M.look`: every string and both looks' geometry and styles, plain data |
| `plan.lua`, `run.lua` | the route planner and the route runner |
| `tests/` | Lua tests (`rood.test`): `python3 pc/tests/crafting_smoke.py --only plan_unit`; the live screens: `--only craft_screens` |

## The two looks

Classic (modern menus off): the menus' own pieces in the game's 320 x 240 pixels (no text box window: that is the
dialogue's): the heading and the blue list rows by the game's own row emit (`d.menu_item`), its hand, the Items
screens' category strip, the Equip screen's gauges, class / affinity / type page and ORG / EQP numbers, the bag's sort list,
and the words under INFORMATION by the game's information box (`d.information`); only the typography may be upgraded.
In 16:9 the strip and the gauges hold the left edge, the list and the panel the right, as the game's own. Confirm has
no stat panels (its rows take their room). Modern: the modern menus' dark panels and label font, centred. Item and material names, the
class / affinity / type words and the step results all come from the game at run time; nothing of the game's text is in
this folder.
