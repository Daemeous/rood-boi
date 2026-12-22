//! Hit-prerequisite check that always passes (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");

/// orig: _hitPrerequisiteNever0 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Hit prerequisite that is never met: always returns 0.
/// orig: _hitPrerequisiteNever1 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// orig: _hitPrerequisiteNever2 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// orig: _hitPrerequisiteNever3 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// orig: _hitPrerequisiteUnused0 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// orig: _hitPrerequisiteUnused1 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// orig: _hitPrerequisiteUnused2 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// _hitPrerequisiteNever1 is the same code (Hit prerequisite that always fails: returns 0 whatever the action and target).
/// _hitPrerequisiteNever2 is the same code (Hit prerequisite that always fails: returns 0 and touches no state).
/// _hitPrerequisiteNever3 is the same code (Hit prerequisite that never allows the hit: always returns 0).
/// _hitPrerequisiteUnused0 is the same code (An unused attack prerequisite (index 37 of _attackPrerequisiteFunctions): returns no value).
/// _hitPrerequisiteUnused1 is the same code (An unused attack prerequisite (index 38 of _attackPrerequisiteFunctions): returns no value (0 in the object)).
/// _hitPrerequisiteUnused2 is the same code (An unused attack prerequisite (index 39 of _attackPrerequisiteFunctions): returns no value (0 in the object)).
pub fn hitPrerequisiteNever0(_: ?*v.vs_action_t, _: [*c]u8) callconv(.c) c_int {
    return 0;
}
