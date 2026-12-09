//! Copies two packed fields from a table entry into a state record (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");

/// orig: vs_effects_particleKeyTimingOf (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Loads keyParameter and keyTimer from the table entry at index unk6 of the table at unk0.
pub fn vs_effects_particleKeyTimingOf(arg0: ?*v.func_800D5780_t) callconv(.c) void {
    const a = arg0.?;
    const base: [*]v.func_800D57FC_t = @ptrCast(psx.get(a.keys).?);
    // The index is re-read from a.unk6 for each store, as the C reads arg0->unk6 each time.
    a.keyParameter = psx.conv(i32, psx.getBits(psx.at(base, a.keyIndex), "unk0_20"));
    a.keyTimer = psx.conv(i16, psx.getBits(psx.at(base, a.keyIndex), "unk0_8"));
}
