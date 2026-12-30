//! Builds the actor state word vs_actors_stateFlagsScratch for an actor slot (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const weapon_records = @import("weapon_records.zig");

/// orig: vs_actors_actorStateFlags (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Packs the state flags of actor `actorId` into vs_actors_stateFlagsScratch and returns them; a slot with no actor record uses its slot record.
pub fn vs_actors_actorStateFlags(actorId: c_int) callconv(.c) c_uint {
    const out = v.g.vs_actors_stateFlagsScratch();
    const temp_a1 = psx.at(v.g.vs_actors_actorRecords(), actorId).*;

    out.* = 0;

    if (temp_a1) |a| {
        out.* = 0x8000;
        if (psx.getBits(&a.instance, "skip") == 0) out.* = 0x8001;
        if (psx.getBits(&a.instance, "visible") != 0) out.* |= 2;
        if (psx.getBits(&a.instance, "freeze") != 0) out.* |= 4;
        if (psx.getBits(a, "routePhase") != 0) {
            out.* |= 0x18;
        } else {
            if (a.instance.translationFrames != 0) out.* |= 8;
            if (a.instance.turnFrames != 0) out.* |= 0x10;
        }
        if (a.scaleFrames != 0) out.* |= 0x20;
        if (psx.getBits(&a.instance, "soundEnabled") != 0) out.* |= 0x40;
        if (psx.getBits(&a.pose, "holdingLastFrame") != 0) out.* |= 0x08000080;
        if (psx.getBits(&a.pose, "reachedEnd") != 0) out.* |= 0x100;
        if (psx.getBits(a, "attachedChildCount") != 0) out.* |= 0x200;
        if (a.instance.attachParent != 0xFF) out.* |= 0x400;

        // Weapon model slots: the C read past the 20-entry array for a slot past 9 (weapon_records.zig: none there).
        const wep0 = weapon_records.of(v.g.vs_battle_wepModels(), a.instance.slot, 0);
        if (wep0 != null and psx.getBits(wep0.?, "shown") != 0) out.* |= 0x800;
        const wep1 = weapon_records.of(v.g.vs_battle_wepModels(), a.instance.slot, 1);
        if (wep1 != null and psx.getBits(wep1.?, "shown") != 0) out.* |= 0x1000;

        // Guest word at &commonEntryCount - 2 ints, i.e. byte offset 0x5AC.
        const word: c_uint = psx.bitsAt(c_uint, &a._bits_routePhase, 0).*;
        if ((word & 0x0100_0000) != 0) out.* |= 0x2000;

        if (psx.getBits(&a.instance, "movementMode") != 0) out.* |= 0x4000;
        const c0 = psx.getBits(&a.instance, "supportLayer");
        if (c0 != 0) out.* |= @as(c_uint, c0) << 16;
        if (psx.getBits(a, "isCarrying") != 0) out.* |= 0x80000;

        const anim: c_int = @as(c_int, a.animationId) -% 0x47;
        if (psx.conv(c_uint, anim) < 0xE) out.* |= 0x80000;

        if (psx.getBits(&a.instance, "locomotionState") != 0) out.* |= 0x100000;
        if (psx.getBits(&a.instance, "motionLocked") != 0) out.* |= 0x200000;
        if ((word & 0xF000_0000) != 0) out.* |= 0x400000;
        if ((word & 0x0001_0000) != 0) out.* |= 0x0800_0000;

        const bits9_0 = psx.getBits(&a.instance, "actionAnimationState");
        if (bits9_0 != 0 and bits9_0 < 6) out.* |= 0x0100_0000;

        const ub0 = psx.getBits(&a.instance, "reactionState");
        if (ub0 != 0 and ub0 < 3) out.* |= 0x0200_0000;

        if (psx.getBits(&a.instance, "poseState") != 0) out.* |= 0x0400_0000;
        if (psx.getBits(a, "bypassActorCollision") != 0) out.* |= 0x0800_0000;
        if (ub0 >= 3) out.* |= 0x1000_0000;
        if (psx.getBits(&a.instance, "locomotionState") == 1) out.* |= 0x2000_0000;
        if (psx.getBits(&a.instance, "movementPending") != 0) out.* |= 0x4000_0000;
    } else {
        const temp_v1 = psx.at(v.g.vs_field_gimmickInstances(), actorId).*;
        if (temp_v1) |p| {
            if (psx.getBits(p, "unk8_0") == 0) out.* = 1;
            if (psx.getBits(p, "unk8_1") != 0) out.* |= 2;
        }
    }

    return out.*;
}
