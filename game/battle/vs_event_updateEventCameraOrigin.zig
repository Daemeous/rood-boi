//! Sets the view vector at unk1EC from the vector vs_actors_actorPlacement looks up for the
//! index in unk1E8 (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_event_updateEventCameraOrigin (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Zeroes the view vector for index 0x2000, else sets it from the looked-up vector in 4.12 fixed point.
pub fn vs_event_updateEventCameraOrigin() callconv(.c) void {
    var sp10: v.func_8006EBF8_t = undefined;

    if (v.g.vs_event_camera().*.?.originActorId == 0x2000) {
        v.g.vs_event_camera().*.?.originOffset.vz = 0;
        v.g.vs_event_camera().*.?.originOffset.vy = 0;
        v.g.vs_event_camera().*.?.originOffset.vx = 0;
        return;
    }
    _ = c.vs_actors_actorPlacement(@as(c_int, v.g.vs_event_camera().*.?.originActorId), &sp10);
    v.g.vs_event_camera().*.?.originOffset.vx = @as(c_int, sp10.location.position.vx) *% 4096;
    v.g.vs_event_camera().*.?.originOffset.vy = @as(c_int, sp10.location.position.vy) *% 4096;
    v.g.vs_event_camera().*.?.originOffset.vz = @as(c_int, sp10.location.position.vz) *% 4096;
}
