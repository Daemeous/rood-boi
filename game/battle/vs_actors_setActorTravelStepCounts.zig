//! Sets two 16-bit fields of a vs_actors_actorRecords table entry (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");

/// orig: vs_actors_setActorTravelStepCounts (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Sets moveRate and turnRate of table entry arg0 (negative values become 1); an empty entry is left alone.
pub fn vs_actors_setActorTravelStepCounts(arg0: c_int, arg1: c_int, arg2: c_int) callconv(.c) void {
    // The C indexes vs_actors_actorRecords without a bounds check.
    const temp_a0 = psx.at(v.g.vs_actors_actorRecords(), arg0).* orelse return;

    var value1 = arg1;
    if (value1 < 0) {
        value1 = 1;
    }
    temp_a0.moveRate = psx.conv(u16, value1);

    var value2 = arg2;
    if (value2 < 0) {
        value2 = 1;
    }
    temp_a0.turnRate = psx.conv(u16, value2);
}
