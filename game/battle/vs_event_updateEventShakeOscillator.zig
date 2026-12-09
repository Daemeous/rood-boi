//! Steps a timed interpolation and writes its offset into the oscillator record (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const psx = common.psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

const ShakeScale = psx.Global(c_int, "vs_event_shakeScale");

/// orig: vs_event_updateEventShakeOscillator (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Advances the record's timer by half a tick and sets its scale and offset from its curve.
pub fn vs_event_updateEventShakeOscillator(arg0: ?*v.vs_event_ShakeOscillator) callconv(.c) c_int {
    const e = arg0.?;
    const temp_s1: c_int = @as(c_int, e.cycles) << 12;

    if (e.durationFrames == 0) return 0;

    e.elapsedFrames = psx.conv(u8, @as(c_int, e.elapsedFrames) +% (v.g.vs_gametime_tickspeed().* >> 1));

    if (e.durationFrames < e.elapsedFrames) e.elapsedFrames = e.durationFrames;

    const elapsedFrames: c_int = e.elapsedFrames;
    const durationFrames: c_int = e.durationFrames;

    const scale = ShakeScale.ptr();
    scale.* = switch (e.control.envelope.shape) {
        0 => 0x1000,
        1 => fixed_angle.sineQ12(@divTrunc(elapsedFrames << 10, durationFrames) +% 0x400),
        2 => fixed_angle.sineQ12(@divTrunc(elapsedFrames << 11, durationFrames)),
        3 => fixed_angle.sineQ12(@divTrunc(elapsedFrames << 10, durationFrames)),
        else => scale.*,
    };
    const sinv: c_int = fixed_angle.sineQ12(@divTrunc(temp_s1 *% elapsedFrames, durationFrames));
    const amp: c_int = (sinv *% @as(c_int, e.amplitude)) >> 12;
    e.displacement = psx.conv(i16, (amp *% scale.*) >> 12);

    if (e.elapsedFrames == e.durationFrames) e.durationFrames = 0;
    return 1;
}
