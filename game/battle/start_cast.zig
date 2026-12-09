//! The action's cast started: its animation, sound and effect request (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const std = @import("std");
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// vs_battle_actionState, read at each use as the C does.
fn state() *v.vs_battle_ActionState {
    return v.g.vs_battle_actionState().*.?;
}

// The C's request is a local `actionEffectRequest` (146C.c), which it hands to vs_effects_beginActionEffect as the views'
// func_800CF0E8_t (both 0xE8 bytes): effect 0, count 2, otherCount 3, source 4, targets[16] 0x10 (12 bytes each:
// type 0, value 4: actor 4, reserved 5, part 6, or a SVECTOR position), others[16] 0xD0, position 0xE0.
const source_offset = 4;
const targets_offset = 0x10;

/// A request's source or target (12 bytes): `kind` 4 names an actor and a part of it, 5 a position in the world.
const RequestTarget = extern struct {
    kind: u16,
    unused: u16,
    value: extern union {
        actor: extern struct { actor: u8, reserved: u8, part: i8, unused: u8, rest: u32 },
        position: v.SVECTOR,
    },
};

/// The request's targets[k] (k < 0: the source); not bounded, as in the C.
fn target(request: *v.func_800CF0E8_t, k: c_int) *align(1) RequestTarget {
    const bytes: [*]u8 = @ptrCast(request);
    const at: isize = if (k < 0) source_offset else targets_offset + @as(isize, k) * @sizeOf(RequestTarget);
    return @ptrCast(bytes + @as(usize, @intCast(at)));
}

