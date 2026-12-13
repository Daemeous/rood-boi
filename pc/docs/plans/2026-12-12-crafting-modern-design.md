# Crafting plugin: the modern look as the modern Items screen

Follows pc/docs/plans/2026-12-12-crafting-plugin-design.md (the plugin) and its classic redesign. The owner approved the
mockup on 2026-12-12 ("that looks great").

## Why

The classic look became the game's own menu pieces: item lists, the game's stat panels, its sort, sections by kind. The modern
look is still the first pass: one Make list of text rows, an inline "DP -5 PP -18 ..." line, the plugin's own L1 sort, and
Square handing back to the original Combine. The owner wants it to read and behave like the rest of the modern menus, the
way the classic look now reads like the game's.

## Goals

- Crafting under Items > Workshop > Combine looks like the modern Items screen: a list of item rows on the left, the focused
  item's card on the right, the same prompts bar and breadcrumb.
- Sections: a strip under WORKSHOP with **Blades**, **Shields**, **Armor**, **Any weapon**, each with its count, switched with
  L2 / R2 as Items switches its categories.
- Rows as Items rows: the item's icon in its circle, its name (the names font), under it the kind and the step count; a gold
  **STORAGE** tag (in Items' EQUIPPED place) when the route takes a piece from the container.
- The card as Items' card, filled from the predicted result: kind and material line, DP / PP bars, STR / INT / AGL as changes
  (green up, red down, against what the player holds now as today's compare does), RANGE / RISK / damage type, a **ROUTE**
  section listing the steps (as Items' card lists PARTS), the storage need, and "N other routes →" when Right has more.
- Square: the result's class / affinity / type, as Items' Details does. Start: the original Combine (as in the classic look).
- Sort: Select opens the Items screen's sort card in place of the item card: the game's criteria for the section plus
  **Steps** (default, fewest first) and **Name**; it behaves as Items' sort does (focus, confirm, back).
- Confirm: the same card with Requires / Result rows and the After choice (Reassemble / Leave loose; unavailable shown dim
  with its reason); Circle crafts. Done shows the result as today.
- Any weapon: the section lists target types; Circle on one lists its routes ("1 of 2 ready" rows) on the same row style.

## Non-goals

- No change to what crafting does: planner, runner, effects, item safety stay as landed.
- No change to the classic look.
- No change to the modern Workshop tab's own screens or frame (Daemeous's area): the plugin draws inside its own screen.

## Constraints

- Daemeous owns the modern menus (pc/src/ui). Don't change how his screens draw. Reading his theme (fonts, colours, sizes,
  icons) through a new read-only Lua binding is allowed; copying his values into the plugin is not (they would drift).
- Every look value the plugin owns goes in look.lua (data); none hard-coded.
- 4:3 and 16:9, all UI scales the modern menus support; the owner's text settings for proof.
- Tests: the existing craft_screens modern sessions updated to the new look; proof screenshots before landing.

## Approaches

1. **Plugin draws with generic primitives, reading the modern theme** (chosen): the plugin draws rows and the card with
   d.rect / d.fit / d.gradient, styled from the modern theme read through a read-only binding, and the item icons through a
   new read-only primitive that calls the modern menus' own icon drawer. Keeps Daemeous's files untouched apart from what the
   binding needs to reach (a header export at most), and fits the planned move of the modern menus onto the Lua layer.
2. Expose the Items screen's row and card drawers as Lua primitives: closest match, but changes Daemeous's drawing code
   and couples the plugin to its internals while he is working there.
3. Copy the look into look.lua: rejected (values drift from the theme).

## Left to the builder

Exact theme fields to expose, the icon primitive's shape, how Select / Square / Start reach the plugin in the modern
hand-off (today's buttons API), row heights and card layout numbers (from the theme where it has them, else look.lua).
