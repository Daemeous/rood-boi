//! Navigation cell blocked mark (D2: 7E05C.s; oracle pc/src/battle_movement.c).
const nav_grid = @import("../nav_grid.zig");
const RoomTiles = nav_grid.RoomTiles;
const psx = @import("common").psx;

/// orig: vs_battle_aiMarkAiTileDynamicObstacle (pc/src/battle_movement.c)
/// Marks navigation cell (x, z) of vs_battle_aiTileFlagMap blocked (bit 0x400).
pub fn markCellBlocked(x: c_int, z: c_int) callconv(.c) void {
    const grid = RoomTiles.flags().* orelse return;
    if (nav_grid.tileAt(grid, x, z)) |tile| tile.* |= 0x400;
}
