//! Advances the three battle timing tracks and writes their interpolated values
//! into the matching entries of vs_render_gimLayers (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_event_updateEventImageTweens (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Steps each active track by half a tick, evaluates its curve and stores the result; a finished track is deactivated.
pub fn vs_event_updateEventImageTweens() callconv(.c) void {
    const tracks = v.g.vs_event_splashTweens();
    // Capture the base before evaluating the curves, as in the original.
    const layers: [*c]v.D_800EB9BC_t = @ptrCast(v.g.vs_render_gimLayers().*);

    var i: c_int = 0;
    while (i < 3) : (i +%= 1) {
        const s0 = psx.at(tracks, i);

        if (s0.durationFrames != 0) {
            s0.elapsedFrames = psx.conv(u8, @as(c_int, s0.elapsedFrames) +% (v.g.vs_gametime_tickspeed().* >> 1));
            const temp_a0: i16 = psx.conv(i16, c.vs_event_evaluateInterpolationCurve(
                @as(c_int, s0.easingMode),
                @as(c_int, s0.elapsedFrames),
                @as(c_int, s0.durationFrames),
            ));
            const t: c_int = temp_a0;

            if (v.g.vs_render_gimLayers().* != null) {
                const s1 = psx.at(layers, i);
                s1.offsetX = psx.conv(i16, @as(c_int, s0.startX) +% ((@as(c_int, s0.deltaX) *% t) >> 12));
                s1.offsetY = psx.conv(i16, @as(c_int, s0.startY) +% ((@as(c_int, s0.deltaY) *% t) >> 12));
                s1.scaleFixed12 = psx.conv(i16, @as(c_int, s0.startScaleFixed12) +% ((@as(c_int, s0.deltaScaleFixed12) *% t) >> 12));
                psx.setBits(s1, "brightness", psx.conv(u8, @as(c_int, s0.startBrightness) +% ((@as(c_int, s0.deltaBrightness) *% t) >> 12)));
            }

            if (s0.elapsedFrames >= s0.durationFrames) {
                s0.durationFrames = 0;
            }
        }
    }
}
