//! Builds the effect transform states of an effect from its definitions
//! (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// A request's actor target as the effect's context keeps it (its `value` bytes): the actor, a reserved byte, and the part of the actor's model.
const ActorTarget = extern struct { actor: u8, reserved: u8, part: u8 };

/// The actor target in a context's source or target slot (the slot's `type` is 4 when it holds one, else a position).
fn actorOf(slot: anytype) *align(1) const ActorTarget {
    return @ptrCast(&slot.value);
}

/// Byte `n` (0..3) of a little-endian word.
fn byteOf(word: c_int, comptime n: u5) u8 {
    return @truncate(@as(c_uint, @bitCast(word)) >> (8 * n));
}

/// orig: vs_effects_initializeTransformStates (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Fills each effect transform state from its definition: rotation, the actor and bone it is attached to, and its target.
pub fn vs_effects_initializeTransformStates(arg0: ?*v.vs_effects_EffectInstance) callconv(.c) void {
    var i: c_int = 0;
    while (i < @as(c_int, psx.get(v.g.vs_effects_package().*.?.block9Data).?.transformCount)) : (i +%= 1) {
        const ctx = arg0.?;
        const raw10: *align(4) anyopaque = @alignCast(psx.get(v.g.vs_effects_package().*.?.block10Data).?);
        const definitions: [*]v.func_800D0B30_t = @ptrCast(raw10);
        const definition: *v.func_800D0B30_t = &definitions[@intCast(i)];
        const transforms: [*]v.func_800CE714_t2_2 = @ptrCast(&ctx.transforms);
        const state: *v.effectTransformState = @ptrCast(&transforms[@intCast(i)]);

        state.rotation[0] = psx.conv(i16, definition.rotationXAndTarget);
        state.rotation[1] = psx.conv(i16, definition.rotationYAndLimits);
        state.rotation[2] = psx.conv(i16, definition.rotationZAndShape);
        state.position.vx = 0;
        state.position.vy = 0;
        state.position.vz = 0;
        c.vs_core_mathIdentityRotation(@ptrCast(&state.facing));
        state.flags = 0;
        state.frame = 0;
        @as(*align(1) c_int, @ptrCast(&state.actor)).* = 0;

        if ((@as(c_int, definition.flags) & 2) != 0) {
            switch (@as(c_int, definition.flags) & 0x18) {
                0x10 => {
                    if (ctx.context.emitTo.type == 4) {
                        state.actor = actorOf(&ctx.context.emitTo).actor;
                        state.bone = actorOf(&ctx.context.emitTo).part;
                    } else {
                        state.actor = 0xFF;
                        c.vs_core_mathTranslationTransform(@ptrCast(&ctx.context.emitTo.value), @ptrCast(&state.attachment));
                    }
                },
                8 => {
                    if (ctx.context.emitFrom.type == 4) {
                        state.actor = actorOf(&ctx.context.emitFrom).actor;
                        state.bone = actorOf(&ctx.context.emitFrom).part;
                    } else {
                        state.actor = 0xFF;
                        c.vs_core_mathTranslationTransform(@ptrCast(&ctx.context.emitFrom.value), @ptrCast(&state.attachment));
                    }
                },
                0 => {
                    state.actor = psx.conv(u8, definition.attachmentActorBone);
                    state.bone = 0;
                },
                else => {},
            }
            if ((@as(c_int, definition.flags) & 4) == 0)
                state.bone = @truncate(definition.attachmentActorBone >> 8);
        }

        if ((@as(c_int, definition.flags) & 0x80) != 0) {
            switch (@as(c_int, definition.flags) & 0xC00) {
                0x800 => {
                    if (ctx.context.emitTo.type == 4) {
                        state.targetActor = actorOf(&ctx.context.emitTo).actor;
                        state.targetBone = actorOf(&ctx.context.emitTo).part;
                    } else {
                        state.targetActor = 0xFF;
                        state.saved = @as(*const v.SVECTOR, @ptrCast(&ctx.context.emitTo.value)).*;
                    }
                },
                0x400 => {
                    if (ctx.context.emitFrom.type == 4) {
                        state.targetActor = actorOf(&ctx.context.emitFrom).actor;
                        state.targetBone = actorOf(&ctx.context.emitFrom).part;
                    } else {
                        state.targetActor = 0xFF;
                        state.saved = @as(*const v.SVECTOR, @ptrCast(&ctx.context.emitFrom.value)).*;
                    }
                },
                0 => {
                    state.targetActor = byteOf(definition.rotationXAndTarget, 2) & 31;
                    state.targetBone = 0;
                },
                else => {},
            }
            if ((@as(c_int, definition.flags) & 0x200) == 0)
                state.targetBone = byteOf(definition.rotationXAndTarget, 3);
        }
    }
}
