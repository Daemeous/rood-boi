//! Builds the camera rotation and zoom matrix in the scratchpad and stores it
//! in vs_actors_boneMatrixScratch with the source's translation (pc/src/game/BATTLE/BATTLE.PRG/44F14.c).
const fixed_angle = @import("common").fixed_angle;
const std = @import("std");
const common = @import("common");
const pad = @import("common").pad;
const gte = @import("common").gte;
const psx = common.psx;
const v = @import("views_44F14");
const c = @import("c_44F14");

/// orig: vs_render_prepareActorCameraMatrices (pc/src/game/BATTLE/BATTLE.PRG/44F14.c)
/// Builds the camera transform from the view matrix, rotation and zoom, and stores it in vs_actors_boneMatrixScratch with the source's translation.
pub fn vs_render_prepareActorCameraMatrices(source: ?*v.MATRIX) callconv(.c) void {
    var rotation: v.MATRIX = std.mem.zeroes(v.MATRIX);
    const scratch: *v.cameraTransformScratch = pad.xform(v.cameraTransformScratch);
    const camera_angle: *c_int = common.view.at(c_int, 0x4C);
    const camera_zoom: *c_int = common.view.at(c_int, common.view.far_clip_offset);

    {
        var i: usize = 0;
        while (i < 3) : (i += 1) {
            scratch.matrix.m[0][i] = v.g.vs_render_cameraBasisMatrix().m[i][0];
            scratch.matrix.m[1][i] = v.g.vs_render_cameraBasisMatrix().m[i][1];
            scratch.matrix.m[2][i] = v.g.vs_render_cameraBasisMatrix().m[i][2];
        }
    }

    const neg_angle: c_int = -%camera_angle.*;
    const cos_v: i16 = psx.conv(i16, fixed_angle.cosineQ12(neg_angle));
    rotation.m[1][1] = cos_v;
    rotation.m[0][0] = cos_v;
    rotation.m[1][0] = psx.conv(i16, fixed_angle.sineQ12(neg_angle));
    rotation.m[0][1] = psx.conv(i16, -%@as(c_int, rotation.m[1][0]));
    rotation.m[2][2] = 4096;
    rotation.m[0][2] = 0;
    rotation.m[1][2] = 0;
    rotation.m[2][0] = 0;
    rotation.m[2][1] = 0;

    scratch.scale.vx = 3640;
    scratch.scale.vy = 4096;
    scratch.scale.vz = 4096;
    gte.scaleRotationColumns(psx.cptr(c.MATRIX, &scratch.matrix), psx.cptr(c.VECTOR, &scratch.scale));
    c.vs_core_mathMultiplyMatrixIntoRight(psx.cptr(c.MATRIX, &scratch.matrix), psx.cptr(c.MATRIX, &rotation));
    scratch.matrix = rotation;

    const i: c_int = @divTrunc(@as(c_int, 0x1000000), camera_zoom.*);
    scratch.scale.vx = i;
    scratch.scale.vy = i;
    scratch.scale.vz = i;
    gte.scaleRotationColumns(psx.cptr(c.MATRIX, &scratch.matrix), psx.cptr(c.VECTOR, &scratch.scale));

    // ROOD_PC: the first word holds the source's guest address, the rest of vs_render_actorCameraMatrix is zero.
    const src = source.?;
    v.g.vs_render_actorCameraMatrix().* = std.mem.zeroes(v.MATRIX);
    @as(*c_uint, @ptrCast(v.g.vs_render_actorCameraMatrix())).* = @truncate(@intFromPtr(src)); // an identity token (the low 32 bits of the source's address)

    v.g.vs_actors_boneMatrixScratch().* = scratch.matrix;
    v.g.vs_actors_boneMatrixScratch().t[0] = src.t[0];
    v.g.vs_actors_boneMatrixScratch().t[1] = src.t[1];
    v.g.vs_actors_boneMatrixScratch().t[2] = src.t[2];
}
