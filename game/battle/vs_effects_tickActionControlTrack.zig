//! The battle queue step: runs the handler for a queued entry's kind when its
//! tag matches the current state, then retires the entry (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_tickActionControlTrack (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Dispatches queue entry `arg1` by its kind when its tag matches `arg0`'s, then retires it through vs_effects_advanceTimelineKey.
pub fn vs_effects_tickActionControlTrack(arg0: ?*v.vs_effects_EffectInstance, arg1: ?*v.func_800D5780_t) callconv(.c) c_int {
    const keys: [*]align(1) v.func_800D6894_t = @ptrCast(psx.get(arg1.?.keys).?);
    const entry = psx.at(keys, arg1.?.keyIndex);

    const expected = psx.get(arg0.?.context.timeline).?;
    if (@as(c_int, entry.key.timing) & 0x1FF == @as(c_int, expected.frame)) {
        const a1: u8 = entry.key.operand0;
        const a2: u8 = entry.key.operand1;

        switch (@as(c_int, entry.key.timing) >> 9) {
            0 => c.vs_effects_targetActionImpact(@ptrCast(arg0)),
            1 => c.vs_effects_sourceActionImpact(@ptrCast(arg0)),
            2 => c.vs_effects_targetRoomTile(@ptrCast(arg0)),
            3 => c.vs_effects_spawnTransformWeaponTrail(@ptrCast(arg0), a1, a2),
            4 => c.vs_effects_fadeActionWeaponTrails(),
            5 => c.vs_effects_resumeTransformMotion(@ptrCast(arg0), a1),
            6 => c.vs_effects_holdTimelineFrame(@ptrCast(arg0)),
            7 => c.vs_effects_pauseMovingRoomObjects(),
            8 => c.vs_effects_timelineSourceActorToSignal(@ptrCast(arg0)),
            9 => c.vs_effects_invalidateTransformAttachments(@ptrCast(arg0), a1),
            10 => c.vs_effects_sourceWeaponBrightness(@ptrCast(arg0), a1),
            11 => c.vs_effects_sourceReactionSound(@ptrCast(arg0), a1),
            12 => c.vs_effects_targetGimmick(@ptrCast(arg0)),
            13 => c.vs_effects_focusCameraOnEffectTransform(@ptrCast(arg0), a1, a2),
            14 => c.vs_effects_restoreActionEffectCamera(@ptrCast(arg0), a1),
            15 => c.vs_effects_defenseTimingTarget(@ptrCast(arg0)),
            else => {},
        }

        return c.vs_effects_advanceTimelineKey(@ptrCast(arg1));
    }

    return 1;
}
