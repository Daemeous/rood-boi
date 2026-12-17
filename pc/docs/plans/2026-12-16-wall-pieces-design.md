# Wall pieces: cutting whole connected walls, only when they're in the way

## Why
Two things are wrong today, and both show in the save room of zone 48, room 4:
- The original game's facing mask cuts walls by camera direction alone, leaving black gaps onto the room's exterior.
- Smart walls, the port's attempt to put walls back, decides group by group from a coarse "in front of the play area" cell count. It hides walls nowhere near Ashley. It splits same-mask groups, so window ledges and frames are left floating. Its result also flips with tiny camera moves.

The owner wants walls to behave by four rules.

## Rules (owner-approved 2026-12-16)
1. **Only cut what's in the way.** A wall is a candidate only if it blocks the line from the camera to Ashley (or to enemies, as see-through already handles), or sits close to that line. A wall off to the side stays, whatever the camera angle.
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
- **Never show the exterior.** Black shells and colour-0 polygons are never drawn. When the eye is outside a kept piece's outward plane, show the piece see-through or by its back faces (`RENDER_SEE_BACK`), never as a black slab.

- **Zoom.** The test uses the camera's actual position and zoom, so moving in brings near pieces into the camera-to-Ashley region. The owner found angle 20 good except for this case: zoomed in, a wall top or beam close to the camera fills the foreground as a dark blurred bar.
  - Pieces within a tunable distance of the camera that cover Ashley or the screen's middle are cut or faded too.
  - This applies even when the angle setting alone would keep them.

The two cut styles remain options, each tunable: a hard cut, or the soft see-through window (radius, softness, opacity, dither).

## Replacing smart walls
Smart walls goes, and the setting migrates to the new behaviour. Its code is culled, not kept beside the new path.

## Proof
- Captures in zone 48 room 4 at the yaws from the investigation (512, 3583, 2560, 1024) and a fine camera-stick sweep (3074 down to 3060):
  - the drawn set changes only when what's in the way changes;
  - no floating ledges;
  - no black-exterior share above the original mask's.
- A smoke test covers all three checks.
- Real-play capture in the owner's settings.
