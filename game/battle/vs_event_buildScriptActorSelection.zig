//! The event script's actor-reference set (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const psx = @import("common").psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_event_buildScriptActorSelection (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Fills set with the actors a script reference names: with bit 0x2000, every live actor slot
/// (0x2003: only the hostile ones); otherwise the one actor vs_event_resolveScriptActorReference resolves.
pub fn vs_event_buildScriptActorSelection(ref: u16, set: *v.vs_event_ActorSelection) callconv(.c) void {
    var count: i16 = 0;
    set.remainingCount = 0;
    set.cursor = 0;
    if ((ref & 0x2000) != 0) {
        var allegiance: i16 = -1;
        if (ref == 0x2003) allegiance = 4;
        var i: i16 = 0;
        while (i < 17) : (i += 1) { // i < 17: no overflow
            if (c.vs_actors_isBattleActorSlot(i)) |p| {
                const actor: *v.vs_battle_actor = @ptrCast(@alignCast(p));
                if (allegiance < 0 or @as(c_int, actor.allegiance) == allegiance) {
                    set.actorIds[@intCast(count)] = psx.conv(u8, i); // count <= i < 17: inside actorIds[22]
                    count += 1;
                    set.remainingCount +%= 1;
                }
            }
        }
        return;
    }
    set.remainingCount +%= 1;
    set.actorIds[0] = psx.conv(u8, c.vs_event_resolveScriptActorReference(ref));
}
