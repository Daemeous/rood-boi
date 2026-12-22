//! Hit prerequisite that always passes: the action can always hit
//! (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");

/// orig: _hitPrerequisiteAlways0 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Hit prerequisite check that always succeeds, whatever the action and its argument.
/// orig: _hitPrerequisiteAlways1 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// orig: _hitPrerequisiteAlways2 (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// _hitPrerequisiteAlways1 is the same code (Hit prerequisite that always holds: returns 1 whatever the action and target).
/// _hitPrerequisiteAlways2 is the same code (Hit prerequisite that always holds: returns 1 whatever the action and argument).
pub fn hitPrerequisiteAlways0(_: ?*v.vs_action_t, _: [*c]u8) callconv(.c) c_int {
    return 1;
}
