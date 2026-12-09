//! Builds a 3-halfword record from a function-local allocation and bumps the
//! global record counter (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const v = @import("views_2842C");
const c = @import("c_2842C");

/// orig: vs_battle_queueWorldLockedLabel (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Fills a record from the three halfwords at `words`, tags it as kind 3, and counts it.
pub fn vs_battle_queueWorldLockedLabel(words: [*c]c_ushort) callconv(.c) c_int {
    const rec: *align(1) v.func_800962E4_t = @ptrCast(c.vs_battle_reserveFloatingLabel().?);
    rec.frame = 0;
    rec.kind = 3;
    rec.positionX = words[0];
    rec.positionY = words[1];
    rec.positionZ = words[2];
    v.g.vs_battle_floatingLabelCount().* +%= 1;
    return 0;
}
