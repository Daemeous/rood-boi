//! Battle actor dispatch: forwards to vs_battle_queueActorValueLabel unless the actor slot is marked 0x80 (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_queueActorStatChangeNumber (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Calls vs_battle_queueActorValueLabel for actor slot arg0 unless its roomSpawnIndex is 0x80, except always for slot 0.
pub fn vs_battle_queueActorStatChangeNumber(arg0: c_int, arg1: c_int, arg2: c_int, arg3: c_int) callconv(.c) void {
    const actor = psx.at(v.g.vs_battle_actors(), arg0).*.?;
    if (@as(c_int, actor.roomSpawnIndex) != 0x80 or arg0 == 0) {
        c.vs_battle_queueActorValueLabel(arg0, arg1, arg2, arg3);
    }
}
