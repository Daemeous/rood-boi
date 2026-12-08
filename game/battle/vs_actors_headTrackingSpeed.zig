//! Sets the pad word of the headTracking vector in the battle data block, to 20 when collisionRadius is above 128 (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const v = @import("views_30DB0");

/// orig: vs_actors_headTrackingSpeed (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Sets headTracking's pad to 30, or to 20 when collisionRadius is above 128.
pub fn vs_actors_headTrackingSpeed(arg0: ?*v.D_800F4538_t) callconv(.c) void {
    arg0.?.headTracking.pad = 30;
    if (@as(c_int, arg0.?.collisionRadius) > 128) {
        arg0.?.headTracking.pad = 20;
    }
}
