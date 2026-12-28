//! Script opcode: clears the music load slot named by the script's first argument byte (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const c = @import("c_4A0A8");

/// orig: vs_battle_script_clearMusicLoadSlot (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Clears the music load slot in script byte 1. It returned 1 (the script waits) while the file's read was not in: a read is in
/// when it is queued, so it returns 0.
pub fn script_clearMusicLoadSlot(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    const slot: c_uint = arg0[1];
    c.vs_main_clearMusicLoadSlot(slot);
    return 0;
}
