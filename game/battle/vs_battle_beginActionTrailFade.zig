//! Camera mode reset and the first action slot's target (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_beginActionTrailFade (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Sets the camera mode to 10, then runs vs_effects_fadeWeaponTrails on the first action slot's target with the result of vs_actors_findBoneIndex.
pub fn vs_battle_beginActionTrailFade() callconv(.c) void {
    v.g._cameraMode().* = 10;
    const base: *v.vs_battle_ActionState = v.g.vs_battle_actionState().*.?;
    const temp: *v.vs_battle_ActionRequest = &base.queue[0];
    // The C's argument order: the nested call is evaluated first, then the outer target is read.
    const result = c.vs_actors_findBoneIndex(@as(c_int, temp.primaryTarget.target.targetActor), 0xF0, 0);
    c.vs_effects_fadeWeaponTrails(@as(c_int, temp.primaryTarget.target.targetActor), result);
}
