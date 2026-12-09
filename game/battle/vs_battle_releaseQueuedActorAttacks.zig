//! Marks battle actors flagged 0x80 with commandOpcode 0x18 by setting their commandState to 8
//! (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");

/// orig: vs_battle_releaseQueuedActorAttacks (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Sets commandState to 8 on each battle actor in slots 0..15 whose commandState is 0x80 and commandOpcode is 0x18.
pub fn vs_battle_releaseQueuedActorAttacks() callconv(.c) void {
    var i: c_int = 0;
    while (i < 16) : (i +%= 1) {
        const actor = v.g.vs_battle_actors()[@intCast(i)];

        if (actor != null and actor.?.commandState == 0x80 and v.g.vs_battle_actors()[@intCast(i)].?.commandOpcode == 0x18) {
            actor.?.commandState = 8;
        }
    }
}
