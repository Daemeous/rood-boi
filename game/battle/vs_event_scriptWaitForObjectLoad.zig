//! Battle stub that reports whether vs_battle_queryFreeObjectDataSlot returns a positive value (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const c = @import("c_4A0A8");

/// orig: vs_event_scriptWaitForObjectLoad (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Returns 1 when vs_battle_queryFreeObjectDataSlot() is greater than 0, else 0.
pub fn vs_event_scriptWaitForObjectLoad(_: [*c]u8, _: c_short) callconv(.c) c_int {
    return if (c.vs_battle_queryFreeObjectDataSlot() > 0) 1 else 0;
}
