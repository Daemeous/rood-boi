//! An action effect: the applicable statuses 7 on the target, marked when any apply (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_queueIntelligenceDown (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Sets the target's applicable statuses from set 7; when that reports any, its statStatusEffect becomes 1.
pub fn vs_battle_queueIntelligenceDown(_: ?*v.vs_action_t, _: ?*v._hitEntity_t, target: ?*v._hitEntity_t, _: c_int, _: c_int) callconv(.c) c_int {
    if (c._setApplicableStatuses(7, @ptrCast(target)) != 0) {
        psx.setBits(target.?, "statStatusEffect", 1);
    }
    return 0; // no return statement in the C (the result register's leftover)
}
