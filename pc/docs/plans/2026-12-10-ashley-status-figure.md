# Battle HUD: Ashley's body-part figure as his shaded model

**Status: built (2026-12-10), branch ashley-figure, awaiting landing.** `hud_figure sprite | model | auto`, `pc/src/hud_figure.c`, README "Battle HUD figure", test `hud_figure_smoke.py`. Differences found while building: the game's condition colours are not the spike's (Excellent is teal, not green: crimson, orange, yellow, green, teal from Critical to Excellent), and the limb order is the arm on the viewer's left, the other arm, head, body, legs.

## Intent

The battle HUD's bottom-left figure shows each of Ashley's five body parts (head, body, right arm, left arm, legs) coloured by
its condition: Excellent, Good, Wounded, Damaged or Critical. Today the figure is five low-resolution sprites. The owner wants
Ashley's real model instead, drawn without textures, lit and shaded, with each part tinted by its condition. It should read
at a glance like the sprite, only sharper and more solid: "looks classic, feels modern".

## Decided by the owner (2026-12-10)

- Ashley's own model, untextured, each body part coloured by its condition.
- **Shaded** look: soft key, fill and rim light, with colours saturated enough that yellow and red stay distinct under the light.
  The reference is the spike render `wip/status-figure/poses/poses.png` (not in the repository).
- **Fixed pose**, matching the sprite: Ashley's battle stance, **animation 168, frame 1**. It does not mirror his live animation,
  equipment or facing.

## Decided by me (owner to confirm)

- **An option, not a replacement.** Setting `hud_figure sprite | model`. The default follows the modern-UI switch: modern UI on
  gives `model`, and classic UI keeps the game's sprites (per "classic UI respected"). An explicit value overrides the switch.
- **Colours from the game**, not invented: the condition comes from `vs_battle_getLimbStatus` (already in the `PC_HUD_FIGURE`
  record, `pc/src/hud/hud_bridge.c` `pc_hud_figure`). The base colours come from the game's `vs_battle_limbStatusColors` table,
  with a saturation and lighting adjustment in settings data so the shaded result matches the spike.
- **Parts by bone, not by position.** Each vertex takes its part from the bone it is skinned to, through a bone-to-part table
  stored as data, so the boundaries are clean. The spike split by height, which left ragged shoulders.
- **The pose as data:** the animation id and frame are settings (`hud_figure_pose 168 1`), so the owner can retune without code.
- **Everything else follows the game.** Visibility, slide-in and stance (`stance` in the record) stay the game's decisions. The
  figure appears, moves and fades wherever the sprite would, including under screen fades (the 12-10 HUD-flash fix).

## Constraints

- **Ashley's body only, and always the same.** No equipment meshes (armour changes his mesh in the world, not in the figure), and
  the figure must not change with what he wears.
- **Must not touch the world.** No freezing the world, no actor clone in the game heap, no use of the game's actor slots. The
  modern menus' Ashley tab (`pc/src/ui/ashley_bridge.c`) does all three, which is fine in a menu but not in live battle. The
  figure is built natively from Ashley's model and the animation data, once, and redrawn each frame with only the tints changing.
- **Sharp at any size.** Drawn at the window's resolution, at the sprite's on-screen size and place (`PC_HUD_ANCHOR_LEFT`), with
  anti-aliased edges, at the display rate.
- **Renderer scope.** Vulkan draws the model, and OpenGL keeps the sprites (as with the range disk).
- **Tunable, not hard-coded.** Pose, colours, saturation, light directions and strengths, size and offset all live in settings
  data, the dev tools panel (Graphics, HUD) and the settings RPC.
- **Cost.** Under 0.1 ms GPU at 4K. It is a few hundred triangles.

## Tests and proof

- **A smoke:** enter battle mode, set the limbs' HP through RPC to each condition in turn, and check that each part's pixels take
  that condition's colour. Check that `hud_figure sprite` still draws the game's sprites, pixel-identical to main, and that the
  figure fades with the screen.
- **Real-play captures** at 1080p and 4K with a copy of the owner's settings: all five conditions, during the battle-mode
  slide-in and under a fade.

## Left to the builder

- How the bone matrices for animation 168 frame 1 are obtained: from the game's animation player run natively, or from the
  studio's sequence data.
- Where the pass sits in the presenter, how it is anti-aliased, and the exact light rig (start from the spike's).
- The bone-to-part table: read it from the game if the game has one, otherwise write it as data and check it against all five
  parts.
