//! Navigation cell occupied mark (D2: 7BDD4.s; oracle pc/src/battle_movement.c).
const nav_grid = @import("../nav_grid.zig");
const psx = @import("common").psx;
const v = @import("views_battle_movement");

/// orig: vs_battle_aiReserveAiDestinationTile (pc/src/battle_movement.c)
/// Marks navigation cell (x, z) of D_800F58B8 occupied (bit 0x80).
pub fn markCellOccupied(x: c_int, z: c_int) callconv(.c) void {
    const grid = v.g.D_800F58B8().* orelse return;
    nav_grid.cell(grid, x, z).* |= 0x80;
}
