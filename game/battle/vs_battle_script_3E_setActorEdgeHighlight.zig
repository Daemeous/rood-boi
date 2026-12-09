//! An event script opcode that sets or clears a pair of an actor's four-byte settings (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const psx = @import("common").psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_battle_script_3E_setActorEdgeHighlight (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Calls func_8009F940 for the actor of getShort(script + 1) with flag 1, script[3..6] and
/// script[7..9], or with flag 0 and no pointers when script[7..9] are all 0.
pub fn vs_battle_script_3E_setActorEdgeHighlight(script: [*c]u8, _: c_short) callconv(.c) c_int {
    var entries: [6]v.D_800F4538_unk58_2 = undefined;
    entries[0].red = script[7];
    entries[0].green = script[8];
    entries[0].blue = script[9];
    // entries[0].unk3 is uninitialised in the original and func_8009F940 copies all four bytes
    // into the actor (unk6F8.unk3): 0 here (PORTING.md §11.4).
    entries[0].unk3 = 0;
    if (entries[0].red | entries[0].green | entries[0].blue != 0) {
        entries[2].red = script[3];
        entries[2].green = script[4];
        entries[2].blue = script[5];
        entries[2].unk3 = script[6];
        c.func_8009F940(c.vs_event_resolveScriptActorReference(psx.conv(u16, c.vs_battle_getShort(script + 1))), 1, psx.cptr(c.D_800F4538_unk58_2, &entries[2]), psx.cptr(c.D_800F4538_unk58_2, &entries[0]));
    } else {
        c.func_8009F940(c.vs_event_resolveScriptActorReference(psx.conv(u16, c.vs_battle_getShort(script + 1))), 0, null, null);
    }
    return 0;
}
