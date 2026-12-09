//! The frame's actor, weapon and object transforms: animation, colour fades,
//! texture loads, bones and attachments for every battle slot, then the
//! weapons on their bones and the room objects (pc/src/game/BATTLE/BATTLE.PRG/44F14.c).
const common = @import("common");
const pad = @import("common").pad;
const psx = common.psx;
const v = @import("views_44F14");
const c = @import("c_44F14");

const Actor = v.D_800F4538_t;

const FrameScratch = extern struct {
    primitiveCursor: ?*anyopaque,
    orderingTable: [*c]u32,
    overlayOrderingTable: ?*anyopaque,
    reserved: ?*anyopaque,

    comptime {
        const Shared = common.scratch.Scratch;
        if (@sizeOf(@This()) != @sizeOf(Shared) or
            @offsetOf(@This(), "orderingTable") != @offsetOf(Shared, "unk4"))
            @compileError("ordering table must match the shared scratch layout");
    }
};

// The model height word follows the geometry header and bounds.
const GimmickModel = extern struct {
    geometryAndBounds: [0x50]u8,
    modelHeight: i32,
};

/// Moves the ordering table's base by this many entries, then back after drawing.
fn shiftTable(entries: c_int) void {
    const scratch: *FrameScratch = @ptrCast(common.scratch.get());
    scratch.orderingTable = psx.at(scratch.orderingTable, entries);
}

/// The object offset of the scratchpad transform block (actorTransformScratch.offset at 0x1F80035C).
fn objectOffset() *v.SVECTOR {
    return &pad.xform(v.actorTransformScratch).offset;
}

/// unk17E4's colour (unk1, unk2) stepped towards unk17E8's over unk3 frames.
fn fadeColour(a: *Actor) void {
    const fade = &a.actorSoundOverride;
    if (fade.unk0 == 1 and fade.unk3 != 0) {
        var step: c_int = @divTrunc(v.g.vs_gametime_tickspeed().*, 2);
        if (@as(c_int, fade.unk3) < step) step = fade.unk3;
        var delta: c_int = @as(c_int, a.actorSoundOverrideTarget.unk2) -% @as(c_int, fade.unk2);
        if (delta != 0) {
            delta *%= step;
            delta = @divTrunc(delta, @as(c_int, fade.unk3));
            fade.unk2 = psx.conv(u8, @as(c_int, fade.unk2) +% delta);
        }
        delta = @as(c_int, a.actorSoundOverrideTarget.unk1) -% @as(c_int, fade.unk1);
        if (delta != 0) {
            delta *%= step;
            delta = @divTrunc(delta, @as(c_int, fade.unk3));
            fade.unk1 = psx.conv(u8, @as(c_int, fade.unk1) +% delta);
        }
        fade.unk3 = psx.conv(u8, @as(c_int, fade.unk3) -% step);
    }
}

/// vs_actors_stepTextureScrolling (the texture load) unless an earlier slot (0..i-1, empty
/// ones skipped on the PC) uses the same texture (unk6E6).
fn loadTexture(entries: *[17]?*Actor, i: c_int, a: *Actor) void {
    var step: c_int = 0;
    if (i > 0) {
        const texture = a.unk6E6;
        while (true) {
            const previous = psx.at(entries, step).*;
            step += 1;
            if (previous) |p| {
                if (p.unk6E6 == texture) return;
            }
            if (step >= i) break;
        }
    }
    c.vs_actors_stepTextureScrolling(@ptrCast(a));
}

/// The actor's position moved by its unk6F4 offset (`sign` 1) or back (-1).
fn shift(a: *Actor, sign: c_int) void {
    const o = &a.unk6F4;
    a.unk0.position.vx = psx.conv(i16, @as(c_int, @as(u16, @bitCast(a.unk0.position.vx))) +% sign *% @as(c_int, o.unk0));
    a.unk0.position.vy = psx.conv(i16, @as(c_int, @as(u16, @bitCast(a.unk0.position.vy))) +% sign *% @as(c_int, o.unk1));
    a.unk0.position.vz = psx.conv(i16, @as(c_int, @as(u16, @bitCast(a.unk0.position.vz))) +% sign *% @as(c_int, o.unk2));
}

