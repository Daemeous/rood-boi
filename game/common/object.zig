//! The battle object's (D_800F4538_t) whole-word views of its bitfield runs. Each is anchored on a named
//! field, so a layout change moves them with it. `a` is a pointer to any view of D_800F4538_t.
const psx = @import("psx.zig");

/// The header (vs_actors_ModelInstance) of an object, or the pointer itself when `a` already points to one.
inline fn header(a: anytype) @TypeOf(if (@hasField(@typeInfo(@TypeOf(a)).pointer.child, "instance")) &a.instance else a) {
    return if (comptime @hasField(@typeInfo(@TypeOf(a)).pointer.child, "instance")) &a.instance else a;
}

/// The model instance's flag run: bytes 8..B, the movement and drawing flags.
/// The actor's pose steps due this frame (the animation's speed: 1, 2 hasted).
pub inline fn animationSteps(a: anytype) *u8 {
    return &a.framesPerStep;
}

pub inline fn flags8(a: anytype) *align(1) c_uint {
    return psx.bitsAt(c_uint, &header(a)._bits_skip, 0);
}
const ModelSupport = packed struct(u8) {
    supportLayer: u4,
    placementLayer: u4,
};

/// The layer byte after the model's first four flag bytes.
pub inline fn modelSupport(a: anytype) *ModelSupport {
    const model = header(a);
    const layer = @TypeOf(model.*).bitfields.supportLayer;
    const placement = @TypeOf(model.*).bitfields.placementLayer;
    comptime {
        if (layer.bit != 0 or layer.width != 4 or placement.byte != layer.byte or
            placement.bit != 4 or placement.width != 4)
            @compileError("model support layers must match the shared bitfields");
    }
    return @ptrCast(&model._bits_skip[layer.byte - @offsetOf(@TypeOf(model.*), "_bits_skip")]);
}
/// The state flag run after the bone matrices.
pub inline fn flags5AC(a: anytype) *align(1) c_uint {
    return psx.bitsAt(c_uint, &a._bits_routePhase, 0);
}
const ActorAnimationFlags = packed struct(u8) {
    jumpProfile: u2,
    jumpStarted: bool,
    fastAnimation: bool,
    previewPose: bool,
    holdsTextureSlots: bool,
    reserved: u2,
};

/// The actor's animation flags after the state word.
pub inline fn animationFlags(a: anytype) *const ActorAnimationFlags {
    const Actor = @TypeOf(a.*);
    const fastAnimation = Actor.bitfields.fastAnimation;
    comptime {
        if (fastAnimation.bit != 3 or fastAnimation.width != 1)
            @compileError("fast animation must match the shared actor bitfield");
    }
    return @ptrCast(&a._bits_routePhase[fastAnimation.byte - @offsetOf(Actor, "_bits_routePhase")]);
}
/// unkC54's flag run.
pub inline fn flags119C(a: anytype) *align(1) c_uint {
    return psx.bitsAt(c_uint, &a.pose._bits_unk548_0, 0);
}

/// The room an object takes in its actor's heap block: the struct rounded up to 0x100 bytes (VS_OBJECT_REGION).
pub fn region(comptime T: type) usize {
    return (@sizeOf(T) + 0xFF) & ~@as(usize, 0xFF);
}
