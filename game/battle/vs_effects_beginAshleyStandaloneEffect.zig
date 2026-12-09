//! Requests a battle effect through vs_effects_beginActionEffect and resets the tick speed (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const std = @import("std");
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_effects_beginAshleyStandaloneEffect (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Starts effect `effectId` with a zeroed request, then sets the tick speed and calls vs_battle_setHudHidden(1) and vs_field_setMinimapVisible(0).
pub fn vs_effects_beginAshleyStandaloneEffect(arg0: c_int) callconv(.c) void {
    // ROOD_PC: the request is zeroed first, since vs_effects_beginSecondaryEffects copies all of it.
    var sp10 = std.mem.zeroes(v.func_800CF0E8_t);

    sp10.effectId = psx.conv(u16, arg0);
    v.g.vs_battle_execMode().* = 4;
    sp10.count = 1;
    sp10.otherCount = 0;
    sp10.sourceType = 4;
    sp10.sourceValueLow.u8[0] = 0;
    sp10.sourceValueLow.u8[1] = 0;
    sp10.sourceValueHigh.u8[0] = 0;
    sp10.firstTargetType = 4;
    sp10.firstTargetValueLow.u8[0] = 0;
    sp10.firstTargetValueLow.u8[1] = 0;
    sp10.firstTargetValueHigh.u8[0] = 0;
    sp10.position.vz = 0;
    sp10.position.vy = 0;
    sp10.position.vx = 0;
    _ = c.vs_effects_beginActionEffect(psx.cptr(c.func_800CF0E8_t, &sp10), 0, 0);
    v.g.vs_gametime_tickspeed().* = 4;
    c.vs_battle_setHudHidden(1);
    _ = c.vs_field_setMinimapVisible(0);
}