/// orig: vs_actors_updateAndDrawRoomModels (pc/src/game/BATTLE/BATTLE.PRG/44F14.c)
/// Per frame, after vs_render_prepareActorCameraMatrices(camera): each live, visible actor slot's
/// skeleton, colour and texture work (vs_actors_stepTextureAnimations, AB788, AB9A4, the fade,
/// AB4F0 once per texture, AC540, AF6E8 or AEAE8) and its bones on the camera
/// or on another actor's bone (an empty slot: the C's static zero matrix, and
/// a log line once, on the PC), with a linked actor (unk17FD) updated too and
/// the actor drawn offset; then the weapons on their actors' bones, then the
/// room objects (vs_field_gimmickInstances) at depth + 16, the selected one animated.
pub fn vs_actors_updateAndDrawRoomModels(camera: [*c]v.MATRIX) callconv(.c) void {
    c.vs_render_prepareActorCameraMatrices(@ptrCast(camera));
    common.analog.poseBegin();
    var i: c_int = 0;
    const entries = v.g.vs_actors_actorRecords();
    while (true) {
        if (psx.at(entries, i).*) |actor| {
            if (actor.unk0.nBones != 0 and common.object.flags8(actor).* & 1 == 0 and actor.unk0.unk13 != 0xFC) {
                c.vs_actors_stepTextureAnimations(@ptrCast(actor));
                if (actor.unk0.palettePulse.unk0 != 0) c.vs_actors_updatePalettePulse(@ptrCast(actor), null, 0);
                if (common.object.flags8(actor).* & 0xF00 != 0) c.vs_actors_updateActorAppearanceTransition(@ptrCast(actor));
                const flags = common.object.flags8(actor).*;
                common.object.flags8(actor).* = flags & 0x7FFF_FFFF;
                if (flags & 4 != 0) {
                    fadeColour(actor);
                    loadTexture(entries, i, actor);
                    if (common.object.flags5AC(actor).* & 3 != 0) c.vs_actors_updateActorRoute(i, @ptrCast(actor));
                    if (v.g.vs_gametime_tickspeed().* == 4) actor.framesPerStep *%= 2;
                    // PC: Ashley's stride at the pace of her speed (analog_move.c: a continuous analog pace): a frame with
                    // no step due leaves the pose as it is; the original steps every frame.
                    if (common.analog.stepDue(actor, i)) {
                        c.vs_actors_updateActorAnimationBlend(@ptrCast(actor));
                    } else {
                        // PC: no pose step due (her slowed stride): the rest of the frame's update still runs as in the original,
                        // once: the eased scale, turn and position (the facing's 12-frame turn, tweened moves) and the transform
                        // block her draw reads (her root offset; else the last actor's stays and she is drawn at its position).
                        // Only the animation's frame is gated by the stride's pace.
                        c.vs_actors_updateMotionAndLookAt(@ptrCast(actor), 0);
                    }
                    if (i == 0) common.analog.poseActor(actor, camera); // PC: her stride between its ticks (the draw only)
                    actor.framesPerStep = @as(u8, @intFromBool(common.object.animationFlags(actor).fastAnimation)) + 1;
                } else {
                    c.vs_actors_actorRootOffset(@ptrCast(actor));
                }
                if (common.object.flags8(actor).* & 0x2000 != 0) {
                    if (psx.at(entries, actor.unk0.attachParent).*) |parent| {
                        c.vs_actors_drawActorModel(@ptrCast(actor), @ptrCast(psx.at(&parent.bones, actor.unk0.unk13)), 0);
                    } else {
                        // The C's block-scope statics (globalised by the build).
                        const reported = v.g.func_800AEF94__reported();
                        const before = reported.*;
                        reported.* = before +% 1;
                        if (before == 0) {
                            var line: [96]u8 = undefined;
                            _ = c.sprintf(&line, "[actor] slot %d is attached to bone %d of empty slot %d", i,
                                @as(c_int, actor.unk0.unk13), @as(c_int, actor.unk0.attachParent));
                            c.pc_log(&line);
                        }
                        c.vs_actors_drawActorModel(@ptrCast(actor), @ptrCast(v.g.func_800AEF94__zero()), 0);
                    }
                } else {
                    c.vs_actors_drawActorModel(@ptrCast(actor), @ptrCast(camera), 0);
                    const attachmentId = actor.companionSlot;
                    if (attachmentId != 0) {
                        if (attachmentId >= 2) {
                            const attached = psx.at(entries, actor.companionSlot).*.?;
                            c.vs_actors_stepTextureAnimations(@ptrCast(attached));
                            if (attached.unk0.palettePulse.unk0 != 0) c.vs_actors_updatePalettePulse(@ptrCast(attached), null, 0);
                            if (common.object.flags8(attached).* & 0xF00 != 0) c.vs_actors_updateActorAppearanceTransition(@ptrCast(attached));
                            if (common.object.flags8(actor).* & 4 != 0) {
                                fadeColour(attached);
                                loadTexture(entries, i, attached);
                            }
                        }
                        shiftTable(actor.unk6F4.unk3);
                        shift(actor, 1);
                        c.vs_actors_updateMotionAndLookAt(@ptrCast(actor), @as(c_int, actor.companionSlot));
                        c.vs_actors_drawActorModel(@ptrCast(actor), @ptrCast(camera), actor.companionSlot);
                        shiftTable(-@as(c_int, actor.unk6F4.unk3));
                        shift(actor, -1);
                    }
                }
                if (actor.collisionRadius >= 0x80 and actor.blendFrame != 0) {
                    common.object.flags8(actor).* = common.object.flags8(actor).* | 0x8000_0000;
                }
            }
        }
        i += 1;
        if (i >= 0x11) break;
    }

    i = 0;
    const weapons = v.g.vs_battle_wepModels();
    while (true) {
        if (psx.at(weapons, i).*) |weapon| {
            if (psx.getBits(weapon, "unk8_4") != 0 and weapon.unkD != 0) {
                if (psx.at(entries, psx.getBits(weapon, "actorId")).*) |actor| {
                    const flags = common.object.flags8(actor).*;
                    if (flags & 1 == 0 and flags & 2 != 0 and flags & 0x1000 == 0) {
                        if (actor.unk0.slot == 0) common.analog.poseWeapon(weapon, actor);
                        c.vs_actors_buildWeaponBoneChain(@ptrCast(weapon), @ptrCast(psx.at(&actor.bones, weapon.unkD)));
                    }
                }
            }
        }
        i += 1;
        if (i >= 0x14) break;
    }

    i = 0;
    const objects = v.g.vs_field_gimmickInstances();
    const pushedGimmickIndex = v.g.vs_actors_pushedGimmickIndex();
    const isActorUpdateComplete = v.g.vs_actors_isActorUpdateComplete();
    shiftTable(4);
    while (true) {
        if (psx.at(objects, i).*) |object| {
            if (object.boneCount != 0) {
                if ((i == pushedGimmickIndex.* and isActorUpdateComplete.* == 0) or object.mode == 0xF7) {
                    const tick = v.g.vs_gametime_tickspeed().*;
                    c.vs_field_updateGimmickMotion(@ptrCast(object), (tick +% @as(c_int, @bitCast(@as(c_uint, @bitCast(tick)) >> 31))) >> 1);
                }
                const offset = objectOffset();
                offset.vz = object.positionZ;
                const model: *align(1) const GimmickModel = @ptrCast(psx.get(object.model).?);
                offset.vx = object.positionX;
                offset.vy = object.positionY;
                offset.vy = psx.conv(i16, @as(c_int, @as(u16, @bitCast(offset.vy))) +% @divTrunc(model.modelHeight, 2));
                if (object.palettePulse.unk0 != 0) c.vs_actors_updatePalettePulse(null, @ptrCast(object), 0);
                if (psx.getBits(object, "unk9_0") != 0) c.vs_actors_updateActorAppearanceTransition(@ptrCast(object));
                c.vs_actors_placeGimmick(@ptrCast(object), @ptrCast(camera));
            }
        }
        i += 1;
        if (i >= 0x10) break;
    }
    isActorUpdateComplete.* = 0;
    shiftTable(-4);
    v.g.vs_actors_renderPassCounter().* +%= 1;
}
