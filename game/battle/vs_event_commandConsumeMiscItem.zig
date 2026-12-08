//! Misc-count decrement helper of the battle overlay (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const c = @import("c_4A0A8");

const ConsumeMiscItem = extern struct {
    opcode: u8,
    itemId: [2]u8,
};

/// orig: vs_event_commandConsumeMiscItem (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Reads the short at `arg0 + 1` and decrements the battle misc count by it; returns 0.
pub fn vs_event_commandConsumeMiscItem(arg0: [*c]u8, arg1: c_short) callconv(.c) c_int {
    _ = arg1;
    const instruction: *ConsumeMiscItem = @ptrCast(arg0);
    _ = c.vs_battle_decreaseMiscCount(c.vs_battle_getShort(&instruction.itemId));
    return 0;
}
