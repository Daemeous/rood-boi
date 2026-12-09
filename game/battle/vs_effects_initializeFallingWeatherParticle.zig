//! Chooses a random start position for a battle actor from the room's section B data (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const nextRandom15 = @import("common").nextRandom15;
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_effects_initializeFallingWeatherParticle (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Sets a random position and facing for `arg0` within the room's section B bounds, or the full 4096 range without them.
pub fn vs_effects_initializeFallingWeatherParticle(arg0: ?*v.D_800F1DD4_t) callconv(.c) void {
    const out = arg0.?;
    const section = psx.get(v.g.vs_battle_roomData().sectionB);
    if (section) |s| {
        const base0: c_int = s.weatherArea[0].s16[0];
        const span0: c_int = s.weatherArea[1].s16[0];
        out.positionX = psx.conv(i16, base0 +% @rem(nextRandom15(), span0));

        const base1: c_int = s.weatherArea[0].s16[1];
        const span1: c_int = s.weatherArea[1].s16[1];
        out.positionZ = psx.conv(i16, base1 +% @rem(nextRandom15(), span1));
    } else {
        out.positionX = psx.conv(i16, @rem(nextRandom15(), 4096));
        out.positionZ = psx.conv(i16, @rem(nextRandom15(), 4096));
    }
    out.positionY = psx.conv(i16, @rem(nextRandom15(), 512) -% 2560);
    out.fallShift = 2;
    out.hasLanded = 0;
    out.swayPhase = 0;
    out.speed = psx.conv(u8, nextRandom15() & 0x7F);
}
