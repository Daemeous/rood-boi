//! Advances a radial motion one frame: aims it at the centre and steps the state along its circle
//! (pc/src/game/BATTLE/BATTLE.PRG/7EE98.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const psx = common.psx;
const orbit = @import("arena_orbit.zig");
const v = @import("views_7EE98");
const c = @import("c_7EE98");

/// orig: vs_battle_aiUpdateBossRadialRetreat (pc/src/game/BATTLE/BATTLE.PRG/7EE98.c)
/// Advances a radial motion one frame; returns 1 when the motion has finished.
pub fn vs_battle_aiUpdateBossRadialRetreat(state: ?*v.vs_battle_aiState) callconv(.c) c_int {
    const st = state.?;
    const context = psx.get(st.object.D_800F4538_t).?;
    const motion = orbit.state().*.?;
    st.count470 = 0;
    psx.setBits(context, "rootKeyPinned", @intFromBool(motion.pathStep < 14)); // the active flag
    _ = c.vs_core_mathSquaredVectorLength(@as(c_int, 0x7C0) -% @as(c_int, st.position.v.vx), 0, @as(c_int, 0x7C0) -% @as(c_int, st.position.v.vz));
    switch (motion.phase) {
        0 => {
            motion.isOrbiting = 1;
            var angle: c_int = fixed_angle.atan2Angle(@as(c_int, st.position.v.vx) -% 0x7C0, @as(c_int, st.position.v.vz) -% 0x7C0) & 0xFFF;
            angle = -%angle;
            angle +%= 0xC00;
            motion.orbitAngle = psx.conv(i16, angle & 0xFFF);
            motion.pathStep = 0;
            motion.phase +%= 1;
            motion.startX = st.position.v.vx;
            motion.startZ = st.position.v.vz;
        },
        1 => {
            if (v.g.vs_battle_aiRadialRetreatPath()[motion.pathStep][0] == 0 and v.g.vs_battle_aiRadialRetreatPath()[motion.pathStep][1] == 0) {
                const actor: *v.radialMotionActor = @ptrCast(v.g.vs_actors_actorRecords()[0].?);
                if ((actor.flags & 0x70000) != 0) {
                    c.vs_battle_aiRecoverMovement(@ptrCast(st));
                    return 0;
                }
                motion.phase = 0;
                var angle: c_int = fixed_angle.atan2Angle(@as(c_int, 0x7C0) -% @as(c_int, st.position.v.vx), @as(c_int, 0x7C0) -% @as(c_int, st.position.v.vz)) & 0xFFF;
                angle = -%angle;
                angle +%= 0xC00;
                motion.heading = psx.conv(u16, angle & 0xFFF);
                psx.setBits(context, "rootKeyPinned", 0);
                return 1;
            }
        },
        else => {},
    }
    var angle: c_int = fixed_angle.cosineQ12(@as(c_int, motion.orbitAngle));
    st.moveX = (@as(c_int, st.position.v.vx) << 12) +% (@as(c_int, v.g.vs_battle_aiRadialRetreatPath()[motion.pathStep][0]) *% angle);
    angle = fixed_angle.sineQ12(@as(c_int, motion.orbitAngle));
    st.moveZ = (@as(c_int, st.position.v.vz) << 12) +% (@as(c_int, v.g.vs_battle_aiRadialRetreatPath()[motion.pathStep][0]) *% angle);
    st.moveY = (@as(c_int, st.position.v.vy) +% @as(c_int, v.g.vs_battle_aiRadialRetreatPath()[motion.pathStep][1])) << 12;
    c.vs_battle_aiIssueActorCommand(@ptrCast(st), 8);
    motion.distanceCached = 0;
    motion.pathStep +%= 1;
    return 0;
}
