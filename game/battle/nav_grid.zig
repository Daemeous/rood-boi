//! The battle AI's navigation grids (the floor grid and the navigation cells): a row of 32 halfword cells a tile row, indexed by the tile.

const psx = @import("common").psx;

pub const RoomTiles = struct {
    pub fn flags() *?[*][32]u16 {
        return psx.Global(?[*][32]u16, "vs_battle_aiTileFlagMap").ptr();
    }

    pub fn heights() *?[*][32]u16 {
        return psx.Global(?[*][32]u16, "vs_battle_roomNavigationFloorHeights").ptr();
    }
};

/// The cell of tile (x, z) in `grid`. The row is not bounds-checked, as the game's was: x past 31 reads on into the next rows.
pub fn cell(grid: [*][32]u16, x: anytype, z: anytype) *u16 {
    const flat: [*]u16 = @ptrCast(grid);
    return &flat[@as(usize, @bitCast(@as(isize, z) *% 32 +% @as(isize, x)))];
}
