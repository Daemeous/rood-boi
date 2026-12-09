//! Steps two per-slot counters of the 44F14 unit's state block toward their targets (pc/src/game/BATTLE/BATTLE.PRG/44F14.c).
const psx = @import("common").psx;
const v = @import("views_44F14");

/// orig: vs_actors_advanceShadowBlend (pc/src/game/BATTLE/BATTLE.PRG/44F14.c)
/// Moves a fraction of the remaining value of two pairs of counters at `arg0.shadowBlend` each frame, and masks the shadow angle to 12 bits.
pub fn vs_actors_advanceShadowBlend(arg0: ?*v.D_800F45E0_t) callconv(.c) void {
    const a2 = &arg0.?.shadowBlend;

    if (a2.levelFrames != 0) {
        const temp_lo: c_int = @divTrunc(@as(c_int, a2.levelDelta), @as(c_int, a2.levelFrames));
        a2.levelDelta = psx.conv(i16, @as(c_int, a2.levelDelta) -% temp_lo);
        a2.level = psx.conv(u16, @as(c_int, a2.level) +% temp_lo);
        a2.levelFrames -%= 1;
    }

    a2.level &= 0xFFF;

    if (a2.radiusFrames != 0) {
        var temp_lo: c_int = @divTrunc(@as(c_int, a2.radiusExpandDelta), @as(c_int, a2.radiusFrames));
        a2.radiusExpandDelta = psx.conv(i16, @as(c_int, a2.radiusExpandDelta) -% temp_lo);
        a2.radiusExpandRate = psx.conv(u16, @as(c_int, a2.radiusExpandRate) +% temp_lo);
        temp_lo = @divTrunc(@as(c_int, a2.radiusShrinkDelta), @as(c_int, a2.radiusFrames));
        a2.radiusShrinkDelta = psx.conv(i16, @as(c_int, a2.radiusShrinkDelta) -% temp_lo);
        a2.radiusShrinkRate = psx.conv(u16, @as(c_int, a2.radiusShrinkRate) +% temp_lo);
        a2.radiusFrames -%= 1;
    }
}
