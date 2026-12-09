//! Hides a battle model while its matrix is set up, then restores its visibility
//! (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const psx = @import("common").psx;
const v = @import("views_3A1A0");
const c = @import("c_3A1A0");

/// orig: vs_actors_drawActorModelWhileHidden (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Sets model slot `index` up with `matrix` while it is hidden, then restores its visibility.
pub fn vs_actors_drawActorModelWhileHidden(index: c_int, matrix: ?*v.MATRIX) callconv(.c) void {
    const temp = psx.at(v.g.vs_actors_actorRecords(), index).*.?;
    const visible = psx.getBits(&temp.instance, "visible");
    psx.setBits(&temp.instance, "visible", 0);
    temp.framesPerStep = 1;
    c.vs_render_prepareActorCameraMatrices(@ptrCast(matrix));
    c.vs_actors_actorRootOffset(@ptrCast(temp));
    c.vs_actors_drawActorModel(@ptrCast(temp), @ptrCast(matrix), 0);
    psx.setBits(&temp.instance, "visible", visible);
}
