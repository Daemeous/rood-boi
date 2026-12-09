//! Recording and scoring action candidates (D2: 73C84.s, 73B0C.s, 7C4F4.s; oracle pc/src/battle_helpers.c).
const ai = @import("views_71618");
const psx = @import("common").psx;
const c = @import("c_battle_helpers");
const v = @import("views_battle_helpers");
const action_flags = @import("../action_flags.zig");

/// orig: vs_battle_aiCacheFallbackActionCandidate (pc/src/battle_helpers.c)
/// Remembers the first candidate for each action slot (word 1: bits 0-2 and
/// 3-4 pick the slot bit) whose action info (halfword at 0xE) has flag 0x40,
/// up to 16 entries copied to the list at vs_battle_aiFallbackCandidates. The slot bit is set
/// even when the list is full.
pub fn recordCandidate(candidate: *align(1) v.actionCandidateEntry, info: *const v.vs_action_t) callconv(.c) void {
    const bit = @as(c_uint, 1) << @intCast(@as(c_uint, psx.getBits(candidate, "row")) *% 4 +% psx.getBits(candidate, "column")); // at most 7 * 4 + 3
    if (action_flags.of(info) & 0x40 == 0 or v.g.vs_battle_aiFallbackSlotMask().* & bit != 0) return;
    v.g.vs_battle_aiFallbackSlotMask().* |= bit;
    const count = v.g.vs_battle_aiFallbackCandidateCount().*;
    if (count < 16) {
        v.g.vs_battle_aiFallbackCandidateCount().* = count +% 1;
        const list: [*]align(1) v.actionCandidateEntry = @ptrCast(v.g.vs_battle_aiFallbackCandidates().*);
        c.vs_battle_aiCopyActionCandidate(@ptrCast(&list[@intCast(count)]), @ptrCast(candidate));
    }
}

/// orig: vs_battle_aiAppendActionCandidate (pc/src/battle_helpers.c)
/// Appends a scored candidate (fewer than 16 so far, nonzero weight in bits
/// 19-26 of word 3) to the state's list at 0x2F0, records its pointer at
/// 0x430, and marks (target, action) used in the table at vs_battle_aiCandidateExclusions.
pub fn addScoredCandidate(state: *ai.vs_battle_aiState, candidate: *align(1) v.actionCandidateEntry) callconv(.c) void {
    const count = state.count470;
    if (count >= 16 or psx.getBits(candidate, "weight") == 0) return;
    const used: [*]u8 = @ptrCast(v.g.vs_battle_aiCandidateExclusions().*.?);
    used[(@as(usize, psx.getBits(candidate, "targetId")) << 8) + psx.getBits(candidate, "action")] = 1;
    const record = &state.candidates[@intCast(count)];
    psx.at(&state.entries.candidates, count).* = record;
    state.count470 = count +% 1;
    c.vs_battle_aiCopyActionCandidate(record, @ptrCast(candidate));
}

/// orig: vs_battle_aiCanAiActionAffectActor (pc/src/battle_helpers.c)
/// Whether a candidate may target actor `id`: needs a peer entity and a
/// relation (bits 6-7 of the state's word at 0x1A4 + id * 4) of at least 2;
/// candidate bit 5 adds a relation < 3 check against the action's target
/// mask (unless action flag 0x100); bit 4 rejects relation < 3; slot flag
/// bit 1 rejects targeting oneself.
pub fn canTargetActor(state: *ai.vs_battle_aiState, candidate: *align(1) v.actionCandidateEntry, id: c_int) callconv(.c) c_int {
    const peer: *ai.vs_battle_aiState = @ptrCast(@alignCast(psx.at(v.g.vs_battle_aiActorAiStates(), id).* orelse return 0));
    const slot: usize = @as(usize, psx.getBits(candidate, "row")) * 4 + psx.getBits(candidate, "column");
    const relation = (state.tbl.t.targets.bits32[@intCast(id)] >> 6) & 3;
    if (relation < 2) return 0;
    if (psx.getBits(candidate, "flag5") != 0) {
        const peer_flags: c_uint = @bitCast([4]u8{ peer.resourceStatusRestricted, peer.lowMp, peer.lowHp, peer.flag13 });
        const mask = ((peer_flags >> 7) & 2) | ((peer_flags >> 14) & 4) | (peer_flags & 1);
        const flags = action_flags.of(&v.g.actions()[psx.getBits(candidate, "action")]);
        if (relation >= 3) return 0;
        if (flags & 0x100 == 0 and (flags >> 9) & mask == 0) return 0;
    }
    if (psx.getBits(candidate, "flag4") != 0 and relation < 3) return 0;
    if ((psx.getBits(&state.configs.actionSlotConfig[slot / 4][slot % 4], "unk0_0") >> 1) != 0 and id == state.id) return 0;
    return 1;
}
