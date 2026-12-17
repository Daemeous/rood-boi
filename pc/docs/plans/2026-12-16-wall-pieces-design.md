# Wall pieces: cutting whole connected walls, only when they're in the way

## Why
Two things are wrong today, and both show in the save room of zone 48, room 4:
- The original game's facing mask cuts walls by camera direction alone, leaving black gaps onto the room's exterior.
- Smart walls, the port's attempt to put walls back, decides group by group from a coarse "in front of the play area" cell count. It hides walls nowhere near Ashley. It splits same-mask groups, so window ledges and frames are left floating. Its result also flips with tiny camera moves.

The owner wants walls to behave by four rules.

## Rules (owner-approved 2026-12-16)
1. **Only cut what's in the way.** A wall is in the way if it blocks the line from the camera to Ashley (or to enemies, as see-through already handles), or sits close to that line, or hides the play space around him: the floor within a tunable radius of Ashley, by more than a tunable share of it in view. A wall off to the side that hides none of that stays, whatever the camera angle.
   - Revised 2026-12-17 after the owner's play in zone 48 room 4: near blocks framing the view hid half the room around Ashley without covering his body, so the first wording kept them.
2. **Cut whole pieces, never parts of them.** Everything attached to a cut wall goes with it: ledges, frames, trims, the wall's top. Nothing floats. Pieces come from connectivity: triangles that share edges belong to one piece.
3. **Never show the black void.** A cut that would open the room onto its exterior is not made. Fade the piece instead (the soft see-through window), or draw its back faces. Never draw the black shell.
4. **The angle is a strength setting, not the trigger.** `gameplay_walls_angle` sets how eagerly a piece that is in the way gets cut.

## Approach
- **Build the pieces.** At room load, weld room triangles on their integer vertices and union-find on shared edges.
  - Only union groups the mask can cut. Skip floors (low byte 0xFF), black shells (0x8000) and 0x1100-hidden groups.
  - Keep pieces apart where two walls meet at a corner. Join only faces that are near-coplanar or adjacent.
- **Find the candidates.** A candidate is a piece the original mask, narrowed by the angle, would cut.
- **Cut only what's in the way.** A candidate is cut or see-through only if a triangle of it lies in the region between the camera and Ashley (or an enemy) and is nearer than him. Otherwise it stays solid.
  - Keep hysteresis and fades per piece.
  - Drop the cover-cell rule.
- **The play space.** The floor within `gameplay_walls_play_radius` (768) of Ashley's feet is rasterised with its depth. Any piece the mask cuts whose faces lie nearer than that floor over more than `gameplay_walls_play_share` (0.04) of it is in the way too, clear again below 0.7 of that share.
- **Never show the exterior.** Black shells and colour-0 polygons are never drawn. When the eye is outside a kept piece's outward plane, show the piece see-through or by its back faces (`RENDER_SEE_BACK`), never as a black slab.

- **Zoom.** The test uses the camera's actual position and zoom, so moving in brings near pieces into the camera-to-Ashley region. The owner found angle 20 good except for this case: zoomed in, a wall top or beam close to the camera fills the foreground as a dark blurred bar.
  - Pieces within a tunable distance of the camera that cover Ashley or the screen's middle are cut or faded too.
  - This applies even when the angle setting alone would keep them.

The two cut styles remain options, each tunable: a hard cut, or the soft see-through window (radius, softness, opacity, dither).

**Fading (owner, 2026-12-17).** The owner wants something between the game's angle culling and a noisy hole around the character: walls that fade. With `gameplay_walls_see_through` (what `gameplay_walls smart` now migrates to) a piece in the way is not cut: the whole piece fades over time to `gameplay_walls_see_whole` (0.35) and a soft-edged window around Ashley takes it further, to `gameplay_walls_see_opacity`. No dither by default. The room shows through a faded wall, so a near block no longer opens onto the black outside. The vanilla default stays the game's cut.

**Mounts (owner, 2026-12-17).** In the owner's play, things on walls were left standing in the air when their wall went: the hanging lamp of zone 48 room 4's save room, and the saws and saw rack on the wall of the workshop in zone 42 room 0. Both are room groups, not model objects:
- The lamp (groups 34 and 71, mask 7) hangs from a bracket of its wall (group 17, the same mask) and touches it without sharing an edge, so the edge weld left it a piece of its own. When the wall's piece was cut, the lamp was not in the way and stayed.
- The saws (group 30) and the saw rack (group 31) have a cut mask of their own (241), but the wall they hang on (groups 15 and 42) is one the mask never cuts. That wall vanishes because it is drawn only from its front, and the camera is behind it. With the angle below 45 the saws were kept, so they stood in front of the black outside.

The rule: a mount is a piece no larger than `gameplay_walls_mount_size` (384) across, with no surface within `gameplay_walls_mount_gap` (16) below its lowest points, and within `gameplay_walls_mount_distance` (32) of a larger wall. On another piece's wall, the mount joins that piece and is cut or faded with it; its own mask and faces then decide nothing. On a never-cut wall, the mount keeps that wall's face and goes while the eye is behind it. That holds see-through or not, since nothing is left to see it against.
- Only pieces mount: groups the game gave a cut mask. Furniture is built never cut and keeps its place: benches, barrels, crates, and the lantern standing on a barrel by the workshop's saws.
- The lantern on the barrel is a never-cut group standing on a never-cut barrel. The game drew both in front of the black too. It is free-standing furniture by this rule, so it is left alone.

## Replacing smart walls
Smart walls goes, and the setting migrates to the new behaviour. Its code is culled, not kept beside the new path.

## Proof
- Captures in zone 48 room 4 at the yaws from the investigation (512, 3583, 2560, 1024) and a fine camera-stick sweep (3074 down to 3060):
  - the drawn set changes only when what's in the way changes;
  - no floating ledges;
  - no black-exterior share above the original mask's.
- A smoke test covers all three checks.
- Real-play capture in the owner's settings.
