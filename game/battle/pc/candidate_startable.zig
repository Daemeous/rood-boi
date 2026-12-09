//! Whether a candidate action can start now (D2: 73580.s; oracle pc/src/battle_movement.c).
const ai = @import("views_71618");
const c = @import("c_battle_movement");
const v = @import("views_battle_movement");
const psx = @import("common").psx;

/// orig: vs_battle_aiCanExecuteActionCandidate (pc/src/battle_movement.c)
/// Whether candidate action `candidate` can start now (weight, threshold
/// against the room value at vs_battle_aiRoomAiState + 0x18, availability, target
/// engagement, distance and range, relation and model flags). The original
/// calls vs_gte_rsqrt on the distance and discards the result; the call is
/// kept for its GTE side effects.
pub fn candidateStartable(state: *ai.vs_battle_aiState, candidate: *v.actionCandidateEntry) callconv(.c) c_int {
    const target: usize = psx.getBits(candidate, "targetId");
    if (psx.getBits(candidate, "weight") == 0) return 0;
    const room = v.g.vs_battle_aiRoomAiState().*.?;
    if (room.readinessLevel < psx.getBits(candidate, "threshold")) return 0;
    if (c.vs_battle_aiIsActionCooldownReady(state, candidate) == 0) return 0;
    const limit: c_int = @bitCast(state.tbl.t.distances[target]); // target < 16
    if (v.g.vs_field_gimmickInstances()[target] != null) {
        if (0x19000 < limit or state.flag13 != 0 or c.vs_battle_aiHasNearbyEnemy(state, @intCast(target)) != 0) return 0;
    }
    const distance: c_int = @bitCast(candidate.distanceSquared);
    const relation: c_int = @bitCast(state.tbl.t.targets.bits32[target]);
    if (distance < limit) return 0;
    _ = c.vs_gte_rsqrt(distance);
    const range: c_int = @as(i16, @bitCast(psx.getBits(candidate, "range")));
    if (range > 0 and psx.getBits(candidate, "flag1") != 0 and
        limit < @as(c_int, @bitCast(@as(c_uint, @bitCast(range)) *% @as(c_uint, @bitCast(range))))) return 0;
    if (relation >= 0) return 0;
    const model: c_uint = @as([*]u8, @ptrCast(v.g.vs_actors_actorRecords()[0].?))[0xa];
    if (model & 7 != 0 or (model & 0x18) == 8) return 0;
    if ((psx.getBits(candidate, "flag2") | @as(c_uint, @bitCast((relation >> 2) & 1))) == 0) return 0;
    if ((psx.getBits(candidate, "flag3") | @as(c_uint, @intFromBool(((relation >> 27) & 1) == 0))) == 0) return 0;
    return 1;
}
