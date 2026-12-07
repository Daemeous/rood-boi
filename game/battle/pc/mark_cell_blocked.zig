//! Navigation cell blocked mark (D2: 7E05C.s; oracle pc/src/battle_movement.c).
const nav_grid = @import("../nav_grid.zig");
const psx = @import("common").psx;
const v = @import("views_battle_movement");

/// orig: vs_battle_aiMarkAiTileDynamicObstacle (pc/src/battle_movement.c)
/// Marks navigation cell (x, z) of D_800F58B8 blocked (bit 0x400).
pub fn markCellBlocked(x: c_int, z: c_int) callconv(.c) void {
    const grid = v.g.D_800F58B8().* orelse return;
    nav_grid.cell(grid, x, z).* |= 0x400;
}
