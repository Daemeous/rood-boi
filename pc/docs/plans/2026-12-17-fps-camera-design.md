# First-person camera plugin (design, 2026-12-17)

## Why
The owner wants to walk and fight from Ashley's eyes with his body visible: a full-body first-person view. It is an optional plugin, `rood.fps_camera`, off by default. It follows the over-the-shoulder plugin (`rood.ots_camera`, pc/docs/plans/2026-12-17-ots-camera-design.md) and shares its camera hook, its hand-off rules and its collision.

## Behaviour
- **Activation.**
  - Plugin disabled (the default): nothing changes.
  - Plugin enabled: a toggle (a bindable button, and an option for "always") switches the field and battle views to first person.
  - Menus, cutscenes, events, the targeting sphere's own screens and photo mode suspend it and hand back.
- **The eye.**
  - The eye sits on Ashley's head: the head bone's world position plus a tunable forward and up offset. It looks along the view's own yaw and pitch.
  - **The head is hidden.** Head and hair polygons are culled for the player's own model in this view only. Shadows and reflections still use the whole model.
  - **The body is visible.** Arms, weapon, shield, torso and legs draw as normal, so looking down shows his body and his attacks are seen from his eyes.
  - **Comfort.** The eye follows the head bone's motion through a stabiliser: tunable bob amount, roll removed by default, and smoothing. This lets animations read as real without making the player sick.
- **Control.**
  - The right stick (or mouse) turns the view, with yaw and pitch limits.
  - The left stick walks relative to the view. Ashley's body turns to the view's yaw with a tunable lag, so turning the head doesn't snap the body.
  - Uses the existing host stick controls; it never reverts to the original analog code.
- **Fighting.**
  - Battle mode stays the game's.
  - The target is chosen from what the view centres on, using `rood.targeting`'s auto-pick (nearest enemy to the view's centre within the battle sphere's reach). This is my call, and it can be revisited.
  - The battle sphere, target row and leader still draw.
  - During an attack, spell or item, the eye stays on his head and the game's own action-camera moves are not applied. When the action ends, control returns.
- **Collision and near plane.**
  - The eye is kept out of geometry by the same sphere cast as the over-the-shoulder camera, from the body's centre to the eye.
  - A shorter near plane in this view stops nearby walls and his own arms clipping.
- **Walls.** No wall cutting is needed. The view is from inside the room, so the cutaway mask is off in this view, as in the game's own first-person look mode.

## Tunables
All tunables live in the plugin's options, the dev panel and RPC:
- eye offset (forward and up)
- field of view
- near plane
- bob amount
- roll on/off
- smoothing
- body-turn lag
- yaw and pitch limits
- turn speed
- collision radius
- the toggle binding

## Built how
- Lua plugin `pc/plugins/rood.fps_camera` on the shared host camera hook from the over-the-shoulder work.
- C additions where needed:
  - the head bone's world transform per display image (display-rate smooth);
  - per-model polygon hiding for the player's head (by bone, not by index);
  - a view-relative walk input.
- No game logic goes in the plugin.

## Proof
- `fps_camera_smoke`:
  - plugin off: views are identical to main;
  - plugin on:
    - the eye follows the head bone at display rate;
    - head polygons are hidden and the body is drawn;
    - walking goes where the view points;
    - an attack keeps the eye on his head and returns control afterwards;
    - the eye is never inside a wall;
    - menus and cutscenes suspend the view.
- Real-play captures in the owner's settings:
  - walking a corridor;
  - looking down at his body;
  - an attack;
  - a kill;
  - the hand-off to a menu and back.
