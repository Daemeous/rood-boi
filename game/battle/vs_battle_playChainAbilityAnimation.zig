//! Faces battle actor `arg0` toward a target and starts its pose animation
//! (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_battle_playChainAbilityAnimation (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Turns actor `arg0` toward `arg1` (pitch and turn) and starts pose `arg2`'s animation.
pub fn vs_battle_playChainAbilityAnimation(arg0: c_int, arg1: ?*v.SVECTOR, arg2: c_int, arg3: c_int) callconv(.c) void {
    // The C indexes the actor table without a bounds check.
    const actor = (psx.at(v.g.vs_actors_actorRecords(), arg0).* orelse return);

    var anim: c_int = @as(c_int, psx.at(v.g.vs_battle_chainAbilityAnimationGroups(), arg2).*) *% 6 +% 0xCA;

    var sp10: v.SVECTOR = undefined;
    var pitch: c_int = 0;
    if (arg1) |target| {
        var dist: c_int = @as(c_int, target.vx) -% @as(c_int, actor.instance.position.vx);
        dist = dist *% dist;
        const z: c_int = @as(c_int, target.vz) -% @as(c_int, actor.instance.position.vz);

        if (dist < 0) {
            dist = 0 -% dist;
        }

        var zz: c_int = z *% z;
        if (zz < 0) {
            zz = 0 -% zz;
        }

        dist = c.vs_gte_rsqrt(dist +% zz);
        c.vs_actors_getBoneEndpointByIndex(@as(c_int, actor.instance.slot), 0, psx.cptr(c.SVECTOR, &sp10), 0);
        pitch = fixed_angle.atan2Angle(@as(c_int, target.vy) -% @as(c_int, sp10.vy), dist);
    }

    if (pitch >= -0xE4) {
        if (pitch >= 0xAC) {
            anim +%= 4;
        } else {
            anim +%= 2;
        }
    }

    if (arg3 == 1) {
        v.g.vs_battle_chainAbilityAnimationSide().* = arg3;
    }

    v.g.vs_battle_chainAbilityAnimationSide().* ^= 1;
    anim +%= v.g.vs_battle_chainAbilityAnimationSide().*;

    var turn: c_int = 0;
    if (arg1) |target| {
        const dx: c_int = @as(c_int, target.vx) -% @as(c_int, actor.instance.position.vx);
        const dz: c_int = @as(c_int, target.vz) -% @as(c_int, actor.instance.position.vz);

        var angle: c_int = undefined;
        if (dx == 0 and dz == 0) {
            angle = @as(c_int, actor.instance.facing);
        } else {
            angle = (3072 -% fixed_angle.atan2Angle(dz, dx)) & 0xFFF;
        }

        angle -%= @as(c_int, actor.instance.facing);

        if (angle > 2048) {
            angle -%= 4096;
        } else if (angle < -2048) {
            angle +%= 4096;
        }
        turn = angle;
    }

    actor.instance.facingDelta = psx.conv(i16, turn);
    actor.instance.turnFrames = 0xA;
    _ = c.vs_actors_playActorAnimation(arg0, anim, 0, 8);
}
