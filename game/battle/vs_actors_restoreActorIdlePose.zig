//! Calls vs_actors_restoreActorBasePose for a battle actor slot whose animation is not 0x63 or 0xC7 (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_actors_restoreActorIdlePose (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Ends the slot's current animation through vs_actors_restoreActorBasePose unless it is playing animation 0x63 or 0xC7; an empty slot is ended.
/// orig: vs_actors_returnActorToIdle (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// vs_actors_returnActorToIdle is the same code: the original's wrapper of it (the same body once inlined).
pub fn vs_actors_restoreActorIdlePose(arg0: c_int) callconv(.c) void {
    // arg0 is not checked against the 17 slots: psx.at indexes as the C does.
    const enemy = psx.at(v.g.vs_actors_actorRecords(), arg0).*;

    // ROOD_PC: an empty slot is ended here, not read through NULL.
    if (enemy == null) {
        c.vs_actors_restoreActorBasePose(arg0, 1);
        return;
    }

    const animationId = enemy.?.animationId;
    if (animationId != 0x63 and animationId != 0xC7) {
        c.vs_actors_restoreActorBasePose(arg0, 1);
    }
}
