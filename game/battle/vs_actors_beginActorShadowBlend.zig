//! Sets a unit's shadow radius expand/shrink state (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");

/// orig: vs_actors_beginActorShadowBlend (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Zeroes the shadow radius state when `arg1` is 0, else stores the rate deltas from the base rates.
pub fn vs_actors_beginActorShadowBlend(arg0: ?*v.D_800F4538_t, arg1: c_int) callconv(.c) void {
    const self = arg0.?;
    const a2: *v.D_800F4538_unk1864 = &self.shadowBlend;
    a2.radiusFrames = 0;
    if (arg1 == 0) {
        a2.radiusExpandRate = self.shadowRadiusExpandRate;
        a2.radiusShrinkRate = self.shadowRadiusShrinkRate;
        a2.level = 0;
    } else {
        a2.radiusExpandDelta = psx.conv(i16, @as(c_int, self.shadowRadiusExpandRate) -% @as(c_int, a2.radiusExpandRate));
        a2.radiusShrinkDelta = psx.conv(i16, @as(c_int, self.shadowRadiusShrinkRate) -% @as(c_int, a2.radiusShrinkRate));
        a2.levelDelta = psx.conv(i16, -%@as(c_int, a2.level));
    }
    a2.levelFrames = psx.conv(u8, arg1);
    a2.radiusFrames = psx.conv(u8, arg1);
}
