//! The battle AI's navigation grids (the floor grid and the navigation cells): a row of 32 halfword cells a tile row, indexed by the tile.

const psx = @import("common").psx;
const pad = @import("common").pad;

pub const RoomTiles = struct {
    pub fn flags() *?[*][32]u16 {
        return psx.Global(?[*][32]u16, "vs_battle_aiTileFlagMap").ptr();
    }

    pub fn heights() *?[*][32]u16 {
        return psx.Global(?[*][32]u16, "vs_battle_roomNavigationFloorHeights").ptr();
    }
};

/// The flag of a place without a tile, as vs_battle_aiInitializeRoomAiMap marks the grid's places past the room's map: nobody walks or
/// flies onto it.
pub const no_tile: u16 = 0x8000;

/// Tile (x, z) of `grid`; null outside its 32 by 32 tiles, where there is none to read or to mark. (An actor can be moved there: a
/// flight, an event script and Guildenstern's charge are checked against nothing. The original read on in memory, and counted the actor into whatever lay there.)
pub fn tileAt(grid: [*][32]u16, x: anytype, z: anytype) ?*u16 {
    const column: isize = x;
    const row: isize = z;
    if (column < 0 or column >= 32 or row < 0 or row >= 32) return null;
    return &grid[@intCast(row)][@intCast(column)];
}

/// The flags of tile (x, z) in the navigation cells.
pub fn flagsAt(cells: [*][32]u16, x: anytype, z: anytype) u16 {
    return if (tileAt(cells, x, z)) |tile| tile.* else no_tile;
}

/// Tile (x, z) of the floor grid: 0 without a tile, as the grid itself holds past the room's map.
pub fn floorAt(floors: [*][32]u16, x: anytype, z: anytype) u16 {
    return if (tileAt(floors, x, z)) |tile| tile.* else 0;
}

/// The directions blocked from tile (x, z), a bit each, from the room's passage map (`width` by `depth` tiles): all of them where there
/// is no tile.
pub fn blockedFrom(passages: [*]const u8, width: u8, depth: u8, x: anytype, z: anytype) u8 {
    if (outside(width, depth, x, z)) return 0xFF;
    return passages[@intCast(@as(c_int, z) * width + @as(c_int, x))];
}

/// The direction (0 to 7) from a tile to the one `dx`, `dz` tiles away; -1 for the tile itself, and for one that is not beside it (an
/// actor whose place has left the tile he is counted on: in a leap, or outside the map).
pub fn directionTo(dx: c_int, dz: c_int) c_int {
    if (dx < -1 or dx > 1 or dz < -1 or dz > 1) return -1;
    return @as(i8, @bitCast(pad.lookupAt((dz + 1) * 4 + dx + 1).*));
}

/// Whether tile (x, z) lies outside a room of `width` by `depth` tiles. (An actor's tile is kept in bytes: left of or above the map it
/// is one of the last, and a map has at most 32.)
pub fn outside(width: u8, depth: u8, x: c_int, z: c_int) bool {
    return x < 0 or x >= width or z < 0 or z >= depth;
}
