//! Room-driven scene effects: drifts the room's effect values and runs the scene effect selected by vs_field_roomWeatherKind (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const nextRandom15 = @import("common").nextRandom15;
const common = @import("common");
const psx = common.psx;
const v = @import("views_2842C");
const c = @import("c_2842C");

/// orig: vs_field_updateRoomWeather (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Drifts the room's effect values on their timers, then runs the scene effect selected by vs_field_roomWeatherKind.
pub fn vs_field_updateRoomWeather() callconv(.c) void {
    var masks = [4]c_int{ 0xF, 0x1F, 0x3F, 0x7F };
    const room = psx.get(v.g.vs_battle_roomData().sectionB);

    if (room != null and v.g.vs_field_roomWeatherKind().* != 0) {
        const r = room.?;
        const d = v.g.vs_field_weatherParameters();

        if (v.g.vs_field_areRoomUpdatesPaused().* == 0 and v.g.vs_field_isWeatherVariationEnabled().* != 0) {
            var changed: c_int = 0;
            if ((@as(c_int, v.g.vs_field_roomAnimationTicks().*) & psx.at(&masks, r.windDirectionInterval).*) == 0) {
                if ((nextRandom15() & 7) < 3) {
                    d[7] = psx.conv(i16, @as(c_int, d[7]) *% -1);
                }
                d[5] = psx.conv(i16, @as(c_int, d[5]) +% d[7]);
                d[5] = psx.conv(i16, @as(c_int, d[5]) & 0xFFF);
                d[5] = psx.conv(i16, c.vs_battle_clamp(d[5], @as(c_int, r.windDirection), @as(c_int, r.windDirectionLimit)));
                changed = 1;
            }
            if (((@as(c_int, v.g.vs_field_roomAnimationTicks().*) +% 30) & psx.at(&masks, r.windStrengthInterval).*) == 0) {
                if ((nextRandom15() & 7) < 3) {
                    d[9] = psx.conv(i16, @as(c_int, d[9]) *% -1);
                }
                d[4] = psx.conv(i16, @as(c_int, d[4]) +% d[9]);
                d[4] = psx.conv(i16, c.vs_battle_clamp(d[4], @as(c_int, r.windStrength), @as(c_int, r.windStrengthLimit)));
                changed = 1;
            }
            if (((@as(c_int, v.g.vs_field_roomAnimationTicks().*) +% 60) & psx.at(&masks, r.weatherIntensityInterval).*) == 0) {
                if ((nextRandom15() & 7) < 3) {
                    d[8] = psx.conv(i16, @as(c_int, d[8]) *% -1);
                }
                v.g.vs_field_weatherIntensity().* = psx.conv(i16, @as(c_int, v.g.vs_field_weatherIntensity().*) +% v.g.vs_field_weatherIntensityStep().*);
                v.g.vs_field_weatherIntensity().* = psx.conv(i16, c.vs_battle_clamp(v.g.vs_field_weatherIntensity().*, @as(c_int, r.weatherIntensity), @as(c_int, r.weatherIntensityLimit)));
                c.vs_field_applyWeatherIntensity();
                changed = 1;
            }
            if (changed != 0) {
                c.vs_effects_updateWeatherWindVector();
            }
        }

        switch (@as(c_int, v.g.vs_field_roomWeatherKind().*)) {
            1 => c.vs_effects_drawRainParticles(),
            2 => c.vs_effects_drawSnowParticles(),
            3 => c.vs_effects_drawScreenWeatherParticles(),
            4 => c.vs_effects_drawRisingEmberParticles(),
            else => {},
        }
    }
}
