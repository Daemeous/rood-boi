//! Stores two arguments into the table at vs_field_weatherParameters, then runs vs_effects_updateWeatherWindVector
//! (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_2842C");
const c = @import("c_2842C");

/// orig: vs_field_setWeatherWindAngles (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Sets table entries 4 and 5 to the two arguments, then calls vs_effects_updateWeatherWindVector.
pub fn vs_field_setWeatherWindAngles(arg0: c_int, arg1: c_int) callconv(.c) void {
    v.g.vs_field_weatherParameters()[5] = psx.conv(i16, arg0);
    v.g.vs_field_weatherParameters()[4] = psx.conv(i16, arg1);
    c.vs_effects_updateWeatherWindVector();
}
