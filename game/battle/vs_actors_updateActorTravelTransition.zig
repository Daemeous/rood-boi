//! Advances a battle actor's state by its mode field (bits 28..30 of the flags
//! word at offset 8), with the shared tails of the C's gotos
//! (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_3A1A0");
const c = @import("c_3A1A0");

/// orig: vs_actors_updateActorTravelTransition (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Runs one step of the actor's mode machine: its state change, sound and tile bookkeeping.
pub fn vs_actors_updateActorTravelTransition(arg0: ?*v.D_800F4538_t) callconv(.c) void {
    const a = arg0.?;
    const mode: c_int = @as(c_int, psx.getBits(&a.instance, "poseState"));

    switch (mode) {
        1 => {
            _ = c.vs_actors_playActorAnimation(a.instance.slot, 9, 0, 8);
            _ = c.vs_actors_translateActorToTileAtRate(a.instance.slot, @ptrCast(&a.routeTarget), -1);
            _ = c.vs_actors_turnActorToAtRate(a.instance.slot, a.routeTarget.pad, 8);
            a.transitionFrames = a.instance.translationFrames;
            a.instance.translationFrames = 0;
            if (a.transitionFrames != 0) {
                psx.setBits(&a.instance, "poseState", 2);
                return;
            }
            block10(a);
        },
        2 => {
            _ = c.vs_actors_stepActorTransitionDisplacement(@ptrCast(a));
            _ = c.vs_field_movingPlatformContactHeight(@as(c_int, a.instance.position.vx), @as(c_int, a.instance.position.vy), @as(c_int, a.instance.position.vz), 2);
            if (psx.Global(c_int, "vs_actors_platformContactId").ptr().* != 0) {
                psx.setBits(&a.instance, "motionLocked", 1);
                block17(a);
                return;
            }
            if (a.transitionFrames == 0) {
                _ = c.vs_actors_playActorAnimation(a.instance.slot, 0xA, 0, 8);
                psx.setBits(&a.instance, "motionLocked", 0);
                psx.setBits(&a.instance, "poseState", 3);
                return;
            }
        },
        3 => {
            // The word at 0x119C has no view field: read it at its offset.
            if (a.instance.translationFrames == 0 and (psx.bitsAt(c_uint, &a.pose._bits_unk548_0, 0).* & 0x20000) != 0) {
                block10(a);
            }
        },
        4 => {
            _ = c.vs_actors_playActorAnimation(a.instance.slot, 7, 0, 8);
            _ = c.vs_actors_queueActorAnimation(a.instance.slot, 0x25, 8, 0);
            _ = c.vs_actors_translateActorToOverTime(a.instance.slot, @ptrCast(&a.routeTarget), -1);
            _ = c.vs_actors_turnActorToAtRate(a.instance.slot, a.routeTarget.pad, 8);
            const temp: u16 = a.instance.translationFrames;
            a.instance.translationFrames = 0;
            a.transitionFrames = temp;
            psx.setBits(&a.instance, "motionLocked", 1);
            if (a.transitionFrames == 0) {
                a.queuedAnimation = 0;
                block17(a);
                return;
            }
            psx.setBits(&a.instance, "poseState", 5);
        },
        5 => {
            _ = c.vs_actors_stepActorTransitionDisplacement(@ptrCast(a));
            _ = c.vs_field_movingPlatformContactHeight(@as(c_int, a.instance.position.vx), @as(c_int, a.instance.position.vy), @as(c_int, a.instance.position.vz), 3);
            if (psx.Global(c_int, "vs_actors_platformContactId").ptr().* == 0) {
                if (a.transitionFrames == 0) {
                    block17(a);
                }
            } else {
                block17(a);
            }
        },
        6 => {
            const anim: u8 = a.animationId;
            if (anim != 0xC7 and anim != 0xC9 and a.blendFrame == 0) {
                block21(a);
            }
        },
        else => {},
    }
}

/// orig: block_10 (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c, label inside vs_actors_updateActorTravelTransition)
/// Common tail of modes 1 and 3: clears the flag, runs the tile calls and sets mode 0.
fn block10(a: *v.D_800F4538_t) void {
    psx.setBits(&a.instance, "motionLocked", 0);
    c.vs_actors_saveActorGroundedTransform(@ptrCast(a));
    c.vs_battle_aiReleaseAiDestinationTile(@as(c_int, a.instance.currentTileX), @as(c_int, a.instance.currentTileZ));
    _ = c.vs_actors_playActorAnimation(a.instance.slot, 1, 0, 8);
    psx.setBits(&a.instance, "poseState", 0);
}

/// orig: block_16/block_17 (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c, labels inside vs_actors_updateActorTravelTransition)
/// Common tail of modes 2, 4 and 5: a sound call and mode 0.
fn block17(a: *v.D_800F4538_t) void {
    _ = c.vs_actors_playActorAnimation(a.instance.slot, 1, 0, 8);
    psx.setBits(&a.instance, "poseState", 0);
}

/// orig: block_21 (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c, label inside vs_actors_updateActorTravelTransition)
/// Clears the mode field of the flags word.
fn block21(a: *v.D_800F4538_t) void {
    psx.setBits(&a.instance, "poseState", 0);
}
