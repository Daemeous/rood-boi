//! Stores two battle counts and a flag, then runs vs_effects_initializeFallingWeatherParticle over a table of records
//! (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_effects_initializeFallingWeatherParticles (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Stores arg1 as a byte and arg0 as two halfwords, then calls vs_effects_initializeFallingWeatherParticle on each of the first arg0 records of vs_field_weatherParticles.
pub fn vs_effects_initializeFallingWeatherParticles(arg0: c_int, arg1: c_int) callconv(.c) void {
    var i: c_int = 0;
    const particles: [*c]v.D_800F1DD4_t = @ptrCast(v.g.vs_field_weatherParticles().*);
    v.g.vs_field_roomWeatherKind().* = psx.conv(u8, arg1);
    v.g.vs_field_weatherParticleCapacity().* = psx.conv(i16, arg0);
    v.g.vs_field_weatherParticleCount().* = psx.conv(i16, arg0);

    while (i < arg0) : (i +%= 1) {
        c.vs_effects_initializeFallingWeatherParticle(@ptrCast(psx.at(particles, i)));
    }
}
