//! Updates the drawn-weapon stance of one battle actor slot (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_battle_playDefenseAbilityAnimation (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Aims the drawn weapon of actor slot `arg0` at `arg1`, clears the stance when it is not held, then runs the trailing update.
pub fn vs_battle_playDefenseAbilityAnimation(arg0: c_int, arg1: ?*v.SVECTOR, _: c_int) callconv(.c) void {
    const temp_s0 = psx.at(v.g.vs_actors_actorRecords(), arg0).*.?;

    if (psx.getBits(&temp_s0.instance, "weaponDrawn") != 0 and
        (temp_s0.instance.slot == 0 or
            (psx.getBits(&temp_s0.instance, "motionLocked") == 0 and
                psx.getBits(&temp_s0.instance, "isJumping") == 0 and
                psx.getBits(&temp_s0.instance, "movementMode") != 2 and
                psx.getBits(&temp_s0.instance, "movementMode") != 3)))
    {
        var var_s1: c_int = 4;

        if (@as(c_int, temp_s0.collisionRadius) < 0x80) {
            temp_s0.instance.facingDelta = psx.conv(i16, c.vs_actors_actorFacingDeltaToPoint(@ptrCast(temp_s0), @ptrCast(arg1)));
            temp_s0.instance.turnFrames = 4;
            var_s1 = 8;
        }

        const temp_v0: c_int = c.vs_actors_pitchToPoint(@ptrCast(temp_s0), @ptrCast(arg1));
        var var_a1: c_int = 0x4F;

        if (temp_v0 >= -0xE4) {
            var_a1 = 0x50;
            if (temp_v0 >= 0xAC) {
                var_a1 = 0x51;
            }
        }

        _ = c.vs_actors_playActorAnimation(arg0, var_a1, 0, var_s1);
        c.vs_actors_headTrackingSpeed(@ptrCast(temp_s0));
    }

    if (temp_s0.instance.slot == 0) {
        if (psx.getBits(&temp_s0.instance, "movementMode") != 3) {
            psx.setBits(&temp_s0.instance, "movementMode", 0);
        }
        temp_s0.instance.jumpCountdown = 0;
    }

    _ = c.vs_effects_queueActionImpactEffects(arg0);
}
