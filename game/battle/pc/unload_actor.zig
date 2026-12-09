//! Unloading one actor (D2: 7E05C.s; oracle pc/src/actor_cleanup.c).
const ai = @import("views_71618");
const c = @import("c_actor_cleanup");
const v = @import("views_actor_cleanup");
const psx = @import("common").psx;

/// orig: vs_battle_aiFreeActorAiState (pc/src/actor_cleanup.c)
/// Releases an actor node's hold on the navigation data: its bit in
/// vs_battle_aiAttributeActorMask, other actors' target ids, the grid record's actor slots and
/// (for nodes flagged 1 or 4) its AI state, its bit in the grid's busy mask
/// and, for types 0xAC and 0xAD, the data block at vs_battle_aiArenaOrbit. Nothing
/// without a grid (vs_battle_aiTileFlagMap).
pub fn unloadActor(node: *ai.vs_battle_actor) callconv(.c) void {
    if (v.g.vs_battle_aiTileFlagMap().* == null) return;
    const id: c_uint = @bitCast(node.id);
    if (@as(u8, @truncate(node.allegiance)) & 0x14 != 0) v.g.vs_battle_aiAttributeActorMask().* -%= @as(c_uint, 1) << @intCast(id & 31);
    const states = v.g.vs_battle_aiActorAiStates();
    var peer: ?*ai.vs_battle_actor = @ptrCast(@alignCast(v.g.vs_battle_actors()[0]));
    while (peer) |p| : (peer = @ptrCast(p.next)) {
        const other: *ai.vs_battle_aiState = @ptrCast(@alignCast(states[@as(c_uint, @bitCast(p.id))].?));
        if (@as(c_uint, @as(u8, @bitCast(other.target16))) == id) other.target16 = 0x10;
    }
    const grid = v.g.vs_battle_aiRoomAiState().*.?;
    var slot: usize = 4;
    while (slot > 0) {
        slot -= 1;
        if (@intFromPtr(grid.registered[slot]) == @intFromPtr(node)) grid.registered[slot] = null;
    }
    if (@as(u8, @truncate(node.allegiance)) & 5 == 0) return;
    const state = states[id];
    c.vs_battle_aiFreeActorNavigationOverride(id);
    c.vs_battle_aiReleaseActorAiReservations(state);
    if (id == 0) return;
    const bit = (@as(c_uint, 1) << @intCast(id & 31)) & grid.engagedActorMask;
    if (bit != 0) {
        grid.engagedActorMask = @truncate(@as(c_uint, grid.engagedActorMask) -% bit);
        grid.engagedActorCount -%= 1;
    }
    node.commandFlags &= 0xfc;
    if (state != null) {
        c.vs_battle_aiResetActorAwarenessIndicator(state);
        c.vs_battle_aiUnlinkEngagedActor(state);
        c.vs_main_freeHeap(state);
        states[id] = null;
    }
    const kind = node.subType;
    if (kind == 0xac or kind == 0xad) {
        const data: ?*anyopaque = v.g.vs_battle_aiArenaOrbit().*;
        v.g.vs_battle_aiArenaOrbit().* = null;
        c.vs_main_freeHeap(data);
    }
}
