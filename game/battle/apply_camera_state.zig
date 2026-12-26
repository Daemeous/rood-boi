//! The event camera's state handed to the renderer (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const std = @import("std");
const psx = @import("common").psx;
const gte = @import("common").gte;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

fn cv(p: *v.VECTOR) [*c]c.VECTOR {
    return psx.cptr(c.VECTOR, p);
}

fn camera() *v.vs_event_CameraState {
    return v.g.vs_event_camera().*.?;
}

/// orig: _copyVector (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// dst = src (vx, vy, vz).
fn copyVector(dst: *v.VECTOR, src: *v.VECTOR) *v.VECTOR {
    dst.vx = src.vx;
    dst.vy = src.vy;
    dst.vz = src.vz;
    return dst;
}

/// orig: _sVectorToFixedPointVector (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// dst = src * ONE.
fn sVectorToFixedPointVector(dst: *v.VECTOR, src: *v.SVECTOR) *v.VECTOR {
    dst.vx = @as(c_int, src.vx) * 4096; // a short times 4096: no overflow
    dst.vy = @as(c_int, src.vy) * 4096;
    dst.vz = @as(c_int, src.vz) * 4096;
    return dst;
}

/// orig: vs_battle_applyCameraState (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Sets the camera's look-at and position (on the first frame, vs_event_skipNextFieldCameraRestore, from the default
/// spherical view, which the points take; else the points plus the unk1EC offset unless unk1E8 is
/// 0x2000), with the shake offsets turned to the view's heading, then any pending roll, capturedScreenRoll,
/// projection distance and clip requests (each cleared).
pub fn applyCameraState() callconv(.c) void {
    var v1_storage: v.VECTOR = undefined;
    const v1 = &v1_storage;
    var v2_storage: v.VECTOR = undefined;
    const v2 = &v2_storage;
    var rotation_storage: v.SVECTOR = undefined;
    const rotation = &rotation_storage;
    var matrix_storage: v.MATRIX = undefined;
    const matrix = &matrix_storage;
    // The C's stack vectors: their pad words are never written (0 here; the setters read vx..vz)
    var lookAt = std.mem.zeroes(v.VECTOR);
    var position = std.mem.zeroes(v.VECTOR);
    if (v.g.vs_event_skipNextFieldCameraRestore().* != 0) {
        c.vs_battle_initialiseCameraFromSpherical(cv(&position), cv(&lookAt), -1, -1);
        _ = copyVector(&camera().lookAt.current, &lookAt);
        _ = copyVector(&camera().eye.current, &position);
    } else {
        _ = copyVector(&lookAt, &camera().lookAt.current);
        _ = copyVector(&position, &camera().eye.current);
        if (camera().originActorId != 0x2000) {
            _ = c._vectorAdd(cv(&lookAt), cv(&lookAt), cv(&camera().originOffset));
            _ = c._vectorAdd(cv(&position), cv(&position), cv(&camera().originOffset));
        }
    }
    if (camera().shakeOscillatorA.control.activeOscillatorCount != 0) {
        _ = sVectorToFixedPointVector(v1, @ptrCast(&camera().shakeEyeOffsetX)); // (SVECTOR*)&unk1BE: unk1BE..shakeEyeOffsetZ
        _ = sVectorToFixedPointVector(v2, @ptrCast(&camera().shakeLookAtOffsetX)); // (SVECTOR*)&unk1C6: unk1C6..shakeLookAtOffsetZ
        rotation.vz = 0;
        rotation.vx = 0;
        rotation.vy = psx.conv(i16, c._atan2FixedPoint(lookAt.vx -% position.vx, lookAt.vz -% position.vz));
        gte.rotationXYZ(rotation, matrix);
        gte.applyMatrixLV(matrix, v1, v1);
        gte.applyMatrixLV(matrix, v2, v2);
        _ = c._vectorAdd(cv(&lookAt), cv(&lookAt), cv(v1));
        _ = c._vectorAdd(cv(&position), cv(&position), cv(v2));
    }
    c.vs_battle_setCameraLookAt(cv(&lookAt));
    c.vs_battle_setCameraPosition(cv(&position));
    if (camera().cameraRoll.hasChanged != 0) {
        c.vs_battle_setCameraRoll(camera().cameraRoll.angle);
        camera().cameraRoll.hasChanged = 0;
    }
    if (camera().capturedScreenRoll.hasChanged != 0) {
        c.vs_render_setFramebufferEffectRoll(camera().capturedScreenRoll.angle);
        camera().capturedScreenRoll.hasChanged = 0;
    }
    if (camera().projectionDistance.hasChanged != 0) {
        c.vs_battle_setProjectionDistance(camera().projectionDistance.value);
        camera().projectionDistance.hasChanged = 0;
    }
    if (camera().nearClip.hasChanged != 0) {
        c.vs_battle_setNearClip(camera().nearClip.value);
        camera().nearClip.hasChanged = 0;
    }
    if (camera().farClip.hasChanged != 0) {
        c.vs_battle_setFarClip(camera().farClip.value, v.g.vs_event_isScriptBackdropEnabled().*);
        camera().farClip.hasChanged = 0;
    }
}

