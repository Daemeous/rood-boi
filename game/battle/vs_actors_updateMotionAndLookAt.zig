//! An actor's per-frame transform update: eases its scale, rotation and
//! position deltas, places it, and turns its head toward a target
//! (pc/src/game/BATTLE/BATTLE.PRG/44F14.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const pad = @import("common").pad;
const psx = common.psx;
const v = @import("views_44F14");
const c = @import("c_44F14");

/// PC (analog_move.c): after a tick's step of an eased move, its state, for the fraction of a unit the actor is drawn past its position.
const EaseStepFn = *const fn (c_int, *const [3]c_int, *const [3]c_int, c_int) callconv(.c) void;
fn easeStepped(a: *v.D_800F4538_t) void {
    const f = psx.weak(EaseStepFn, "pc_actor_ease_stepped") orelse return;
    const body = &a.unk0;
    const position = [3]c_int{ @as(c_int, body.position.vx), @as(c_int, body.position.vy), @as(c_int, body.position.vz) };
    const left = [3]c_int{ @as(c_int, body.unk34.vx), @as(c_int, body.unk34.vy), @as(c_int, body.unk34.vz) };
    f(@as(c_int, body.slot), &position, &left, @as(c_int, body.translationFrames));
}

fn word8(a: *v.D_800F4538_t) c_int {
    return psx.bitsAt(c_int, &a.unk0._bits_skip, 0).*;
}

/// The C's `apply:` tail: the head angles clamped to the actor's limit around the current ones.
fn apply(a: *v.D_800F4538_t, scratch: *v.actorTransformScratch, yaw0: c_int, pitch0: c_int) void {
    var yaw = yaw0;
    var pitch = pitch0;
    const limit: c_int = a.headTracking.pad;
    yaw -%= @as(i16, @bitCast(a.unk0.unk14));
    if (yaw > limit) yaw = limit;
    if (yaw < -%limit) yaw = -%limit;
    pitch -%= @as(i16, @bitCast(a.unk0.unk16));
    if (pitch > limit) pitch = limit;
    if (pitch < -%limit) pitch = -%limit;
    scratch.angleX = psx.conv(u16, @as(c_int, a.unk0.unk14) +% yaw);
    scratch.angleY = psx.conv(u16, @as(c_int, a.unk0.unk16) +% pitch);
    a.unk0.unk14 = scratch.angleX;
    a.unk0.unk16 = scratch.angleY;
}

fn wrapClamp(angle0: c_int) c_int {
    var angle = angle0;
    if (angle >= 0x800) angle -%= 0x1000;
    if (angle < -0x800) angle +%= 0x1000;
    if (angle > 800) angle = 800;
    if (angle < -800) angle = -800;
    return angle;
}

