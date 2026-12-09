//! Resets the 146C scratch table of `arg0` entries and stores `arg1` (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const nextRandom15 = @import("common").nextRandom15;
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_effects_initializeScreenWeatherParticles (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Clears the flag byte, stores the two counts and randomises each of the `arg0` table entries.
pub fn vs_effects_initializeScreenWeatherParticles(arg0: c_int, arg1: c_int) callconv(.c) void {
    var s1: ?*v.D_800F1DD4_t = v.g.vs_field_weatherParticles().*;
    v.g.vs_field_screenWeatherFade().* = 0;
    v.g.vs_field_roomWeatherKind().* = psx.conv(u8, arg1);
    v.g.vs_field_weatherParticleCapacity().* = psx.conv(i16, arg0);
    v.g.vs_field_weatherParticleCount().* = psx.conv(i16, arg0);

    var i: c_int = 0;
    while (i < arg0) : (i +%= 1) {
        const e: *v.D_800F1DD4_t = s1.?;
        e.speed = psx.conv(u8, nextRandom15() & 0x7F);
        e.positionX = psx.conv(i16, @rem(nextRandom15(), 320));
        e.positionY = psx.conv(i16, @rem(nextRandom15(), 240));
        e.positionZ = psx.conv(i16, @rem(nextRandom15(), 256));
        e.screenX = -1;
        e.screenY = -1;
        s1 = psx.at(e, 1);
    }
}
