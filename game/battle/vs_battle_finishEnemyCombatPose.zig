//! Battle unit 38C1C: per-slot update of a vs_actors_actorRecords entity (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_38C1C");
const c = @import("c_38C1C");

/// orig: vs_battle_finishEnemyCombatPose (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c)
/// Runs two follow-up calls for entity slot `arg0`, then sets its poseState field to 6.
pub fn vs_battle_finishEnemyCombatPose(arg0: c_int, arg1: c_short) callconv(.c) void {
    // The entity pointer is read before the calls; it is unwrapped only at the store, as the C dereferences only there.
    const entities = psx.Global([17]?*v.D_800F4538_t, "vs_actors_actorRecords").ptr();
    const temp_s1: ?*v.D_800F4538_t = psx.at(entities, arg0).*;
    c.vs_actors_turnActorToAtRate(arg0, @as(c_int, arg1), 8);
    c.vs_battle_setEnemyCombatPose(arg0, 3);
    psx.setBits(&temp_s1.?.instance, "poseState", 6);
}
