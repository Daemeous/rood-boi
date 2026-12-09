//! Resets a battle entity slot (vs_actors_actorRecords) to its spawn state (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_actors_resetActorMotionState (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Resets the entity in slot `index` of vs_actors_actorRecords to its spawn state, if the slot is in use.
pub fn vs_actors_resetActorMotionState(index: c_int, _: c_int) callconv(.c) void {
    if (psx.get(psx.at(v.g.vs_actors_actorRecords(), index).*)) |slot| {
        slot.instance.scaleX = 0x1000;
        slot.instance.scaleY = 0x1000;
        slot.instance.scaleZ = 0x1000;
        slot.headTrackTarget = -2;
        slot.instance.jumpCountdown = 0;
        slot.scaleFrames = 0;
        slot.instance.turnFrames = 0;
        @as(*align(1) i32, @ptrCast(&slot.instance.pitch)).* = 0; // *(int*)&unk24: pitch and facing
        @as(*align(1) i32, @ptrCast(&slot.instance.roll)).* = 0; // *(int*)&unk28: roll and unk2A
        slot.instance.translationFrames = 0;
        slot.instance.lookPitch = 0;
        slot.instance.lookYaw = 0;
        psx.setBits(&slot.instance, "movementMode", 0);
        psx.setBits(slot, "routePhase", 0);
        psx.setBits(&slot.instance, "reactionState", 0);
        psx.setBits(&slot.instance, "poseState", 0);
        _ = c.vs_actors_headTrackingSpeed(@ptrCast(slot));
        if (v.g.vs_actors_sharedSequenceBankTexturePages()[v.g.vs_actors_sharedSequenceBankIndex().*] != 0) {
            _ = c.vs_actors_textureFrameMove(@ptrCast(slot), 0, 0);
            _ = c.vs_actors_textureFrameMove(@ptrCast(slot), 1, 0);
        }
        slot.textureAnimationFrames[0] = 0;
        psx.setBits(&slot.textureAnimationSlots[0], "timeline", 0);
        psx.setBits(slot, "isSwaying", 0);
        psx.setBits(&slot.textureAnimationSlots[1], "timeline", 0);
        psx.setBits(slot, "swayReturning", 0);
        _ = c.vs_actors_setActorTint(index, null);
        if (slot.companionSlot == 1) {
            slot.companionSlot = 0;
        }
        psx.setBits(&slot.instance, "soundEnabled", 1);
        var sp10: v.D_800F4538_unk64 = undefined;
        sp10.sfxOverride.mode = 0;
        _ = c.vs_actors_setActorSoundOverrides(index, psx.cptr(c.D_800F4538_unk64, &sp10));
        slot.speedQuarters = 4;
        slot.ledgeAttempts = 0;
        slot.instance.palettePulse.pulse.kind = 0;
        slot.opaque1860 = 0;
        psx.setBits(&slot.instance, "supportLayer", 0);
        psx.setBits(&slot.instance, "placementLayer", 0);
        psx.setBits(&slot.instance, "locomotionState", 0);
        psx.setBits(&slot.instance, "movementPending", 0);
        psx.setBits(slot, "isCarrying", 0);
        psx.setBits(&slot.instance, "actionAnimationState", 0);
        var var_a2: c_int = 0x62;
        if (index == 0) {
            var_a2 = 1;
        }
        _ = c.vs_actors_playActorAnimation(index, var_a2, 0, 0);
        slot.queuedAnimation = 0;
        slot.ledgeHeight = 0;
        slot.platformOffsetX = 0;
        slot.platformOffsetZ = 0;
        slot.runFrames = 0;
        psx.setBits(slot, "inactive", 0);
        psx.setBits(&slot.instance, "skip", 1);
        psx.setBits(&slot.instance, "visible", 1);
        psx.setBits(&slot.instance, "freeze", 1);
        psx.setBits(slot, "isRunning", 0);
        const s0 = &slot.shadowBlend;
        _ = c.memset(s0, @as(c_int, 0), @as(usize, @sizeOf(v.D_800F4538_unk1864)));
        s0.radiusExpandRate = slot.shadowRadiusExpandRate;
        s0.radiusShrinkRate = slot.shadowRadiusShrinkRate;
        _ = c.memset(&slot.turnState, @as(c_int, 0), @as(usize, @sizeOf(v.D_800F4538_unk1848)));
    }
}
