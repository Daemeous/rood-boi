//! Script opcode: frees the sound effect queue slot named by the script's second byte
//! (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const common = @import("common");
const psx = common.psx;
const c = @import("c_4A0A8");

/// orig: vs_battle_script_freeSfxSlot (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Frees the sound effect queue slot at script byte 1. It returned 1 (the script waits) while the set's read was not in: a read is
/// in when it is queued, so it returns 0.
pub fn script_freeSfxSlot(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    // arg0[1] is a u_char: it widens to u_int (zero-extended) as the C argument.
    const slot: c_uint = psx.conv(c_uint, psx.at(arg0, @as(c_int, 1)).*);
    c.vs_main_freeSfxQueueSlot(slot);
    return 0;
}
