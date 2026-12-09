//! Plays an actor's reaction animation, picked from where the source of the hit stands (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const fixed_angle = @import("common").fixed_angle;
const psx = @import("common").psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_battle_playActorDamageReaction (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Picks actor `actorId`'s reaction to a hit from `source` (null: none): 0x40/0x42 front or back, for the
/// player 0x44/0x45 by elevation, 0x5B when isCarrying is set, 0x3B in state locomotionState 2; resets its motion state
/// and starts the animation.
pub fn vs_battle_playActorDamageReaction(actorId: c_int, source: ?*v.SVECTOR) callconv(.c) void {
    const actor = psx.at(v.g.vs_actors_actorRecords(), actorId).* orelse return;

    var animation: c_int = 0x5B;
    if (psx.getBits(actor, "isCarrying") == 0) {
        side: {
            if (actorId == 0) {
                var elevation: c_int = 0;
                if (source) |s| {
                    var dx: c_int = @as(c_int, s.vx) -% actor.instance.position.vx;
                    dx *%= dx;
                    const dz: c_int = @as(c_int, s.vz) -% actor.instance.position.vz;
                    if (dx < 0) dx = -%dx;
                    var dz2: c_int = dz *% dz;
                    if (dz2 < 0) dz2 = -%dz2;
                    const distance = c.vs_gte_rsqrt(dx +% dz2);
                    var anchor: v.SVECTOR = undefined;
                    c.vs_actors_getBoneEndpointByIndex(actor.instance.slot, 0, psx.cptr(c.SVECTOR, &anchor), 0);
                    elevation = fixed_angle.atan2Angle(@as(c_int, s.vy) -% anchor.vy, distance);
                }
                animation = 0x45;
                if (elevation < -0xE4) break :side;
                animation = 0x44;
                if (elevation >= 0xAC) break :side;
            }
            // block_11
            var angle: c_int = 0;
            if (source) |s| {
                const dx: c_int = @as(c_int, s.vx) -% actor.instance.position.vx;
                const dz: c_int = @as(c_int, s.vz) -% actor.instance.position.vz;
                if (dx == 0 and dz == 0) {
                    angle = actor.instance.facing;
                } else {
                    angle = (0xC00 -% fixed_angle.atan2Angle(dz, dx)) & 0xFFF;
                }
                angle -%= actor.instance.facing;
                if (angle > 0x800) {
                    angle -%= 0x1000;
                } else if (angle < -0x800) {
                    angle +%= 0x1000;
                }
            }
            const turned: c_uint = psx.conv(c_uint, angle +% 0x200);
            animation = 0x40;
            if (turned >= 0x801) animation = 0x42;
        }
    }

    // var_s4 is uninitialised in the original on the locomotionState == 2 path (a caller's register): 0 here.
    var blend: c_int = 0;
    if (psx.getBits(&actor.instance, "locomotionState") == 2) {
        const pending = psx.getBits(&actor.instance, "supportLayer");
        if (pending != 0) {
            c.vs_field_setMovingPlatformActor(@as(c_int, pending) -% 2, -1);
            psx.setBits(&actor.instance, "supportLayer", 0);
        }
        animation = 0x3B;
    } else {
        if (psx.getBits(&actor.instance, "reactionState") == 3) c.vs_actors_cancelActorTeleportTransition(@ptrCast(actor));
        actor.instance.turnFrames = 0;
        if (actor.instance.slot == 0) {
            actor.instance.jumpCountdown = 0;
            psx.setBits(&actor.instance, "locomotionState", 0);
            psx.setBits(&actor.instance, "movementPending", 0);
            psx.setBits(&actor.instance, "movementMode", 0);
            blend = 0;
        } else {
            blend = 8;
        }
    }
    c.vs_actors_clearActorMovementRequest(@ptrCast(actor));
    actor.animationSet = 0xFF;
    _ = c.vs_actors_playActorAnimation(actorId, animation, 0, blend);
    c.vs_actors_headTrackingSpeed(@ptrCast(actor));
}
