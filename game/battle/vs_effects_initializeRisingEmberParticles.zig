//! Sets the entry count and flag bytes, then calls vs_effects_resetRisingEmberParticle on each of the first arg0 entries from vs_field_weatherParticles (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_effects_initializeRisingEmberParticles (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Stores arg1 and arg0 into the battle globals, then calls vs_effects_resetRisingEmberParticle on each of arg0 entries from vs_field_weatherParticles.
pub fn vs_effects_initializeRisingEmberParticles(arg0: c_int, arg1: c_int) callconv(.c) void {
    const particles: [*c]v.D_800F1DD4_t = @ptrCast(v.g.vs_field_weatherParticles().*);
    v.g.vs_field_roomWeatherKind().* = psx.conv(u8, arg1);
    v.g.vs_field_weatherParticleCapacity().* = psx.conv(i16, arg0);
    v.g.vs_field_weatherParticleCount().* = psx.conv(i16, arg0);

    var i: c_int = 0;
    while (i < arg0) : (i +%= 1) {
        c.vs_effects_resetRisingEmberParticle(@ptrCast(psx.at(particles, i)));
    }
}
