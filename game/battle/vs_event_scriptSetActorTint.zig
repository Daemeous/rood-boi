//! An event script opcode that sets or clears an actor's three-byte setting (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const psx = @import("common").psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_event_scriptSetActorTint (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Calls vs_actors_setActorTint for the actor of getShort(script + 1) with script[3..5] as a
/// D_800F4538_unk58_2, or with no pointer when all three are 0.
pub fn vs_event_scriptSetActorTint(script: [*c]u8, _: c_short) callconv(.c) c_int {
    var setting: v.D_800F4538_unk58_2 = undefined;
    setting.red = script[3];
    setting.green = script[4];
    setting.blue = script[5];
    // code is uninitialised in the original and vs_actors_setActorTint copies all four bytes into the
    // actor (the actor tint record): 0 here (PORTING.md §11.4).
    setting.code = 0;
    if (setting.red | setting.green | setting.blue != 0) {
        _ = c.vs_actors_setActorTint(c.vs_event_resolveScriptActorReference(psx.conv(u16, c.vs_battle_getShort(script + 1))), psx.cptr(c.D_800F4538_unk58_2, &setting));
    } else {
        _ = c.vs_actors_setActorTint(c.vs_event_resolveScriptActorReference(psx.conv(u16, c.vs_battle_getShort(script + 1))), null);
    }
    return 0;
}
