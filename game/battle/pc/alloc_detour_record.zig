//! Allocating the detour record (D2: 7E05C.s; oracle pc/src/battle_movement.c).
const ai = @import("views_71618");
const c = @import("c_battle_movement");
const orbit = @import("../arena_orbit.zig");

/// orig: vs_battle_aiAllocateOrbitingBossState (pc/src/battle_movement.c)
/// Allocate the arena orbit state and start its cooldown.
pub fn allocDetourRecord(state: *ai.vs_battle_aiState) callconv(.c) void {
    _ = state;
    const record: ?*orbit.ArenaOrbitState = @ptrCast(@alignCast(@import("common").heap.new(c, orbit.ArenaOrbitState)));
    orbit.state().* = record;
    c.vs_core_memoryClearAlignedWords(record, @sizeOf(orbit.ArenaOrbitState));
    record.?.cooldown = 900;
}
