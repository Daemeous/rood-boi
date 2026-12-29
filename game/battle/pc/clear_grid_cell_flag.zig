//! Navigation grid cell flags (D2: 7BDD4.s; oracle pc/src/actor_cleanup.c).
const nav_grid = @import("../nav_grid.zig");
const RoomTiles = nav_grid.RoomTiles;

/// orig: vs_battle_aiReleaseAiDestinationTile (pc/src/actor_cleanup.c)
/// Clears bit 7 of the grid's cell (x, z): halfwords from vs_battle_aiTileFlagMap, 32 per
/// row; nothing without a grid. Outside the grid there is no tile to mark.
pub fn clearGridCellFlag(x: c_int, z: c_int) callconv(.c) void {
    if (RoomTiles.flags().*) |grid| {
        if (nav_grid.tileAt(grid, x, z)) |tile| tile.* &= 0xff7f;
    }
}
