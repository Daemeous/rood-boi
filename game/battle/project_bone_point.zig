//! A point on a battle model's bone projected to the screen (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c).
const std = @import("std");
const common = @import("common");
const psx = common.psx;
const gte = common.gte;
const v = @import("views_38C1C");
const c = @import("c_38C1C");
/// pc/src/camera_stick.c: a matrix on the game's own view as the right stick's free view draws it (1), else 0.
const ToDrawn = *const fn (*const anyopaque, *anyopaque, *const anyopaque) callconv(.c) c_int;

/// orig: vs_actors_getBoneScreenPosition (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c)
/// Projects the bone's origin (mode 0), its end (1) or its middle (other) and stores the GTE's screen xy and depth words at `out`; -1 when the slot is empty.
pub fn projectBonePoint(slot: c_int, bone: c_int, out: ?*anyopaque, mode: c_int) callconv(.c) c_int {
    var var_v1: ?*v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), slot).*;
    if (var_v1 == null) {
        var_v1 = @ptrCast(psx.at(v.g.vs_field_gimmickInstances(), slot).*);
        if (var_v1 == null) return -1;
    }
    const model = var_v1.?;

    const v0 = psx.at(&model.bones, bone);
    const temp = psx.get(model.instance.model);

    // ROOD_PC: the bones are posed on the game's own view; while the right stick's free view is drawn (pc/src/camera_stick.c)
    // the bone's place on the screen is where the free view draws it.
    var drawn: v.MATRIX = undefined;
    const bone_matrix: *const v.MATRIX = if (psx.weak(ToDrawn, "pc_camera_stick_to_drawn")) |to|
        (if (to(@ptrCast(v0), @ptrCast(&drawn), @ptrCast(common.view.at(v.MATRIX, common.view.matrix_offset))) != 0) &drawn else v0)
    else
        v0;
    const view = gte.viewOf(bone_matrix, gte.screenCurrent());

    const vx: i16 = switch (mode) {
        0 => 0,
        1 => psx.conv(i16, -%@as(c_int, psx.conv(u16, psx.at(&temp.?.armatures, bone).length))),
        else => psx.conv(i16, @divTrunc(-%psx.at(&temp.?.armatures, bone).length, 2)),
    };

    var sp0: v.SVECTOR = undefined;
    sp0.vx = vx;
    sp0.vy = 0;
    sp0.vz = 0;
    sp0.pad = 0;

    // PC_GTE_UNNARROWED(gte_rtps()): the 4:3 projection, not widened.
    v.g.pc_gte_anchored().* +%= 1;
    const projected = gte.project(&view, &sp0);
    v.g.pc_gte_anchored().* -%= 1;

    const dst: *align(1) [2]c_uint = @ptrCast(out.?);
    dst[0] = @bitCast(projected.sxy);
    dst[1] = projected.sz;

    return 0;
}
