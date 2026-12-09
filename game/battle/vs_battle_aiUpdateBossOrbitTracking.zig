//! Tracking camera motion: orbits the camera around the battle centre and eases its facing toward the player (pc/src/game/BATTLE/BATTLE.PRG/7EE98.c).
const nextRandom15 = @import("common").nextRandom15;
const fixed_angle = @import("common").fixed_angle;
const psx = @import("common").psx;
const orbit = @import("arena_orbit.zig");
const v = @import("views_7EE98");
const c = @import("c_7EE98");

fn abs32(x: c_int) c_int {
    return if (x >= 0) x else 0 -% x;
}

/// orig: vs_battle_aiUpdateBossOrbitTracking (pc/src/game/BATTLE/BATTLE.PRG/7EE98.c)
/// Moves the tracking camera for one frame: its orbit radius, height, facing and target point.
pub fn vs_battle_aiUpdateBossOrbitTracking(state: ?*v.vs_battle_aiState) callconv(.c) void {
    const st = state.?;
    const motion = orbit.state().*.?;
    const rate = v.g.vs_battle_aiOrbitAngularVelocity();
    const drift = v.g.vs_battle_aiOrbitHeightOffset();

    if (motion.started == 0) {
        var initialAngle: c_int = fixed_angle.atan2Angle(0x7C0 -% @as(c_int, st.position.v.vx), 0x7C0 -% @as(c_int, st.position.v.vz)) & 0xFFF;
        initialAngle = -%initialAngle;
        initialAngle +%= 0xC00;
        motion.heading = psx.conv(u16, initialAngle & 0xFFF);
        motion.savedHeight = st.position.v.vy;
        motion.started = 1;
    }
    if (motion.distanceCached == 0) {
        motion.distanceSquared = psx.conv(i32, c.vs_core_mathSquaredVectorLength(0x7C0 -% @as(c_int, st.position.v.vx), 0, 0x7C0 -% @as(c_int, st.position.v.vz)));
        motion.distanceCached +%= 1;
    }
    psx.setBits(psx.get(st.object.D_800F4538_t).?, "rootKeyPinned", 0); // the radial motion's active flag

    var radius: c_int = c.vs_gte_rsqrt(motion.distanceSquared);
    if (radius < 1024) radius +%= 32;
    if (radius > 1024) radius -%= 32;
    var difference: c_int = radius -% 1024;
    if (difference < 0) difference = -%difference;
    if (difference < 32) radius = 1024;
    motion.distanceSquared = radius *% radius;

    const centerX: c_int = 0x7C0000;
    difference = @as(c_int, motion.savedHeight) -% 160;
    if (difference < 0) difference = -%difference;
    if (difference < 16) {
        motion.savedHeight = 160;
    } else if (motion.savedHeight < 160) {
        motion.savedHeight = psx.conv(i16, @as(c_int, motion.savedHeight) +% 12);
    } else {
        motion.savedHeight = psx.conv(i16, @as(c_int, motion.savedHeight) -% 12);
    }
    const centerY: c_int = @as(c_int, motion.savedHeight) << 12;
    const centerZ: c_int = 0x7C0000;

    const player: *align(1) v.trackingMotionActor = @ptrCast(v.g.vs_actors_actorRecords()[0].?);
    const playerAngle = fixed_angle.atan2Angle(0x7C0 -% @as(c_int, player.x), 0x7C0 -% @as(c_int, player.z));
    const currentAngle = fixed_angle.atan2Angle(0x7C0 -% @as(c_int, st.position.v.vx), 0x7C0 -% @as(c_int, st.position.v.vz));

    const hit = c.vs_battle_aiIsBossActionReady(@ptrCast(st)) != 0 and c.vs_battle_aiIsEngagementReady(@ptrCast(st)) != 0;
    const tracking = hit;
    const heading: c_int = if (hit) playerAngle else playerAngle +% 0x800;

    const sign: c_int = if (rate.* >= 0) 1 else -1;
    const cosCurrent = fixed_angle.cosineQ12(-%currentAngle +% 0xC00);
    const sinTarget = fixed_angle.sineQ12(-%heading +% 0xC00);
    const sinCurrent = fixed_angle.sineQ12(-%currentAngle +% 0xC00);
    const cosTarget = fixed_angle.cosineQ12(-%heading +% 0xC00);
    const aligned = ((cosCurrent *% sinTarget -% sinCurrent *% cosTarget) *% sign) >= 0;

    var delta: c_int = undefined;
    if (aligned) {
        if (abs32(rate.*) > 0x280000) {
            delta = @divTrunc(rate.*, 8) +% (sign << 16);
        } else {
            delta = sign << 16;
        }
    } else {
        delta = @divTrunc(rate.*, 4) +% (sign << 16);
    }
    if (tracking or fixed_angle.cosineQ12(currentAngle -% heading) < fixed_angle.cosineQ12(222)) {
        if (!aligned) delta = -%delta;
    }
    rate.* +%= delta;

    const newSign: c_int = if (rate.* >= 0) 1 else -1;
    if (abs32(rate.*) > 0x820000) rate.* = newSign *% 0x820000;

    const stats = psx.get(st.stats.trackingMotionStats).?;
    const ratio = @divTrunc(@as(c_int, stats.current) << 16, @as(c_int, stats.maximum));

    if (motion.cooldown == 0) {
        var trigger = false;
        if ((motion.healthPhase == 0 and ratio < 0xC000) or (motion.healthPhase == 1 and ratio < 0x4000)) {
            motion.healthPhase +%= 1;
            trigger = true;
        } else if (abs32(rate.*) < 0x40000 and tracking and drift.* < 30 and (nextRandom15() & 511) == 0) {
            trigger = true;
        }
        if (trigger) motion.requested = 1;
    }

    motion.heading = psx.conv(u16, @as(c_int, motion.heading) +% (rate.* >> 16));
    const facing: c_int = @as(c_int, motion.heading);
    st.movementTargetId = 0;
    const trigCos = fixed_angle.cosineQ12(facing);
    st.moveX = centerX +% radius *% trigCos;
    const trigSin = fixed_angle.sineQ12(facing);
    st.moveZ = centerZ +% radius *% trigSin;

    var denominator: c_int = undefined;
    var scale: c_int = undefined;
    if (tracking) {
        if (aligned) {
            denominator = currentAngle -% playerAngle;
            scale = -80 -% drift.*;
        } else {
            const oppositeAngle = currentAngle -% 0x800;
            denominator = playerAngle -% oppositeAngle;
            scale = 300 -% drift.*;
        }
    } else if (aligned) {
        const oppositeAngle = currentAngle -% 0x800;
        denominator = playerAngle -% oppositeAngle;
        scale = 300 -% drift.*;
    } else {
        denominator = abs32(rate.*) >> 16;
        scale = 10;
    }
    denominator &= 0xFFF;
    if (denominator > 0x800) denominator = 0x1000 -% denominator;
    if (denominator == 0) {
        denominator = 1;
        scale = 0;
    }

    const magnitude = abs32(rate.*);
    var correction = @divTrunc(magnitude *% scale, denominator);
    if (abs32(correction) > magnitude *% 4) {
        correction = (correction >> 31) *% magnitude *% 4;
    }
    drift.* +%= correction >> 16;
    if (drift.* < -100) drift.* = -100;
    if (drift.* > 500) drift.* = 500;

    st.moveY = centerY -% (drift.* << 12);
    if (st.moveY >= 0xFF000) st.moveY = 0xFF000;
    c.vs_battle_aiIssueActorCommand(@ptrCast(st), 8);
}
