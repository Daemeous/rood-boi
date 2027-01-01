//! The frame's actor, weapon and object transforms: animation, colour fades,
//! texture loads, bones and attachments for every battle slot, then the
//! weapons on their bones and the room objects (pc/src/game/BATTLE/BATTLE.PRG/44F14.c).
const common = @import("common");
const pad = @import("common").pad;
const psx = common.psx;
const v = @import("views_44F14");
const c = @import("c_44F14");

const weapon_model = @import("weapon_model.zig");

const Actor = v.D_800F4538_t;

/// ROOD_PC (pc/src/actor_prepare.c): every bone is in this frame's view from here on.
extern fn pc_actor_bones_built() void;

/// pc/src/actor_native.c: the body was drawn this frame although it lies behind the game's own eye.
fn drawnPastGame(actor: *const Actor) bool {
    const past = psx.weak(*const fn (*const anyopaque) callconv(.c) c_int, "pc_actor_drawn_past_game") orelse return false;
    return past(actor) != 0;
}

const FrameScratch = extern struct {
    primitiveCursor: ?*anyopaque,
    orderingTable: [*c]u32,
    overlayOrderingTable: ?*anyopaque,
    reserved: ?*anyopaque,

    comptime {
        const Shared = common.scratch.Scratch;
        if (@sizeOf(@This()) != @sizeOf(Shared) or
            @offsetOf(@This(), "orderingTable") != @offsetOf(Shared, "depthOt"))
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

/// Steps the current sound override toward its target over the remaining duration.
fn fadeColour(a: *Actor) void {
    const fade = &a.actorSoundOverride;
    if (fade.sfxOverride.mode == 1 and fade.sfxOverride.duration != 0) {
        var step: c_int = @divTrunc(v.g.vs_gametime_tickspeed().*, 2);
        if (@as(c_int, fade.sfxOverride.duration) < step) step = fade.sfxOverride.duration;
        var delta: c_int = @as(c_int, a.actorSoundOverrideTarget.sfxOverride.volume) -% @as(c_int, fade.sfxOverride.volume);
        if (delta != 0) {
            delta *%= step;
            delta = @divTrunc(delta, @as(c_int, fade.sfxOverride.duration));
            fade.sfxOverride.volume = psx.conv(u8, @as(c_int, fade.sfxOverride.volume) +% delta);
        }
        delta = @as(c_int, a.actorSoundOverrideTarget.sfxOverride.pan) -% @as(c_int, fade.sfxOverride.pan);
        if (delta != 0) {
            delta *%= step;
            delta = @divTrunc(delta, @as(c_int, fade.sfxOverride.duration));
            fade.sfxOverride.pan = psx.conv(u8, @as(c_int, fade.sfxOverride.pan) +% delta);
        }
        fade.sfxOverride.duration = psx.conv(u8, @as(c_int, fade.sfxOverride.duration) -% step);
    }
}

/// vs_actors_stepTextureScrolling (the texture load) unless an earlier slot (0..i-1, empty
/// ones skipped on the PC) uses the same texture (modelId).
fn loadTexture(entries: *[17]?*Actor, i: c_int, a: *Actor) void {
    var step: c_int = 0;
    if (i > 0) {
        const texture = a.modelId;
        while (true) {
            const previous = psx.at(entries, step).*;
            step += 1;
            if (previous) |p| {
                if (p.modelId == texture) return;
            }
            if (step >= i) break;
        }
    }
    c.vs_actors_stepTextureScrolling(@ptrCast(a));
}

/// The actor's position moved by its companionState offset (`sign` 1) or back (-1).
fn shift(a: *Actor, sign: c_int) void {
    const o = &a.companionState;
    a.instance.position.vx = psx.conv(i16, @as(c_int, @as(u16, @bitCast(a.instance.position.vx))) +% sign *% @as(c_int, o.x));
    a.instance.position.vy = psx.conv(i16, @as(c_int, @as(u16, @bitCast(a.instance.position.vy))) +% sign *% @as(c_int, o.y));
    a.instance.position.vz = psx.conv(i16, @as(c_int, @as(u16, @bitCast(a.instance.position.vz))) +% sign *% @as(c_int, o.z));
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
            if (actor.instance.nBones != 0 and common.object.flags8(actor).* & 1 == 0 and actor.instance.attachment.companionMarker != 0xFC) {
                c.vs_actors_stepTextureAnimations(@ptrCast(actor));
                if (actor.instance.palettePulse.pulse.kind != 0) c.vs_actors_updatePalettePulse(@ptrCast(actor), null, 0);
                if (common.object.flags8(actor).* & 0xF00 != 0) c.vs_actors_updateActorAppearanceTransition(@ptrCast(actor));
                const flags = common.object.flags8(actor).*;
                common.object.flags8(actor).* = flags & 0x7FFF_FFFF;
                if (flags & 4 != 0) {
                    fadeColour(actor);
                    loadTexture(entries, i, actor);
                    if (common.object.flags5AC(actor).* & 3 != 0) c.vs_actors_updateActorRoute(i, @ptrCast(actor));
                    if (v.g.vs_gametime_tickspeed().* == 4) actor.framesPerStep *%= 2;
                    // PC: Ashley's stride at the pace of his speed (analog_move.c: a continuous analog pace): a frame with
                    // no step due leaves the pose as it is; the original steps every frame.
                    if (common.analog.stepDue(actor, i)) {
                        c.vs_actors_updateActorAnimationBlend(@ptrCast(actor));
                    } else {
                        // PC: no pose step due (his slowed stride): the rest of the frame's update still runs as in the original,
                        // once: the eased scale, turn and position (the facing's 12-frame turn, tweened moves) and the transform
                        // block his draw reads (his root offset; else the last actor's stays and he is drawn at its position).
                        // Only the animation's frame is gated by the stride's pace.
                        c.vs_actors_updateMotionAndLookAt(@ptrCast(actor), 0);
                    }
                    if (i == 0) common.analog.poseActor(actor, camera); // PC: his stride between its ticks (the draw only)
                    actor.framesPerStep = @as(u8, @intFromBool(common.object.animationFlags(actor).fastAnimation)) + 1;
                } else {
                    c.vs_actors_actorRootOffset(@ptrCast(actor));
                }
                if (common.object.flags8(actor).* & 0x2000 != 0) {
                    if (psx.at(entries, actor.instance.attachParent).*) |parent| {
                        c.vs_actors_drawActorModel(@ptrCast(actor), @ptrCast(psx.at(&parent.bones, actor.instance.attachment.attachBone)), 0);
                    } else {
                        // The C's block-scope statics (globalised by the build).
                        const reported = v.g.func_800AEF94__reported();
                        const before = reported.*;
                        reported.* = before +% 1;
                        if (before == 0) {
                            var line: [96]u8 = undefined;
                            _ = c.sprintf(&line, "[actor] slot %d is attached to bone %d of empty slot %d", i,
                                @as(c_int, actor.instance.attachment.attachBone), @as(c_int, actor.instance.attachParent));
                            c.pc_log(&line);
                        }
                        c.vs_actors_drawActorModel(@ptrCast(actor), @ptrCast(v.g.func_800AEF94__zero()), 0);
                    }
                } else {
                    c.vs_actors_drawActorModel(@ptrCast(actor), @ptrCast(camera), 0);
                    // PC: companionSlot 1 is the game's rim light (vs_battle_setActorEdgeHighlight): a second copy of the body
                    // drawn offset, behind it and flat in companionColor. The native renderer draws that rim on the body
                    // itself (actor_rim.c, the native shader's rim term); the copy is not drawn. 2 and up: a second body.
                    const attachmentId = actor.companionSlot;
                    if (attachmentId >= 2) {
                        const attached = psx.at(entries, actor.companionSlot).*.?;
                        c.vs_actors_stepTextureAnimations(@ptrCast(attached));
                        if (attached.instance.palettePulse.pulse.kind != 0) c.vs_actors_updatePalettePulse(@ptrCast(attached), null, 0);
                        if (common.object.flags8(attached).* & 0xF00 != 0) c.vs_actors_updateActorAppearanceTransition(@ptrCast(attached));
                        if (common.object.flags8(actor).* & 4 != 0) {
                            fadeColour(attached);
                            loadTexture(entries, i, attached);
                        }
                        shiftTable(actor.companionState.otDepth);
                        shift(actor, 1);
                        c.vs_actors_updateMotionAndLookAt(@ptrCast(actor), @as(c_int, actor.companionSlot));
                        c.vs_actors_drawActorModel(@ptrCast(actor), @ptrCast(camera), actor.companionSlot);
                        shiftTable(-@as(c_int, actor.companionState.otDepth));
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
            if (psx.getBits(weapon, "shown") != 0 and weapon.attachmentBone != 0) {
                if (psx.at(entries, psx.getBits(weapon, "actorId")).*) |actor| {
                    const flags = common.object.flags8(actor).*;
                    // PC: bit 12, the body lies behind the game's own eye: its weapons are left out. Where the view drawn is another
                    // and shows the body, they are drawn with it, for the picture only.
                    const passed = flags & 0x1000 != 0;
                    if (flags & 1 == 0 and flags & 2 != 0 and (!passed or drawnPastGame(actor))) {
                        const before = if (passed) weapon_model.keep(@ptrCast(weapon)) else null;
                        if (actor.instance.slot == 0) common.analog.poseWeapon(weapon, actor);
                        c.vs_actors_buildWeaponBoneChain(@ptrCast(weapon), @ptrCast(psx.at(&actor.bones, weapon.attachmentBone)));
                        if (before) |*kept| kept.putBack(@ptrCast(weapon));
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
                if (object.palettePulse.pulse.kind != 0) c.vs_actors_updatePalettePulse(null, @ptrCast(object), 0);
                if (psx.getBits(object, "unk9_0") != 0) c.vs_actors_updateActorAppearanceTransition(@ptrCast(object));
                c.vs_actors_placeGimmick(@ptrCast(object), @ptrCast(camera));
            }
        }
        i += 1;
        if (i >= 0x10) break;
    }
    pc_actor_bones_built();
    isActorUpdateComplete.* = 0;
    shiftTable(-4);
    v.g.vs_actors_renderPassCounter().* +%= 1;
}
