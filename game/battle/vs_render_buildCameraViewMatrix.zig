//! The view matrix from the camera (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const fixed_angle = @import("common").fixed_angle;
const native_math = @import("c_boot_sdk");
const psx = @import("common").psx;
const gte = @import("common").gte;
const v = @import("views_146C");
const c = @import("c_146C");

const LiveCamera = *const fn ([*c]c.VECTOR, [*c]c.VECTOR) callconv(.c) c_int;
/// ROOD_PC: a save's picture is taken from the camera its location is given (pc/src/save_picture.cpp): position and look-at, world units << 12.
const PictureCamera = *const fn ([*c]c_int, [*c]c_int) callconv(.c) c_int;
/// ROOD_PC: the host keeps the same camera without these truncations (actor_native.c pc_camera_view_built).
const ViewBuilt = *const fn (*const anyopaque, *const anyopaque, c_int, c_int, *const anyopaque) callconv(.c) void;

/// orig: vs_render_worldUp (vs_render_buildCameraViewMatrix's `static const VECTOR`; GCC folded it, PORTING.md §6.3): up is +y.
const up_axis = v.VECTOR{ .vx = 0, .vy = 4096, .vz = 0, .pad = 0 };

/// The low 16 bits of a component, as the C's `*(u_short*)&v.vx` reads them.
fn low(x: i32) c_int {
    return @as(u16, @truncate(@as(u32, @bitCast(x))));
}

/// ROOD_PC: the right stick's free view during an action (pc/src/camera_stick.c pc_camera_stick_view): 1 when it moved the
/// position and look-at it is given (the view drawn); the game's own matrix and the one drawn are then handed to
/// pc_camera_stick_keep_game_view (null, null when the game's view is drawn).
const StickView = *const fn (c_int, *anyopaque, *anyopaque) callconv(.c) c_int;
const KeepGameView = *const fn (?*const anyopaque, ?*const anyopaque) callconv(.c) void;

/// The view matrix (and its copy, the basis) from a position and look-at with the camera's roll and far clip.
fn compose(position: v.VECTOR, lookAt: v.VECTOR, viewMatrix: *v.MATRIX, copy: *v.MATRIX) void {
    var delta: v.VECTOR = undefined;
    var right: v.VECTOR = undefined;
    var forward: v.VECTOR = undefined;
    var up = up_axis;
    var negative: v.SVECTOR = undefined;
    var roll: v.MATRIX = undefined;
    const view = v.g.vs_view();
    delta.vx = @divTrunc(position.vx -% lookAt.vx, 4096);
    delta.vy = @divTrunc(lookAt.vy -% position.vy, 4096);
    delta.vz = @divTrunc(lookAt.vz -% position.vz, 4096);
    if ((delta.vx | delta.vz) == 0) {
        delta.vz = 1;
    }
    _ = native_math.vs_core_mathNormalizeVectorQ12(@ptrCast(&delta), @ptrCast(&forward));
    native_math.vs_core_mathCrossProductQ12(@ptrCast(&forward), @ptrCast(&up), @ptrCast(&right));
    _ = native_math.vs_core_mathNormalizeVectorQ12(@ptrCast(&right), @ptrCast(&right));
    native_math.vs_core_mathCrossProductQ12(@ptrCast(&right), @ptrCast(&forward), @ptrCast(&up));
    _ = native_math.vs_core_mathNormalizeVectorQ12(@ptrCast(&up), @ptrCast(&up));
    const axes = [3]*v.VECTOR{ &right, &up, &forward };
    for (axes, 0..) |axis, row| {
        viewMatrix.m[row][0] = psx.conv(i16, -low(axis.vx));
        copy.m[row][0] = viewMatrix.m[row][0];
        viewMatrix.m[row][1] = psx.conv(i16, low(axis.vy));
        copy.m[row][1] = viewMatrix.m[row][1];
        viewMatrix.m[row][2] = psx.conv(i16, low(axis.vz));
        copy.m[row][2] = viewMatrix.m[row][2];
    }
    roll.m[0][0] = psx.conv(i16, fixed_angle.cosineQ12(view.camera.angles.vz));
    roll.m[1][1] = roll.m[0][0];
    roll.m[1][0] = psx.conv(i16, fixed_angle.sineQ12(view.camera.angles.vz));
    roll.m[0][1] = psx.conv(i16, -@as(c_int, roll.m[1][0]));
    roll.m[2][2] = 4096;
    roll.m[2][1] = 0;
    roll.m[2][0] = 0;
    roll.m[1][2] = 0;
    roll.m[0][2] = 0;
    delta.vx = 4608;
    delta.vy = 4096;
    delta.vz = 4096;
    gte.scaleRotationColumns(&roll, &delta);
    c.vs_core_mathMultiplyMatrixIntoRight(@ptrCast(&roll), @ptrCast(viewMatrix));
    negative.vx = psx.conv(i16, @divTrunc(-%position.vx, 4096));
    negative.vy = psx.conv(i16, @divTrunc(-%position.vy, 4096));
    negative.vz = psx.conv(i16, @divTrunc(-%position.vz, 4096));
    gte.applyMatrix(&viewMatrix.t, viewMatrix, &negative);
    delta.vx = view.camera.farClip;
    delta.vy = delta.vx;
    delta.vz = delta.vy;
    gte.scaleRotationColumns(viewMatrix, &delta);
    viewMatrix.t[0] = @divTrunc(viewMatrix.t[0] *% view.camera.farClip, 4096);
    viewMatrix.t[1] = @divTrunc(viewMatrix.t[1] *% view.camera.farClip, 4096);
    viewMatrix.t[2] = @divTrunc(viewMatrix.t[2] *% view.camera.farClip, 4096);
}

