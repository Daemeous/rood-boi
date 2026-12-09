//! Samples an effect command's curve (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_shakeKeyTimer (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// keyTimer = vs_effects_segmentedEffectCurveDuration(the unk0_4 field of the command word after the current pair), as an i16.
pub fn vs_effects_shakeKeyTimer(command: ?*v.func_800D5780_t) callconv(.c) void {
    const cmd = command.?;
    const words: [*]u32 = @ptrCast(psx.get(cmd.keys).?);
    const entry: *v.func_800D57FC_t2 = @ptrCast(psx.at(words, @as(c_int, cmd.keyIndex) *% 2 +% 1));
    cmd.keyTimer = psx.conv(i16, c.vs_effects_segmentedEffectCurveDuration(@as(c_int, psx.getBits(entry, "unk0_4"))));
}
