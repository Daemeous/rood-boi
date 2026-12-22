//! An action effect: marks the source entity's sourceResult 2 (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");

/// orig: vs_battle_actionEffectMarkSuccess33 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Sets the source entity's sourceResult to 2.
/// orig: vs_battle_actionEffectMarkSuccess36 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// orig: vs_battle_actionEffectMarkSuccess39 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// vs_battle_actionEffectMarkSuccess36 is the same code (Sets the source entity's sourceResult to 2).
/// vs_battle_actionEffectMarkSuccess39 is the same code (Sets the source entity's sourceResult to 2).
pub fn vs_battle_actionEffectMarkSuccess33(_: ?*v.vs_action_t, source: ?*v._hitEntity_t, _: ?*v._hitEntity_t, _: c_int, _: c_int) callconv(.c) c_int {
    psx.setBits(source.?, "sourceResult", 2);
    return 0; // no return statement in the C (the result register's leftover)
}
