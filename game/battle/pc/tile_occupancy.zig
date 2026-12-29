//! Tile occupancy counts (D2: 7E05C.s; oracle pc/src/battle_movement.c).
const nav_grid = @import("../nav_grid.zig");
const RoomTiles = nav_grid.RoomTiles;
const psx = @import("common").psx;
const words = @import("../actor_words.zig");

/// orig: tile_occupancy (pc/src/battle_movement.c)
/// Adds `delta` (in steps of 0x400) to the count of the vs_battle_roomNavigationFloorHeights cell under
/// the actor's placement word (0x5C); nothing when vs_battle_aiTileFlagMap is null (the
/// placement is read first, as in the original).
fn tileOccupancy(actor: [*]u8, delta: c_int) void {
    const placement: c_uint = words.tileWord(words.body(actor));
    if (RoomTiles.flags().* == null) return;
    // (an actor outside the map stands on no tile: counted nowhere, coming and going)
    const cell = nav_grid.tileAt(RoomTiles.heights().*.?, @as(u8, @truncate(placement)), @as(u8, @truncate(placement >> 16))) orelse return;
    cell.* = psx.conv(u16, @as(c_int, cell.*) +% (delta << 10));
}

/// orig: vs_battle_aiAddAiTileOccupant (pc/src/battle_movement.c)
/// Counts one more actor on the tile under `actor`.
pub fn addTileOccupancy(actor: [*]u8) callconv(.c) void {
    tileOccupancy(actor, 1);
}

/// orig: vs_battle_aiRemoveAiTileOccupant (pc/src/battle_movement.c)
/// Counts one less actor on the tile under `actor`.
pub fn removeTileOccupancy(actor: [*]u8) callconv(.c) void {
    tileOccupancy(actor, -1);
}