/// orig: vs_battle_startActionPresentation (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Starts the current link's cast: the ability input reset (attempted when the player is under status 0x8000); a
/// plain action is released at once (vs_battle_startActionAnimation). Otherwise the caster turns and sounds by the action's kind,
/// and the effect request is built (the caster's part, each target's part or position, every other enemy as a
/// bystander) and sent with its mode; a Break Art or battle ability also loads its caster's armour or weapon model;
/// the action's name is shown when the information setting is on, and the camera mode (phase) becomes 5.
pub fn startCast() callconv(.c) void {
    // uninitialised in the original: fields the paths below do not set stay 0 here.
    var object = std.mem.zeroes(v.vs_battle_objectData);
    var request: v.func_800CF0E8_t = undefined;
    var actor_position: v.func_8006EBF8_t = undefined;
    // pad is never written in the C and vs_main_panSfx loads the whole word into the GTE: zeroed here and in the C under ROOD_PC.
    var sound_position: v.SVECTOR = .{ .vx = undefined, .vy = undefined, .vz = undefined, .pad = 0 };

    _ = c.memset(&request, @as(c_int, 0), @as(usize, @sizeOf(v.func_800CF0E8_t)));
    state().battleAbilityInputSuccessful = 0;
    if (psx.get(v.g.vs_battle_characterState().*.?.stats).?.statuses & 0x8000 != 0) {
        state().battleAbilityInputAttempted = 1;
    } else {
        state().battleAbilityInputAttempted = 0;
    }

    const action = &state().queue[state().queueIndex & 3];
    // the action index is not bounded by the C
    if (psx.getBits(psx.at(v.g.actions(), action.actionIndex), "unk2_0") == 0) {
        c.vs_battle_startActionAnimation();
        return;
    }

    _ = c.vs_actors_actorPlacement(@as(c_int, action.primaryTarget.target.targetActor), &actor_position);
    sound_position.vx = actor_position.location.position.vx;
    sound_position.vz = actor_position.location.position.vz;
    sound_position.vy = actor_position.location.position.vy;

    const caster: c_int = action.primaryTarget.target.targetActor;
    var mode: c_int = undefined;
    if (action.actionIndex < 0x8D) {
        c.vs_battle_playSpellCastAnimation(caster, psx.cptr(c.SVECTOR, &state().selection.focusPosition), 0);
        c.vs_main_panSfx(0x7E, 0x34, psx.cptr(c.SVECTOR, &sound_position));
        if (action.primaryTarget.target.targetActor == 0) {
            c.vs_battle_setStateFlag(0xB7, 1);
        }
        mode = 2;
    } else if (action.actionIndex < 0xB8) {
        c.vs_battle_playBreakArtAnimation(caster, psx.cptr(c.SVECTOR, &state().selection.focusPosition), 0);
        c.vs_main_panSfx(0x7E, 0x36, psx.cptr(c.SVECTOR, &sound_position));
        mode = 3;
    } else if (action.actionIndex < 0xE0) {
        c.vs_battle_playSpecialActionAnimation(caster, psx.cptr(c.SVECTOR, &state().selection.focusPosition), 0);
        c.vs_main_panSfx(0x7E, 0x34, psx.cptr(c.SVECTOR, &sound_position));
        if (action.primaryTarget.target.targetActor == 0) {
            c.vs_battle_setStateFlag(0xB9, 1);
        }
        mode = 3;
    } else {
        c.vs_battle_playSpellCastAnimation(caster, psx.cptr(c.SVECTOR, &state().selection.focusPosition), 0);
        c.vs_main_panSfx(0x7E, 0x35, psx.cptr(c.SVECTOR, &sound_position));
        mode = 1;
    }

    request.effectId = psx.at(v.g.actions(), action.actionIndex).effectId;
    request.otherCount = 0; // otherCount
    const source = target(&request, -1);
    source.kind = 4;
    source.value.actor.actor = action.primaryTarget.target.targetActor;
    source.value.actor.reserved = 0;
    source.value.actor.part = psx.conv(i8, c.vs_actors_findBoneIndex(@as(c_int, action.primaryTarget.target.targetActor), 255, 2));

    var count: c_int = 0;
    var i: c_int = 0;
    // the hit count is not bounded by the C: unk4C[i] and targets[count] through byte offsets
    while (i < action.targetCount) : (i += 1) {
        const hit = psx.at(&action.targets, i);
        if (hit.kind == 0) {
            var duplicate = false;
            var j: c_int = 0;
            while (j < count) : (j += 1) {
                if (psx.at(&action.targets, j).kind == 0 and
                    target(&request, j).value.actor.actor == hit.target.targetActor)
                {
                    target(&request, j).value.actor.part = 0;
                    duplicate = true;
                }
            }
            if (duplicate) continue;
            const slot = target(&request, count);
            slot.kind = 4;
            slot.value.actor.actor = hit.target.targetActor;
            slot.value.actor.reserved = 0;
            slot.value.actor.part = psx.conv(i8, c.vs_actors_findBoneIndex(@as(c_int, hit.target.targetActor), @as(c_int, hit.target.targetLimb), 2));
            // Original bug: the limb tested is hit `count`'s, not hit `i`'s (the part is then set again either way).
            if (psx.at(&action.targets, count).target.targetLimb == -1) {
                const limb = psx.getBits(psx.get(psx.at(v.g.vs_battle_actors(), hit.target.targetActor).*.?.stats).?, "defaultTargetLimb");
                slot.value.actor.part = psx.conv(i8, c.vs_actors_findBoneIndex(@as(c_int, hit.target.targetActor), @as(c_int, limb), 2));
            } else {
                slot.value.actor.part = psx.conv(i8, c.vs_actors_findBoneIndex(@as(c_int, hit.target.targetActor), @as(c_int, hit.target.targetLimb), 2));
            }
            count += 1; // at most unk4A (u16)
        } else {
            const slot = target(&request, count);
            slot.kind = 5;
            slot.value.position = @as(*align(1) const v.SVECTOR, @ptrCast(&hit.target)).*;
            count += 1; // at most unk4A (u16)
        }
    }
    request.count = @bitCast(psx.conv(i8, count)); // count (signed char)

    var other: c_int = 0;
    while (other < 16) : (other += 1) {
        const slot = v.g.vs_battle_actors()[@intCast(other)]; // other < 16
        if (slot != null and (slot.?.allocationKind == 1 or slot.?.allocationKind == 2)) {
            var duplicate = false;
            var j: c_int = 0;
            while (j < action.targetCount) : (j += 1) {
                // Original bug: the C tests hit j's unk40 but hit `other`'s target (unk4C[i], not unk4C[j]).
                if (psx.at(&action.targets, j).kind == 0 and other == psx.at(&action.targets, other).target.targetActor) {
                    duplicate = true;
                    break;
                }
            }
            if (other == action.primaryTarget.target.targetActor) {
                duplicate = true;
            }
            if (!duplicate) {
                request.others[request.otherCount] = psx.conv(u8, other); // others[otherCount]: at most 16 bystanders
                request.otherCount += 1;
            }
        }
    }

    request.position.vx = action.focusPosition.vx;
    request.position.vy = action.focusPosition.vy;
    request.position.vz = action.focusPosition.vz;
    if (request.effectId == 0x27 and action.targets[0].kind == 4) {
        request.effectId = 0x24;
    }
    _ = c.vs_effects_beginActionEffect(psx.cptr(c.func_800CF0E8_t, &request), mode, @as(c_int, action.affinity));

    if (action.actionIndex >= 0x8D and action.actionIndex < 0xE0) {
        // the caster is not bounded by the C
        const actor = psx.at(v.g.vs_battle_actors(), action.primaryTarget.target.targetActor).*.?;
        object.dataType = 7;
        object.index = @bitCast(action.primaryTarget.target.targetActor);
        object.modelId = 0;
        if (action.actionIndex < 0xB8) {
            object.actorId = 5;
            object.modelId = armorModel(actor);
        } else if (object.index != 0) {
            object.actorId = 5;
            object.modelId = armorModel(actor);
        } else {
            object.actorId = 4;
            object.modelId = psx.conv(i16, @rem(@as(c_int, action.actionIndex) - 0xB8, 4));
        }
        object.material = actor.equippedWeaponCategory;
        _ = c.vs_battle_populateDataSlot(@ptrCast(&object));
    }

    c.vs_battle_setHudHidden(1);
    if (v.g.vs_main_settings().information != 0) {
        c.vs_battle_displaySceneMessage(0xB, @as(c_int, action.actionIndex), 1);
    }
    v.g._cameraMode().* = 5;
}

/// The actor's armour model: armor[commandArg0's low half][commandArg0's high half].unk2_4 (indices unchecked, as in the C).
fn armorModel(actor: *v.vs_battle_actor) i16 {
    const halves: *align(4) const [2]u16 = @ptrCast(&actor.commandArg0);
    const stats = psx.get(actor.stats).?;
    const flat: *[24]v.vs_battle_actor_unk8C0 = @ptrCast(&stats.armor);
    const entry = psx.at(flat, @as(c_int, halves[0]) * 4 + halves[1]);
    return @as(i16, psx.getBits(entry, "effectModelId"));
}
