# Over-the-shoulder camera plugin (design, 2026-12-17)

## Why
Some players want a closer, more modern battle view.

This is an optional plugin, `rood.ots_camera`. It is never the default and never changes vanilla play. The owner's decisions are a plugin (2026-12-15) that is off by default and, once enabled, takes over automatically in battle mode (2026-12-17).

## Behaviour
- **Activation.**
  - Plugin disabled (the default): nothing changes.
  - Plugin enabled: entering battle mode eases the camera to a point behind and beside Ashley, looking past his shoulder along his facing. Leaving battle mode eases back to the player's own camera: its yaw, its zoom and the right-stick state.
- **Aim.**
  - With a target picked (targeting sphere, `rood.targeting`'s choice), the view frames Ashley and the target.
  - With no target, it follows Ashley's facing with a lag.
  - The right stick still orbits (yaw and pitch) inside limits and recentres after a delay.
- **During actions.** Attacks, spells and items follow the built-in free camera during actions. The game's own action-camera moves are left as they are, applied relative to the shoulder view. When the action closes, the view returns to the shoulder position without overshoot (same rule as `camera_return_smoke`).
- **Walls (camera collision).** The camera sits close to Ashley, so walls behind him are always near. Camera collision is the mechanism (owner, 2026-12-17); the plugin does not depend on any wall-cutting or see-through mode (those are being reworked).
  - Every frame a sphere is cast from Ashley (the game's look-at) to the eye against the room's own geometry (every enabled room triangle, cut or not). If the eye would be inside or behind a surface, it is pulled in along the line to Ashley, stopping the sphere's radius short of it.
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
- stick orbit limits and recentre delay
- collision: sphere radius (margin) and let-out speed

## Built how
- Lua plugin in `pc/plugins/rood.ots_camera`. It sets the camera through the existing host camera API (`camera_stick` / the RPC camera calls), extended in C only where the API lacks a hook. No game logic goes in the plugin.
- Plugin enable and its options show on Options > Plugins.

## Proof
- `ots_camera_smoke`:
  - plugin off: battle mode is identical to main;
  - plugin on: the view moves behind the shoulder on entering battle mode and returns to the player's yaw and zoom on leaving it;
  - an attack and a kill end at the shoulder view with no overshoot;
  - the eye never ends up inside a wall in a narrow corridor.
- Real-play captures in the owner's settings.