/// orig: vs_render_buildCameraViewMatrix (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Builds the view matrix (and its copy vs_render_cameraBasisMatrix) from the camera's position and look-at (the right stick's
/// free view during an action, the editor's live camera, pc_live_camera, may replace both): the side, up and forward axes (x
/// negated as the C stores them), rolled by angles.vz and stretched 4608/4096 across, translated to the camera, all scaled by
/// the far clip.
pub fn vs_render_buildCameraViewMatrix() callconv(.c) void {
    const view = v.g.vs_view();
    // ROOD_PC: the editor's live camera (pc_live_camera) builds the view instead; the game's camera is kept.
    var position = view.camera.position;
    var lookAt = view.camera.lookAt;
    // ROOD_PC: the right stick orbits and zooms the view drawn during an action (field mode 2 with camera modes 4-11: Ashley's and
    // the enemies' attacks, arts, spells and items; mode 4, a standalone effect). Only the drawing takes it: the game's own matrix
    // is kept on the host (pc_camera_stick_game_view), which the game's own reads of the view take (compute_step_and_displacement).
    // The basis copy stays the game's own: the actors are posed on it (vs_render_prepareActorCameraMatrices; battle_exec poses them
    // on the game's matrix too), so every bone the game reads back is the one it would have without the stick.
    var free = false;
    var own: v.MATRIX = undefined;
    var own_basis: v.MATRIX = undefined;
    const keep = psx.weak(KeepGameView, "pc_camera_stick_keep_game_view");
    if (psx.weak(StickView, "pc_camera_stick_view")) |stick| {
        const phase = v.g.vs_battle_execMode().*;
        const mode = v.g._cameraMode().*;
        const action = (phase == 2 and mode >= 4 and mode <= 11) or phase == 4;
        var free_position = position;
        var free_look = lookAt;
        if (stick(@intFromBool(action), @ptrCast(&free_position), @ptrCast(&free_look)) != 0) {
            compose(position, lookAt, &own, &own_basis);
            free = true;
            position = free_position;
            lookAt = free_look;
        }
    }
    if (psx.weak(LiveCamera, "pc_live_camera")) |live| {
        _ = live(@ptrCast(&position), @ptrCast(&lookAt));
    }
    if (psx.weak(PictureCamera, "pc_save_picture_camera")) |picture| {
        _ = picture(@ptrCast(&position), @ptrCast(&lookAt));
    }
    const viewMatrix = &view.viewMatrix;
    const basis = psx.Global(v.MATRIX, "vs_render_cameraBasisMatrix").ptr();
    compose(position, lookAt, viewMatrix, basis);
    if (free) basis.* = own_basis;
    if (keep) |k| {
        if (free) k(&own, viewMatrix) else k(null, null);
    }
    if (psx.weak(ViewBuilt, "pc_camera_view_built")) |built| {
        built(&position, &lookAt, view.camera.angles.vz, view.camera.farClip, viewMatrix);
    }
}
