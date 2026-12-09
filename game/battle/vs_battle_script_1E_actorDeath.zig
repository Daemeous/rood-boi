//! An event script opcode over an actor set (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const psx = @import("common").psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_battle_script_1E_actorDeath (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Calls vs_battle_triggerActorDeath(actor, script[3]) for each actor of the script's reference getShort(script + 1).
pub fn vs_battle_script_1E_actorDeath(script: [*c]u8, _: c_short) callconv(.c) c_int {
    var set: v.vs_event_ActorSelection = undefined;
    c.vs_event_buildScriptActorSelection(psx.conv(u16, c.vs_battle_getShort(script + 1)), psx.cptr(c.vs_event_ActorSelection, &set));
    while (true) {
        const actor: c_int = c.vs_event_nextScriptSelectedActor(psx.cptr(c.vs_event_ActorSelection, &set));
        if (actor == 1) break;
        c.vs_battle_triggerActorDeath(actor, script[3]);
    }
    return 0;
}
