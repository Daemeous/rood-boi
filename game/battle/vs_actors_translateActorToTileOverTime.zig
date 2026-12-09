//! Refreshes a battle object's tile position from a field record (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");
const c = @import("c_40564");

/// orig: vs_actors_translateActorToTileOverTime (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Runs the slot's pre-update call, then copies the record's tile X, Z and currentTileLayer into the slot.
pub fn vs_actors_translateActorToTileOverTime(arg0: c_int, arg1: ?*v.func_8006EBF8_t_fields, arg2: c_int) callconv(.c) void {
    const temp_s0 = psx.at(v.g.vs_actors_actorRecords(), arg0).*;

    if (temp_s0) |t| {
        c.vs_actors_setActorTileTranslation(arg0, @ptrCast(arg1), arg2, psx.conv(c_int, t.moveRate));
        const fields = arg1.?;
        t.instance.currentTileX = psx.getBits(fields, "tileX");
        t.instance.currentTileLayer = psx.getBits(fields, "tileLayer");
        t.instance.currentTileZ = psx.getBits(fields, "tileZ");
    }
}