/// The event camera as the host (pc/src/camera_stick.c) reads it: see eventCameraState.
pub const EventCameraState = extern struct {
    commanded: c_int, // the script has given the camera a command (see eventCameraState)
    moving: c_int, // a move of the eye or look-at under way (mode not 15, or following)
    eye: [3]c_int, // the points the view is made from (world units: current, plus the origin's offset)
    look: [3]c_int,
    origin: c_int, // originActorId (0x2000: none)
    projection: c_int,
    projection_frames: c_int,
    roll: c_int,
    roll_frames: c_int,
    screen_roll: c_int,
    screen_roll_frames: c_int,
    scale: [2]c_int,
    scale_frames: c_int,
    shakes: c_int, // shake slots running or set
    eye_from: [3]c_int, // where each point's move started from (world units; see trackFrom)
    look_from: [3]c_int,
};

/// Where a point's move started from: the point before its first step (current while the move has not stepped yet,
/// time 0; previousCamera, which each step saves before it moves the point, after one step). A set point (opcode 1, the
/// orbit return's) then a move in the same script frame starts the move from the set point.
fn trackFrom(track: *v.vs_event_CameraTrack) v.VECTOR {
    return if (track.time == 0) track.current else track.previousCamera;
}

/// orig: pc_battle_event_camera_state (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// The event camera while an event's script runs (vs_event_playbackPhase 4, its main thread not finished: after that
/// the camera only returns to the field's) or through a chain to the next event file (its main thread finished with
/// vs_event_isChainedEventLoaded set, the camera's moves awaited and the file's load in phase 3: no return to the
/// field's camera, the shot stays and the next file goes on with the same camera block): 1 and `out` filled, else 0.
/// `commanded`: any command the script gave the camera, read from the camera block alone (game memory: a save state or
/// a rewind carries it): a move under way or done, a point elsewhere than where vs_event_startEventCamera caught the
/// game's view (current against start, which ROOD_PC seeds at the catch: a cut keeps mode 15), an actor-relative
/// origin, a lens (projection) or roll other than the reset's or ramping, a screen scale, a shake (opcode 239). The rest
/// lets the host tell a step (a cut, a lens set, a shake starting) from a glide, frame to frame.
pub fn eventCameraState(out: *EventCameraState) callconv(.c) c_int {
    const phase = v.g.vs_event_playbackPhase().*;
    const running = phase == 4 and v.g.vs_event_isMainThreadFinished().* == 0;
    const chained = (phase == 3 or phase == 4) and v.g.vs_event_isChainedEventLoaded().* != 0;
    if (!running and !chained) return 0;
    if (v.g.vs_event_skipNextFieldCameraRestore().* != 0) return 0;
    const cam = v.g.vs_event_camera().* orelse return 0;
    var moving = false;
    var moved = false;
    for ([_]*v.vs_event_CameraTrack{ &cam.eye, &cam.lookAt }) |track| {
        if (track.mode != 15 or (track.follow & track.following) != 0) {
            moving = true;
        } else if (track.current.vx != track.start.vx or track.current.vy != track.start.vy or track.current.vz != track.start.vz) {
            moved = true;
        }
    }
    // The shake's two slots start at the first displacement, as opcode 239 and vs_event_updateEventCameraShake walk them.
    const shakes: *const [2]v.vs_event_ShakeOscillator = @ptrCast(&cam.shakeOscillatorA.displacement);
    const shaking: c_int = @as(c_int, @intFromBool(shakes[0].durationFrames != 0)) + @intFromBool(shakes[1].durationFrames != 0);
    out.shakes = if (cam.shakeOscillatorA.control.activeOscillatorCount > shaking) cam.shakeOscillatorA.control.activeOscillatorCount else shaking;
    out.moving = @intFromBool(moving);
    out.origin = cam.originActorId;
    out.projection = cam.projectionDistance.value;
    out.projection_frames = cam.projectionDistance.durationFrames;
    out.roll = cam.cameraRoll.angle;
    out.roll_frames = cam.cameraRoll.durationFrames;
    out.screen_roll = cam.capturedScreenRoll.angle;
    out.screen_roll_frames = cam.capturedScreenRoll.durationFrames;
    out.scale = .{ cam.screenScale.currentValue0, cam.screenScale.currentValue1 };
    out.scale_frames = cam.screenScale.durationFrames;
    var position = cam.eye.current;
    var lookAt = cam.lookAt.current;
    var eyeFrom = trackFrom(&cam.eye);
    var lookFrom = trackFrom(&cam.lookAt);
    if (cam.originActorId != 0x2000) {
        for ([_]*v.VECTOR{ &lookAt, &position, &eyeFrom, &lookFrom }) |p| _ = c._vectorAdd(cv(p), cv(p), cv(&cam.originOffset));
    }
    out.eye_from = .{ eyeFrom.vx >> 12, eyeFrom.vy >> 12, eyeFrom.vz >> 12 };
    out.look_from = .{ lookFrom.vx >> 12, lookFrom.vy >> 12, lookFrom.vz >> 12 };

    out.eye = .{ position.vx >> 12, position.vy >> 12, position.vz >> 12 };
    out.look = .{ lookAt.vx >> 12, lookAt.vy >> 12, lookAt.vz >> 12 };
    out.commanded = @intFromBool(moving or moved or cam.originActorId != 0x2000 or
        cam.projectionDistance.value != 0x200 or cam.projectionDistance.durationFrames != 0 or
        cam.cameraRoll.angle != 0 or cam.cameraRoll.durationFrames != 0 or
        cam.capturedScreenRoll.angle != 0 or cam.capturedScreenRoll.durationFrames != 0 or
        cam.screenScale.currentValue0 != 4096 or cam.screenScale.currentValue1 != 4096 or cam.screenScale.durationFrames != 0 or
        out.shakes != 0);
    return 1;
}
