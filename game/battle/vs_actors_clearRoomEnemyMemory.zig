//! Clears the 146C counter and its record table (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_actors_clearRoomEnemyMemory (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Zeroes vs_state_currentRoomStateSlot and the four-entry record table at vs_state_recentRoomEnemyStates.
pub fn vs_actors_clearRoomEnemyMemory() callconv(.c) void {
    v.g.vs_state_currentRoomStateSlot().* = 0;
    c.vs_main_bzero(@ptrCast(v.g.vs_state_recentRoomEnemyStates()), @intCast(@sizeOf([4]v.vs_state_RoomEnemyStates)));
    c.pc_difficulty_scene_now(); // enemy difficulty (pc/src/enemy_difficulty.c)
}
