//! An action effect that does nothing (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");

/// orig: vs_battle_actionEffectNone0 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// The empty action effect.
/// orig: _invalidHitFunction (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// orig: vs_battle_actionEffectNone67 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// orig: vs_battle_actionEffectNone68 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// orig: vs_battle_actionEffectNone69 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// _invalidHitFunction is the same code (The invalid hit function (index 0 of _hitFunctions): returns no value).
/// vs_battle_actionEffectNone67 is the same code (The empty action effect).
/// vs_battle_actionEffectNone68 is the same code (The empty action effect).
/// vs_battle_actionEffectNone69 is the same code (The empty action effect).
pub fn vs_battle_actionEffectNone0(_: ?*v.vs_action_t, _: ?*v._hitEntity_t, target: ?*v._hitEntity_t, _: c_int, _: c_int) callconv(.c) c_int {
    _ = target;
    return 0; // no return statement in the C (the game's object returns 0)
}
