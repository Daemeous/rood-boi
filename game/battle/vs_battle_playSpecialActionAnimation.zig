//! Turns an actor to face a target, or picks its reaction animation and a
//! height class for a target (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_battle_playSpecialActionAnimation (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Mode 0 turns actor `actorId` to face `target`; mode 1 picks its reaction to `target`.
pub fn vs_battle_playSpecialActionAnimation(actorId: c_int, target: ?*v.SVECTOR, mode: c_int) callconv(.c) void {
    const actor: ?*v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), actorId).*;

    if (mode == 0) {
        // The C dereferences actor unconditionally in this mode.
        const a = actor.?;
        var facingDelta: c_int = 0;
        if (target) |t| {
            const dx: c_int = @as(c_int, t.vx) -% @as(c_int, a.instance.position.vx);
            const dz: c_int = @as(c_int, t.vz) -% @as(c_int, a.instance.position.vz);
            var angle: c_int = undefined;
            if (dx == 0 and dz == 0) {
                angle = @as(c_int, a.instance.facing);
            } else {
                angle = (0xC00 -% fixed_angle.atan2Angle(dz, dx)) & 0xFFF;
            }
            angle -%= @as(c_int, a.instance.facing);
            if (angle > 0x800) {
                angle -%= 0x1000;
            } else if (angle < -0x800) {
                angle +%= 0x1000;
            }
            facingDelta = angle;
        }
        a.instance.facingDelta = psx.conv(i16, facingDelta);
        a.instance.turnFrames = 0xA;
        if (a.collisionRadius >= 0x80) {
            a.instance.turnFrames = 0x14;
        }
        var animation: [*c]u16 = null;
        _ = c.vs_actors_findActorAnimationHeader(@ptrCast(actor), 0xBF, &animation);
        var value: c_int = 0xBF;
        if (animation == null) {
            value = 0xC1;
        }
        _ = c.vs_actors_playActorAnimation(actorId, value, 0, 8);
        _ = c.vs_actors_headTrackingSpeed(@ptrCast(a));
        return;
    } else if (mode == 1) {
        var animation: [*c]u16 = null;
        _ = c.vs_actors_findActorAnimationHeader(@ptrCast(actor), 0xFF, &animation);
        if (animation == null) {
            // Re-read the slot: the call above may have changed it.
            const fallback: ?*v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), actorId).*;
            if (fallback) |fb| {
                fb.instance.facingDelta = psx.conv(i16, c.vs_actors_actorFacingDeltaToPoint(@ptrCast(fb), @ptrCast(target)));
                fb.instance.turnFrames = 0xA;
                if (fb.collisionRadius >= 0x81) {
                    fb.instance.turnFrames = 0x14;
                }
                const pitch: c_int = c.vs_actors_pitchToPoint(@ptrCast(fb), @ptrCast(target));
                var reactionAnimation: c_int = 0x48;
                if (pitch >= -0xE4) {
                    reactionAnimation = 0x49;
                    if (pitch >= 0xAC) {
                        reactionAnimation = 0x4A;
                    }
                }
                _ = c.vs_actors_playActorAnimation(actorId, reactionAnimation, 0, 6);
                _ = c.vs_actors_headTrackingSpeed(@ptrCast(fb));
                return;
            }
        } else {
            // The C dereferences actor unconditionally in this branch.
            const act = actor.?;
            var origin: v.SVECTOR = undefined;
            var verticalAngle: c_int = 0;
            if (target) |t| {
                var value: c_int = @as(c_int, t.vx) -% @as(c_int, act.instance.position.vx);
                value = value *% value;
                verticalAngle = @as(c_int, t.vz) -% @as(c_int, act.instance.position.vz);
                if (value < 0) {
                    value = -%value;
                }
                verticalAngle = verticalAngle *% verticalAngle;
                if (verticalAngle < 0) {
                    verticalAngle = -%verticalAngle;
                }
                value = c.vs_gte_rsqrt(value +% verticalAngle);
                _ = c.vs_actors_getBoneEndpointByIndex(@as(c_int, act.instance.slot), 0, @ptrCast(&origin), 0);
                verticalAngle = fixed_angle.atan2Angle(
                    @as(c_int, t.vy) -% @as(c_int, origin.vy),
                    value,
                );
            }
            if (verticalAngle < -0xE4) {
                v.g.vs_battle_specialActionPitch().* = 0;
            } else {
                if (verticalAngle >= 0xAC) {
                    v.g.vs_battle_specialActionPitch().* = 2;
                } else {
                    v.g.vs_battle_specialActionPitch().* = 1;
                }
            }
            _ = c.vs_actors_playActorAnimation(actorId, 0xFF, 0, 8);
            return;
        }
    }
}
