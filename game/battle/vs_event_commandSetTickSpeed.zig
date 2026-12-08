//! Passes byte 1 of its first argument to vs_state_selectTickSpeed (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const c = @import("c_4A0A8");

const SetTickSpeed = extern struct {
    opcode: u8,
    tickSpeed: u8,
};

/// orig: vs_event_commandSetTickSpeed (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Calls vs_state_selectTickSpeed with the byte after the first byte of `arg0`; returns 0.
pub fn vs_event_commandSetTickSpeed(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    const instruction: *const SetTickSpeed = @ptrCast(arg0);
    _ = c.vs_state_selectTickSpeed(instruction.tickSpeed);
    return 0;
}
