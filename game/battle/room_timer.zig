//! The room's section-12 timer (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const c = @import("c_146C");

/// orig: vs_field_freezeRoomGimmicksTemporarily (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Starts the section-12 timer at 180 ticks (an event script opcode's action).
/// orig: vs_effects_pauseMovingRoomObjects (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// vs_effects_pauseMovingRoomObjects is the same code: the original's wrapper of it (the same body once inlined).
pub fn startSection12Timer() callconv(.c) void {
    c.vs_field_freezeMovingPlatforms(0xB4);
}