/// orig: vs_actors_updateMotionAndLookAt (pc/src/game/BATTLE/BATTLE.PRG/44F14.c)
/// Steps `actor`'s eased scale, rotation and movement (unless `arg1`), transforms it, and aims its head (scratch angles) at its look target.
pub fn vs_actors_updateMotionAndLookAt(actor: ?*v.D_800F4538_t, arg1: c_int) callconv(.c) void {
    const scratch: *v.actorTransformScratch = pad.xform(v.actorTransformScratch);
    const a = actor.?;
    const body = &a.unk0;

    if (body.scaleX == 0x1000 and body.scaleY == 0x1000 and body.scaleZ == 4096) {
        scratch.offset.vx = @as(i16, @bitCast(a.blendPose.turns[41].vx)) >> 1;
        scratch.offset.vy = @as(i16, @bitCast(a.blendPose.turns[41].vy)) >> 1;
        scratch.offset.vz = @as(i16, @bitCast(a.blendPose.turns[41].vz)) >> 1;
    } else {
        scratch.offset.vx = psx.conv(i16, @divTrunc(@as(c_int, a.blendPose.turns[41].vx) *% body.scaleY, 8192));
        scratch.offset.vy = psx.conv(i16, @divTrunc(@as(c_int, a.blendPose.turns[41].vy) *% body.scaleZ, 8192));
        scratch.offset.vz = psx.conv(i16, @divTrunc(@as(c_int, a.blendPose.turns[41].vz) *% body.scaleX, 8192));
    }
    scratch.offset.vx = psx.conv(i16, @divTrunc(@as(c_int, scratch.offset.vx) *% a.scale, 4096));
    scratch.offset.vy = psx.conv(i16, @divTrunc(@as(c_int, scratch.offset.vy) *% a.scale, 4096));
    scratch.offset.vz = psx.conv(i16, @divTrunc(@as(c_int, scratch.offset.vz) *% a.scale, 4096));

    if (arg1 == 0) {
        if (a.scaleFrames != 0) {
            const n: c_int = a.scaleFrames;
            var dx: c_int = @divTrunc(@as(c_int, body.scaleDelta.vx), n);
            body.scaleDelta.vx = psx.conv(i16, @as(c_int, body.scaleDelta.vx) -% dx);
            body.scaleX = psx.conv(i16, @as(c_int, body.scaleX) +% dx);
            dx = @divTrunc(@as(c_int, body.scaleDelta.vy), a.scaleFrames);
            body.scaleDelta.vy = psx.conv(i16, @as(c_int, body.scaleDelta.vy) -% dx);
            body.scaleY = psx.conv(i16, @as(c_int, body.scaleY) +% dx);
            dx = @divTrunc(@as(c_int, body.scaleDelta.vz), a.scaleFrames);
            body.scaleDelta.vz = psx.conv(i16, @as(c_int, body.scaleDelta.vz) -% dx);
            body.scaleZ = psx.conv(i16, @as(c_int, body.scaleZ) +% dx);
            a.scaleFrames -%= 1;
        }
        if (body.turnFrames != 0) {
            var dx: c_int = @divTrunc(@as(c_int, body.rotationStepX), body.turnFrames);
            body.rotationStepX = psx.conv(i16, @as(c_int, body.rotationStepX) -% dx);
            body.pitch = psx.conv(i16, (@as(c_int, body.pitch) +% dx) & 0xFFF);
            dx = @divTrunc(@as(c_int, body.facingDelta), body.turnFrames);
            body.facingDelta = psx.conv(i16, @as(c_int, body.facingDelta) -% dx);
            body.facing = psx.conv(i16, (@as(c_int, body.facing) +% dx) & 0xFFF);
            dx = @divTrunc(@as(c_int, body.rotationStepZ), body.turnFrames);
            body.rotationStepZ = psx.conv(i16, @as(c_int, body.rotationStepZ) -% dx);
            body.roll = psx.conv(i16, (@as(c_int, body.roll) +% dx) & 0xFFF);
            body.turnFrames -%= 1;
        }
        if (psx.getBits(a, "unk5B0_4") != 0) {
            a.blendPose.turns[0].vx = 0x800;
            a.pose.turns[0].vx = 0x800;
        }
        if (body.translationFrames != 0) {
            var dx: c_int = @divTrunc(@as(c_int, body.unk34.vx), body.translationFrames);
            body.unk34.vx = psx.conv(i16, @as(c_int, body.unk34.vx) -% dx);
            body.position.vx = psx.conv(i16, @as(c_int, body.position.vx) +% dx);
            dx = @divTrunc(@as(c_int, body.unk34.vy), body.translationFrames);
            body.unk34.vy = psx.conv(i16, @as(c_int, body.unk34.vy) -% dx);
            body.position.vy = psx.conv(i16, @as(c_int, body.position.vy) +% dx);
            dx = @divTrunc(@as(c_int, body.unk34.vz), body.translationFrames);
            body.unk34.vz = psx.conv(i16, @as(c_int, body.unk34.vz) -% dx);
            body.position.vz = psx.conv(i16, @as(c_int, body.position.vz) +% dx);
            body.translationFrames -%= 1;
            easeStepped(a);
            if (body.translationFrames == 0) {
                if (psx.getBits(body, "unkA_3") == 1) {
                    psx.setBits(body, "unkA_3", 0);
                    psx.setBits(body, "unk9_6", 0);
                    a.animationSet = 0xFF;
                }
                if (psx.getBits(body, "unkA_3") != 2) {
                    body.currentTileX = psx.conv(u8, @divTrunc(@as(c_int, body.position.vx), 128));
                    body.currentTileZ = psx.conv(u8, @divTrunc(@as(c_int, body.position.vz), 128));
                    _ = c.vs_field_gimmickSupportHeight(body.currentTileX, body.currentTileZ);
                    psx.setBits(a, "unk5AC_28", psx.conv(u4, psx.Global(u8, "vs_actors_supportingGimmickIndex").ptr().*));
                }
            }
        }
    }
    c.vs_actors_transformRootOffset(@ptrCast(a));
    if (word8(a) & 0x3F0000 == 0) {
        // The tile the actor stands on is remembered as the last touched one; its position (x, y, z and the pad) is saved in unk4C..unk52.
        body.lastTouchedTileX = body.currentTileX;
        body.unk61 = body.unk5D;
        body.lastTouchedTileZ = body.currentTileZ;
        body.unk63 = body.unk5F;
        body.unk4C = @bitCast([2]i16{ body.position.vx, body.position.vy });
        body.unk50 = body.position.vz;
        body.unk52 = body.position.pad;
        if (psx.getBits(body, "unkC_0") == 0) {
            a.savedPlacement = @bitCast([4]u8{ body.currentTileX, body.unk5D, body.currentTileZ, body.unk5F });
        }
        body.unk52 = body.facing;
    }

    if (a.headTrackTarget != -2) {
        track: {
            if (c.vs_event_eventPlaybackState() != 4) {
                var trackAnim = false;
                if (word8(a) < 0) {
                    return;
                }
                var dx: c_int = a.animationId;
                if (dx >= 100) {
                    dx -= 100;
                }
                if (word8(a) & 0x400000 != 0) {
                    if (@as(c_uint, @bitCast(dx -% 31)) < 8) trackAnim = true;
                } else if (word8(a) & 0x200000 != 0) {
                    if (@as(c_uint, @bitCast(dx -% 8)) < 27) trackAnim = true;
                } else if (dx == 0) {
                    break :track;
                } else if (dx == 1 or dx == 6 or dx == 13 or dx == 14 or dx == 17 or dx == 18) {
                    break :track;
                }
                if (!trackAnim) {
                    return apply(a, scratch, 0, 0);
                }
            }
        }
        var yaw: c_int = undefined;
        var pitch: c_int = undefined;
        if (a.headTrackTarget == -4) {
            pitch = a.headTracking.vx;
            yaw = a.headTracking.vy;
        } else if (a.headTrackTarget == -3) {
            pitch = @as(c_int, a.headTracking.vx) - body.pitch;
            yaw = @as(c_int, a.headTracking.vy) - body.facing;
        } else {
            var dx: c_int = undefined;
            var dz: c_int = undefined;
            if (a.headTrackTarget == -1) {
                dx = @as(c_int, a.headTracking.vx) - body.position.vx;
                dz = @as(c_int, a.headTracking.vz) - body.position.vz;
            } else {
                const other = psx.at(v.g.vs_actors_actorRecords(), a.headTrackTarget).*.?;
                dx = @as(c_int, other.unk0.position.vx) - body.position.vx;
                dz = @as(c_int, other.unk0.position.vz) - body.position.vz;
            }
            yaw = 0xC00 -% fixed_angle.atan2Angle(dz, dx);
            yaw &= 0xFFF;
            yaw -%= body.facing;
            dx *%= dx;
            if (dx < 0) dx = -%dx;
            dz *%= dz;
            if (dz < 0) dz = -%dz;
            dx = c.vs_gte_rsqrt(dx +% dz);
            if (a.headTrackTarget == -1) {
                dz = @as(c_int, a.headTracking.vy) - body.position.vy;
            } else {
                dz = @as(c_int, psx.at(v.g.vs_actors_actorRecords(), a.headTrackTarget).*.?.unk0.position.vy) - body.position.vy;
            }
            pitch = fixed_angle.atan2Angle(dx, dz);
            pitch -%= 0x400;
            pitch &= 0xFFF;
        }
        yaw = wrapClamp(yaw);
        pitch = wrapClamp(pitch);
        apply(a, scratch, yaw, pitch);
    } else if ((body.unk14 != 0 or body.unk16 != 0)) {
        apply(a, scratch, 0, 0);
    } else {
        scratch.angleX = 0;
        scratch.angleY = 0;
    }
}
