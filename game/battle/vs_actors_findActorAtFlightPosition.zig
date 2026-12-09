//! Battle actor lookup by position (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_3A1A0");

/// orig: vs_actors_findActorAtFlightPosition (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Finds the slot from index 2 up to `arg0` whose actor is flagged and sits at the given position, or 0 if none does.
pub fn vs_actors_findActorAtFlightPosition(arg0: c_int, arg1: ?*v.SVECTOR) callconv(.c) c_int {
    const table = v.g.vs_actors_actorRecords();
    var i: c_int = 2;
    while (i < arg0) : (i +%= 1) {
        if (psx.at(table, i).*) |temp| {
            if (psx.getBits(&temp.instance, "motionLocked") != 0 and
                temp.instance.position.vx == arg1.?.vx and
                temp.instance.position.vy == arg1.?.vy and
                temp.instance.position.vz == arg1.?.vz)
            {
                return i;
            }
        }
    }
    return 0;
}
