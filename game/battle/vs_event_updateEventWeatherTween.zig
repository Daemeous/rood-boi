//! Advances the fixed-point interpolation in vs_event_weatherTween one step and passes its
//! two outputs on (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_event_updateEventWeatherTween (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Steps the interpolation in vs_event_weatherTween, sends its two outputs on, and stops it once the last step is reached.
pub fn vs_event_updateEventWeatherTween() callconv(.c) void {
    const s = v.g.vs_event_weatherTween();
    if (s.durationFrames != 0) {
        // elapsedFrames is a u8 and wraps; the shift and division are done in int, and durationFrames != 0 makes the division defined.
        s.elapsedFrames +%= 1;
        const step: c_int = @divTrunc(@as(c_int, s.elapsedFrames) << 12, @as(c_int, s.durationFrames));
        const temp_lo: i16 = psx.conv(i16, step);
        const t: c_int = temp_lo;
        s.windDirection = psx.conv(i16, (@as(c_int, s.startWindDirection) +% ((@as(c_int, s.deltaWindDirection) *% t) >> 12)) & 0xFFF);
        s.windStrength = psx.conv(i16, @as(c_int, s.startWindStrength) +% ((@as(c_int, s.deltaWindStrength) *% t) >> 12));
        s.intensity = psx.conv(i16, @as(c_int, s.startIntensity) +% ((@as(c_int, s.deltaIntensity) *% t) >> 12));
        c.vs_field_setWeatherWindAngles(@as(c_int, s.windDirection), @as(c_int, s.windStrength));
        c.vs_field_setWeatherIntensity(@as(c_int, s.intensity));
        if (s.elapsedFrames == s.durationFrames) {
            s.durationFrames = 0;
        }
    }
}
