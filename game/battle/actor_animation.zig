//! Starting an actor's animation (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0"); // its D_800F4538_t is opaque: view pointers go to it through @ptrCast
extern fn rood_address_token(place: ?*const anyopaque) callconv(.c) c_uint; // pc/src/psx_types.h

/// orig: vs_actors_playActorAnimation (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Starts animation `animation` (mapped by the actor's stance and weapon) on actor `actorId`, blending over `blendFrames`; -1 for an empty slot.
pub fn startAnimation(actorId: c_int, animation: c_int, _: c_int, blendFrames_: c_int) callconv(.c) c_int {
    var blendFrames = blendFrames_;
    var frames: [*c]c.u_short = undefined;

    if (animation == 0) {
        return 0;
    }
    // vs_actors_actorRecords[actorId]: the C does not check the id.
    const actor = psx.at(v.g.vs_actors_actorRecords(), actorId).* orelse return -1;
    if (psx.bitsAt(c_int, &actor._bits_routePhase, 0).* & 0x1000000 != 0) {
        return 0;
    }
    psx.setBits(actor, "animationEventFlag", 0);
    if (psx.bitsAt(c_int, &actor._bits_routePhase, 0).* & 0x800000 != 0) {
        c.vs_actors_restartActorAnimationEvents(@ptrCast(actor));
    }
    psx.setBits(actor, "verticesDisplaced", 0);
    var keepFlag15: c_int = 0;
    if (animation == 25 or animation == 26) {
        keepFlag15 = 1;
    }
    if (keepFlag15 == 0) {
        psx.setBits(actor, "isRunning", 0);
    }
    actor.textureAnimationFrames[2] = 0;
    actor.textureAnimationFrames[6] = 0;
    _ = c.vs_actors_setTextureAnimation(actorId, 1, 1, 1);
    c.vs_actors_clearActorBonePoseLocks(@ptrCast(actor));
    if (psx.bitsAt(c_int, &actor._bits_routePhase, 0).* & 0x8000 != 0 and keepFlag15 == 0) {
        psx.setBits(actor, "isRunning", 0);
    }
    var anim = animation;
    psx.setBits(actor, "fastAnimation", 0);

    if (anim < 100) {
        if (psx.getBits(&actor.instance, "motionLocked") != 0) {
            if (anim == 1 or anim == 6) {
                anim = 8;
            }
        } else if (psx.getBits(&actor.instance, "movementMode") == 3) {
            if (anim == 1) {
                anim = 48;
                if (psx.getBits(&actor.instance, "isJumping") != 0) {
                    anim = 35;
                }
            }
        } else if (psx.getBits(&actor.instance, "isJumping") != 0) {
            if (anim == 1) {
                anim = 31;
            } else if (anim == 13) {
                anim = 32;
            }
        }
        if (psx.getBits(&actor.instance, "weaponDrawn") != 0) {
            anim +%= 100;
        } else if (psx.getBits(actor, "isCarrying") != 0) {
            if (anim == 1) {
                anim = 75;
            } else if (anim == 13) {
                anim = 84;
                if (actor.animationId == anim) {
                    return 0;
                }
            } else if (anim == 84) {
                if (actor.animationId == anim) {
                    return 0;
                }
            }
        }
    }

    psx.setBits(actor, "actionLocked", 0);
    setHeading: {
        if (psx.getBits(&actor.instance, "weaponDrawn") == 0 and (anim == 36 or anim == 39)) {
            psx.setBits(&actor.instance, "locomotionState", 1);
        } else if (psx.getBits(&actor.instance, "weaponDrawn") == 0 and (anim == 41 or anim == 59)) {
            psx.setBits(&actor.instance, "locomotionState", 2);
        } else {
            if (@as(*align(1) c_int, @ptrCast(&actor.instance.rootMotion)).* == 0 and actor.instance.rootMotion.vz == 0) {
                psx.setBits(&actor.instance, "locomotionState", 0);
                psx.setBits(&actor.instance, "movementPending", 0);
            }
            break :setHeading;
        }
        actor.moveFacing = psx.conv(i16, (@as(c_int, actor.instance.facing) +% actor.instance.facingDelta) & 0xFFF);
    }

    var found: ?*anyopaque = undefined;
    retry: while (true) {
        found = c.vs_actors_findActorAnimationHeader(@ptrCast(actor), anim, &frames);
        if (found == null or frames == null) {
            psx.setBits(actor, "isRunning", 0);
            if (anim == 0) {
                // `return;` in an int function: the object returns vs_actors_findActorAnimationHeader's result (%eax), 0 here.
                return 0;
            }
            anim = 0;
            continue :retry;
        }
        break;
    }

    actor.animationId = psx.conv(u8, anim);
    // The table's identity, kept in the actor as a token of its place (only compared: the same wherever the heap is).
    const token: c_int = @bitCast(rood_address_token(found));
    if (c.vs_event_eventPlaybackState() == 4 or actor.animationTableToken != token or @as(c_int, v.g.vs_actors_lastResolvedSequenceIndex().*) != actor.animationSet) {
        actor.animationSet = v.g.vs_actors_lastResolvedSequenceIndex().*;
        actor.animationTableToken = token;
        actor.animationLength = psx.conv(i16, frames[0]);
        c.vs_actors_initializeActorAnimationPose(@ptrCast(actor), &actor.pose);
        actor.queuedAnimation = 0;
        c.vs_actors_beginActorShadowBlend(@ptrCast(actor), blendFrames);
        if (actor.collisionRadius >= 0x80) {
            blendFrames *%= 2;
        }
        if (blendFrames >= 2) {
            actor.blendFrames = psx.conv(u8, blendFrames);
            actor.blendFrame = 1;
        } else {
            actor.blendFrames = 0;
            actor.blendFrame = 0;
        }
    }
    return 0;
}
