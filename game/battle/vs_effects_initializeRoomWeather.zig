//! Room section B's handler: forwards its weatherKind value to vs_field_setRoomWeather (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_effects_initializeRoomWeather (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Runs room section B's handler: weatherKind when arg0 is 0 or weatherKind is not 1, else 0; returns 1 if the room has section B, else 0.
pub fn vs_effects_initializeRoomWeather(arg0: c_int) callconv(.c) c_int {
    // The C re-reads sectionB after the null test; that value is dead and the read has no effect, so it is dropped.
    const section = psx.get(v.g.vs_battle_roomData().sectionB) orelse return 0;
    if (arg0 == 0 or section.weatherKind != 1) {
        c.vs_field_setRoomWeather(@as(c_int, section.weatherKind));
    } else {
        c.vs_field_setRoomWeather(0);
    }
    return 1;
}
