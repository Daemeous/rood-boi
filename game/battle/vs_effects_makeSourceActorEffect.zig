//! Requests effect 56 (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const std = @import("std");
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_makeSourceActorEffect (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// vs_effects_beginSecondaryEffects of a zeroed effect-56 request (the ROOD_PC zeroing) with vs_battle_legacyUnreferencedByte in unk8's first byte.
pub fn vs_effects_makeSourceActorEffect() callconv(.c) void {
    var request = std.mem.zeroes(v.func_800CF0E8_t); // the ROOD_PC branch zeroes the request
    request.effectId = 56;
    request.count = 1;
    request.sourceType = 4;
    request.sourceValueHigh.u8[0] = 0;
    request.firstTargetType = 5;
    request.firstTargetValueLow.u16 = 0;
    request.firstTargetValueHigh.u16 = 0;
    request.firstTargetPositionZ = 0;
    request.otherCount = 0;
    request.sourceValueLow.u8[0] = v.g.vs_battle_legacyUnreferencedByte().*;
    _ = c.vs_effects_beginSecondaryEffects(@ptrCast(&request), 0);
}
