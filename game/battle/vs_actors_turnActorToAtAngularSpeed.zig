//! Works out the number of ticks an actor needs to turn to a target facing
//! (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");
const c = @import("c_40564");

/// orig: vs_actors_turnActorToAtAngularSpeed (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Takes the shortest signed turn from actor `index`'s facing to `angle`, then passes it with the ticks at `rate` to vs_actors_setActorYawTurn.
pub fn vs_actors_turnActorToAtAngularSpeed(index: c_int, angle: c_short, rate: c_int) callconv(.c) void {
    // The C does not bound the index: psx.at keeps the unchecked element address.
    const actor = (psx.at(v.g.vs_actors_actorRecords(), index).* orelse return);

    var gap: i16 = psx.conv(i16, @as(c_int, angle) -% @as(c_int, actor.instance.facing));

    if (@as(c_int, gap) > 4096 / 2) {
        gap = psx.conv(i16, @as(c_int, gap) -% 4096);
    }
    if (@as(c_int, gap) < -4096 / 2) {
        gap = psx.conv(i16, @as(c_int, gap) +% 4096);
    }

    var magnitude: c_int = @as(c_int, gap);
    magnitude = if (magnitude >= 0) magnitude else -%magnitude;

    var divisor: c_int = rate;
    divisor = if (divisor >= 0) divisor else -%divisor;

    // divisor is 0 only when the C divides by zero: the trap is the same stop.
    var ticks: c_int = @divTrunc(magnitude, divisor);
    if (@rem(magnitude, divisor) != 0) {
        ticks +%= 1;
    }

    c.vs_actors_setActorYawTurn(index, gap, ticks);
}
