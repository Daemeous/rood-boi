//! Stores two battle globals through its pointer arguments (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");

/// orig: vs_effects_roomWeatherStateOf (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Stores vs_field_roomWeatherKind (unsigned) through arg0 and vs_field_weatherIntensity (signed) through arg1.
pub fn vs_effects_roomWeatherStateOf(arg0: [*c]c_int, arg1: [*c]c_int) callconv(.c) void {
    arg0.* = @as(c_int, v.g.vs_field_roomWeatherKind().*);
    arg1.* = @as(c_int, v.g.vs_field_weatherIntensity().*);
}
