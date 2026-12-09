//! Builds the camera shake vectors from the two shake entries and publishes
//! the result in the camera block (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_event_updateEventCameraShake (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Sums the active camera shake entries into two local vectors and publishes the result in the camera block.
pub fn vs_event_updateEventCameraShake() callconv(.c) void {
    var shake: struct { a: v.SVECTOR, b: v.SVECTOR, c: v.SVECTOR } = undefined;
    shake.b.vz = 0;
    shake.b.vy = 0;
    shake.b.vx = 0;
    shake.a.vz = 0;
    shake.a.vy = 0;
    shake.a.vx = 0;

    const base: *v.vs_event_CameraState = v.g.vs_event_camera().*.?;

    var count: i16 = 0;
    // The original oscillator walk starts at the first displacement, two bytes into the record.
    const oscillators: *[2]v.vs_event_ShakeOscillator = @ptrCast(&base.shakeOscillatorA.displacement);
    for (oscillators) |*entry| {
        if (c.vs_event_updateEventShakeOscillator(psx.cptr(c.vs_event_ShakeOscillator, entry)) != 0) {
            const unkA: c_int = entry.axisMask;
            const x: c_int = @as(c_int, entry.displacement) *% (((unkA >> 2) & 3) -% 1);
            const y: c_int = @as(c_int, entry.displacement) *% (((unkA >> 4) & 3) -% 1);
            const z: c_int = @as(c_int, entry.displacement) *% ((unkA >> 6) -% 1);

            shake.c.vx = psx.conv(i16, x);
            shake.c.vy = psx.conv(i16, y);
            shake.c.vz = psx.conv(i16, z);

            if ((unkA & 1) != 0) {
                shake.a.vx = psx.conv(i16, @as(c_int, shake.a.vx) +% x);
                shake.a.vy = psx.conv(i16, @as(c_int, shake.a.vy) +% y);
                shake.a.vz = psx.conv(i16, @as(c_int, shake.a.vz) +% z);
            }
            if ((unkA & 2) != 0) {
                shake.b.vx = psx.conv(i16, @as(c_int, shake.b.vx) +% @as(c_int, shake.c.vx));
                shake.b.vy = psx.conv(i16, @as(c_int, shake.b.vy) +% @as(c_int, shake.c.vy));
                shake.b.vz = psx.conv(i16, @as(c_int, shake.b.vz) +% @as(c_int, shake.c.vz));
            }
            count +%= 1;
        }
    }

    base.shakeOscillatorA.control.activeOscillatorCount = count;
    if (count != 0) {
        const a: *v.SVECTOR = &shake.a;
        const b: *v.SVECTOR = &shake.b;
        base.shakeEyeOffsetX = a.vx;
        base.shakeEyeOffsetY = a.vy;
        base.shakeEyeOffsetZ = a.vz;
        base.shakeLookAtOffsetX = b.vx;
        base.shakeLookAtOffsetY = b.vy;
        base.shakeLookAtOffsetZ = b.vz;
    }
}
