//! Navigation cell occupied mark (D2: 7BDD4.s; oracle pc/src/battle_movement.c).
const nav_grid = @import("../nav_grid.zig");
const RoomTiles = nav_grid.RoomTiles;
const psx = @import("common").psx;

/// orig: vs_battle_aiReserveAiDestinationTile (pc/src/battle_movement.c)
/// Marks navigation cell (x, z) of vs_battle_aiTileFlagMap occupied (bit 0x80).
pub fn markCellOccupied(x: c_int, z: c_int) callconv(.c) void {
    const grid = RoomTiles.flags().* orelse return;
    if (nav_grid.tileAt(grid, x, z)) |tile| tile.* |= 0x80;
}
