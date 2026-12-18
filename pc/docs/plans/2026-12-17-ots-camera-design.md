# Over-the-shoulder camera plugin (design, 2026-12-17)

## Why
Some players want a closer, more modern view.

This is an optional plugin, `rood.ots_camera`. It is never the default and never changes vanilla play. The owner's decisions are a plugin (2026-12-15) that is off by default and, once enabled, takes over automatically in battle mode (2026-12-17); since 2026-12-18 it is on whenever the plugin is enabled, the weapon drawn or not (no battle-only option).

## Behaviour
- **Activation.**
  - Plugin disabled (the default): nothing changes.
  - Plugin enabled: the camera eases to a point behind and beside Ashley, looking past his shoulder along his facing, his weapon drawn or sheathed. Turning the plugin off (or the first-person view) eases back to the player's own camera: its yaw, its zoom and the right-stick state.
- **Aim and the right stick** (owner, 2026-12-18: "looks and behaves like a modern OTS camera for an RPG", with free orbiting).
  - The right stick orbits the camera freely round the shoulder: yaw all the way round, the tilt between `pitch_min` and `pitch_max`. The rate is damped (`turn_smoothing`), so it builds and settles without snaps. The camera stays where the player leaves it.
  - Recentre: once the stick has been idle `recentre` seconds and Ashley moves, the camera swings back behind him (or toward the enemy he last struck, which also applies standing) at most `recentre_speed`, eased by `lag`. It never recentres while he faces round toward the camera beyond `recentre_arc` (running at the camera turns nothing), so it never swings round in front of him. `recentre` 0 turns it off; R3 recentres at once. As it eases in, the camera swings behind him.
  - Movement is relative to the camera, as the game's always is. The camera no longer chases his facing every frame, so a held direction no longer turns him round with it: the held-direction yaw latch of the first fix is gone. With the recentre on he runs a wide curve at its speed, as in modern RPGs.
  - Framing: the camera sits to the side (`offset`, 70: Ashley on the third line of a 4:3 view) and looks slightly down (`pitch`). L3 (unused by the game) swaps the shoulder, eased over `swap_time`.
- **During actions.** Attacks, spells and items follow the built-in free camera during actions. The game's own action-camera moves are left as they are, applied relative to the shoulder view. When the action closes, the view returns to the shoulder position without overshoot (same rule as `camera_return_smoke`).
- **Walls (camera collision).** The camera sits close to Ashley, so walls behind him are always near. Camera collision is the mechanism (owner, 2026-12-17); the plugin does not depend on any wall-cutting or see-through mode (those are being reworked).
  - Every frame a sphere is cast from a point above Ashley (his look-at raised by the shoulder height: above a step's riser, which a cast from his hips always met) to the eye against the room's own geometry (every enabled room triangle, cut or not). If the eye would be inside or behind a surface, it is pulled in along that line, stopping the sphere's radius short of it; the view's direction stays, so Ashley keeps his place in the frame.
  - In the field the view hangs from Ashley himself, not the game's look-at, which stops at the room's camera bounds and follows him up a step late.
  - Where a wall cuts the arm shorter than `closest`, the arm rises (within `lift`) until it reaches it, as fast as the arm lets out, so Ashley never fills the view.
  - The pull-in is immediate and the let-out eased, so the view never clips and never pops back.
  - The sphere's radius (the margin) and the let-out speed are tunables.
- **Off-screen.** Menus, cutscenes, events, the targeting sphere's own camera and photo mode suspend the plugin and hand back to them.

## Tunables
All settings live in the plugin's own options, the dev panel and RPC:
- shoulder side (right / left / follow target)
- distance, height and side offset
- field of view
- look-ahead
- ease times in and out
- stick turn speed and smoothing, the tilt's limits
- recentre delay, speed, arc and smoothing (`lag`); shoulder swap time
- keep Ashley framed (`frame_margin`: the view turns toward him where a wall brings the eye close or the orbit turns it round him)
- collision: sphere radius (margin), let-out speed, lift, closest

## Built how
- Lua plugin in `pc/plugins/rood.ots_camera`. It sets the camera through the existing host camera API (`camera_stick` / the RPC camera calls), extended in C only where the API lacks a hook. No game logic goes in the plugin.
- Plugin enable and its options show on Options > Plugins.

## Proof
- `ots_camera_smoke`:
  - plugin off: battle mode is identical to main;
  - plugin on: the view moves behind the shoulder (sheathed and in battle mode) and returns to the player's yaw and zoom when the plugin is turned off;
  - an attack and a kill end at the shoulder view with no overshoot;
  - the eye never ends up inside a wall in a narrow corridor;
  - zone 9 room 18's corners and steps, sheathed and drawn: the eye never nearer Ashley than 100 units, never behind a room surface, the view turned no faster than the recentre with the stick idle (no swing round in front of him), Ashley about the third line, Ashley in the frame, and no jump but a collision pull-in.
- the right stick's orbit moves the view and it stays; the tilt stops at its limits; R3 recentres; the recentre waits for the stick's idle delay and turns no faster than its speed; L3 swaps the shoulder smoothly.
- Real-play captures in the owner's settings.
