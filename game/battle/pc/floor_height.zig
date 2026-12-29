//! Floor height of a tile (D2: 7B5DC.s; oracle pc/src/battle_movement.c).
const nav_grid = @import("../nav_grid.zig");
const psx = @import("common").psx;
const pad = @import("common").pad;

/// orig: vs_field_groundHeightFlagsAtTile (pc/src/battle_movement.c)
/// Raw floor height of tile (x, z) from the grid cached at scratchpad 0x3BC
/// (64-byte rows of 16-bit cells): sign((cell & 0x3FF) << 6) minus
/// (cell & 0x1C00) >> 3.
pub fn floorHeight(x: c_int, z: c_int) callconv(.c) c_int {
    const cell: c_uint = nav_grid.floorAt(pad.nav.floors.?, x, z);
    const shifted: c_int = @bitCast(cell << 22);
    return (shifted >> 16) -% @as(c_int, @bitCast((cell & 0x1c00) >> 3));
}
