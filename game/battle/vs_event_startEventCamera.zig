//! Battle camera setup: allocates the camera block and resets its eye, look-at and projection state (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// The camera block allocated by vs_event_startEventCamera, re-read at each store as the C does.
fn cam() *v.vs_event_CameraState {
    return v.g.vs_event_camera().*.?;
}

/// orig: _copyVector (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Copies the three components of a vector; the padding word of the destination is left alone, as copyVector does.
fn copyVector(dst: *v.VECTOR, src: *const v.VECTOR) void {
    dst.vx = src.vx;
    dst.vy = src.vy;
    dst.vz = src.vz;
}

/// orig: vs_event_startEventCamera (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Allocates the battle camera block and resets it to the default eye, look-at and projection state.
pub fn vs_event_startEventCamera() callconv(.c) void {
    var sp20: v.VECTOR = undefined;
    var sp30: v.VECTOR = undefined;

    psx.put(v.g.vs_event_camera(), c.vs_main_allocHeapR(@as(c_uint, @sizeOf(v.vs_event_CameraState))));
    v.g.vs_event_skipNextFieldCameraRestore().* = 0;

    c.vs_battle_getCameraPosition(psx.cptr(c.VECTOR, &sp20));
    c.vs_battle_getCameraLookAt(psx.cptr(c.VECTOR, &sp30));
    copyVector(&cam().eye.current, &sp20);
    copyVector(&cam().lookAt.target, &sp20);
    copyVector(&cam().lookAt.current, &sp30);
    copyVector(&cam().eye.target, &sp30);
    // ROOD_PC: the points as caught, kept where the moves keep theirs (start: read only by a move, which sets it first), so
    // a cut away from them shows (apply_camera_state.zig eventCameraState: has the script commanded the camera); and
    // told to the host (pc/src/camera_stick.c pc_camera_stick_event_caught: the view an event's first command moves on
    // from, when it moves in the frame it takes the camera).
    copyVector(&cam().eye.start, &sp20);
    copyVector(&cam().lookAt.start, &sp30);
    const Caught = *const fn (*const v.VECTOR, *const v.VECTOR) callconv(.c) void;
    if (psx.weak(Caught, "pc_camera_stick_event_caught")) |caught| caught(&sp20, &sp30);

    cam().lookAt.mode = 0xF;
    cam().lookAt.follow = 0;
    cam().lookAt.following = 0;
    cam().eye.mode = 0xF;
    cam().eye.follow = 0;
    cam().eye.following = 0;
    cam().cameraRoll.durationFrames = 0;
    cam().cameraRoll.angle = 0;
    cam().cameraRoll.hasChanged = 1;

    c.vs_render_setFramebufferEffectEnabled(0);

    cam().capturedScreenRoll.durationFrames = 0;
    cam().capturedScreenRoll.angle = 0;

    c.vs_render_setFramebufferEffectRoll(0);

    cam().capturedScreenRoll.hasChanged = 1;
    cam().screenScale.currentValue1 = 4096;
    cam().screenScale.currentValue0 = 4096;

    c.vs_render_setFramebufferEffectScale(psx.cptr(c.vs_render_FramebufferEffectTranslation, v.g.vs_event_defaultScreenTransform()));

    cam().screenTint.currentValue0 = 0;
    cam().screenTint.currentValue1 = 0;
    cam().screenTint.currentValue2 = 0;
    cam().screenScale.durationFrames = 0;

    c.vs_render_setFramebufferEffectTint(psx.cptr(c.P_CODE, v.g.vs_event_defaultScreenTint()));

    cam().screenTint.durationFrames = 0;
    cam().screenTranslation.currentValue1 = 4096;
    cam().screenTranslation.currentValue0 = 4096;

    c.vs_render_setFramebufferEffectOffset(psx.cptr(c.vs_render_FramebufferEffectTranslation, v.g.vs_event_defaultScreenTransform()));

    cam().screenTranslation.durationFrames = 0;

    c.vs_render_setFramebufferEffectBlendMode(1);

    cam().screenEffectTween.currentValue0 = 4096;
    cam().screenEffectTween.durationFrames = 0;
    cam().screenEffectTween.currentValue1 = 0;
    cam().projectionDistance.value = 0x200;
    cam().projectionDistance.durationFrames = 0;
    cam().projectionDistance.hasChanged = 1;
    cam().nearClip.value = 0x40;
    cam().nearClip.durationFrames = 0;
    cam().nearClip.hasChanged = 1;
    cam().farClip.value = 0x1000;
    cam().farClip.durationFrames = 0;
    cam().farClip.hasChanged = 1;
    cam().shakeOscillatorA.control.activeOscillatorCount = 0;
    cam().shakeOscillatorA.reserved0b = 0;
    cam().shakeOscillatorB.reserved0b = 0;
    cam().originActorId = 0x2000;
}
