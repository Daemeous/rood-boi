//! Drops or animates a battle actor from its slot, or resets its object slot when the actor is gone (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const objectInfo = @import("gimmick_object_info.zig").objectInfo;
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_actors_beginActorDeath (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Stops an actor's motion and starts its fall, then plays its animation (or holds it), and does the same for the actor linked to it; an empty slot resets its object instead.
pub fn vs_actors_beginActorDeath(actorId: c_int, context: ?*anyopaque, animate: c_int) callconv(.c) void {
    if (psx.at(v.g.vs_actors_actorRecords(), actorId).*) |actor| {
        const flags0: c_int = psx.bitsAt(c_int, &actor.instance._bits_skip, 0).*;
        if ((flags0 & 0x270000) != 0 or (flags0 & 0x180000) == 0x100000) {
            const low = psx.getBits(&actor.instance, "supportLayer");
            if (low != 0) {
                c.vs_field_setMovingPlatformActor(@as(c_int, low) -% 2, -1);
                psx.setBits(&actor.instance, "supportLayer", 0);
            }
            actor.instance.translationFrames = 0;
            actor.instance.rootMotion.vx = 0;
            actor.instance.rootMotion.vz = 0;
            // The vertical speed is kept only when falling-free: unkF == 0, mode 3, vy > 0.
            const keepVy = actor.instance.slot == 0 and
                (psx.bitsAt(c_int, &actor.instance._bits_skip, 0).* & 0x70000) == 0x30000 and
                actor.instance.rootMotion.vy > 0;
            if (!keepVy) actor.instance.rootMotion.vy = -6;
            actor.destinationMode = 0;
            psx.bitsAt(c_int, &actor.instance._bits_skip, 0).* = (psx.bitsAt(c_int, &actor.instance._bits_skip, 0).* & ~@as(c_int, 0x70000)) | 0x30000;
        }
        if (animate != 0) {
            var animationId: c_int = 0x46;
            if (psx.getBits(actor, "isCarrying") != 0) animationId = 0x3A;
            // Uninitialised in the original; the callee's result decides it, so it starts null here.
            var animation: [*c]c.u_short = null;
            _ = c.vs_actors_findActorAnimationHeader(@ptrCast(actor), 0xAB, &animation);
            if (animation != null) {
                if ((psx.bitsAt(c_int, &actor.instance._bits_skip, 0).* & 0x70000) == 0) animationId = 0x47;
            }
            _ = c.vs_actors_playActorAnimation(actorId, animationId, 0, 6);
            c.vs_actors_headTrackingSpeed(@ptrCast(actor));
            psx.setBits(&actor.instance, "actionAnimationState", 1);
        } else {
            psx.setBits(&actor.instance, "actionAnimationState", 2);
        }
        if (actor.companionSlot >= 2) {
            c.vs_actors_beginActorDeath(@as(c_int, actor.companionSlot), context, animate);
        }
    } else {
        if (psx.at(v.g.vs_field_gimmickInstances(), actorId).*) |object| {
            object.mode = 0xF7;
            objectInfo(object).supportIndex = 0;
            _ = c.vs_audio_playGimmickSoundPair(@ptrCast(object), 0x32, 0);
        }
    }
}
