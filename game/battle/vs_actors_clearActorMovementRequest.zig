//! Clears the flags in the `turnState` block of a battle actor, keeping `unk0` set only when `unk0.unkF` is nonzero (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const v = @import("views_3A1A0");

/// orig: vs_actors_clearActorMovementRequest (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Resets the `turnState` block's counters and sets its flag from `unk0.unkF`.
pub fn vs_actors_clearActorMovementRequest(arg0: ?*v.D_800F4538_t) callconv(.c) void {
    const p = arg0.?;
    p.turnState.mode = 1;
    if (p.instance.slot == 0) {
        p.turnState.mode = 0;
    }
    p.turnState.direction = 0;
    p.turnState.distance = 0;
    p.turnState.facing = 0;
}
