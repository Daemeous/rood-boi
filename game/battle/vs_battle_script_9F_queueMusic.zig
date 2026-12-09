//! Battle helper in pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c: stores script byte 1 and passes it on.
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_battle_script_9F_queueMusic (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Stores byte 1 of the script in vs_event_musicSlot, passes it to vs_main_queueMusicSlot, and returns 0.
pub fn vs_battle_script_9F_queueMusic(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    const value: u8 = arg0[1];
    v.g.vs_event_musicSlot().* = value;
    _ = c.vs_main_queueMusicSlot(@as(c_int, value));
    return 0;
}
