//! Battle unit 4A0A8 (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c): a function that does nothing and returns 0.

/// orig: vs_battle_script_43_44_nop (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Does nothing; returns 0.
/// orig: vs_battle_script_BD_nop (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// vs_battle_script_BD_nop is the same code (Does nothing and returns 0).
/// orig: vs_battle_script_6F_setUnk (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// vs_battle_script_6F_setUnk is the same code: the two helpers it chooses between by arg0[1] do nothing.
/// orig: vs_event_scriptWaitForEventFile (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// vs_event_scriptWaitForEventFile is the same code now: it returned 1 (wait) while the event file's read was held and not in, and
/// a read is in when it is queued.
pub fn vs_battle_script_43_44_nop(_: [*c]u8, _: c_short) callconv(.c) c_int {
    return 0;
}
