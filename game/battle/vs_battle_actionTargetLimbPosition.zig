//! Forwards a battle request to vs_actors_getBoneEndpointByIndex, resolving arg1 through vs_actors_findBoneIndex first (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_actionTargetLimbPosition (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Calls vs_actors_getBoneEndpointByIndex with arg1 resolved by vs_actors_findBoneIndex (0 when arg1 is -1).
pub fn vs_battle_actionTargetLimbPosition(arg0: c_int, arg1: c_int, arg2: ?*v.SVECTOR) callconv(.c) void {
    const var_v0: c_int = if (arg1 == -1) 0 else c.vs_actors_findBoneIndex(arg0, arg1, 2);
    c.vs_actors_getBoneEndpointByIndex(arg0, var_v0, @ptrCast(arg2), 0);
}
