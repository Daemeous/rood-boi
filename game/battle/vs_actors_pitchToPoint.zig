//! Elevation angle from an actor's ground point to a target point (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_actors_pitchToPoint (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Elevation angle from the ground point under `actor` to `point`, or 0 when there is no point.
pub fn vs_actors_pitchToPoint(actor: ?*v.D_800F4538_t, point: ?*v.SVECTOR) callconv(.c) c_int {
    var sp10: v.SVECTOR = undefined;
    const target = point orelse return 0;
    const self = actor.?;

    var var_s0: c_int = @as(c_int, target.vx) -% @as(c_int, self.instance.position.vx);
    var_s0 = var_s0 *% var_s0;
    var var_v1: c_int = @as(c_int, target.vz) -% @as(c_int, self.instance.position.vz);

    if (var_s0 < 0) {
        var_s0 = -%var_s0;
    }

    var_v1 = var_v1 *% var_v1;

    if (var_v1 < 0) {
        var_v1 = -%var_v1;
    }

    var_s0 = c.vs_gte_rsqrt(var_s0 +% var_v1);
    c.vs_actors_getBoneEndpointByIndex(@as(c_int, self.instance.slot), 0, psx.cptr(c.SVECTOR, &sp10), 0);
    return fixed_angle.atan2Angle(@as(c_int, target.vy) -% @as(c_int, sp10.vy), var_s0);
}
