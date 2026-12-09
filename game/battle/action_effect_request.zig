//! Action effect targets stored in the shared battle request.
const v = @import("views_5BF94");

const ActionEffectTarget = extern struct {
    type: u16,
    colorPreset: u16,
    value: extern union {
        actor: u32,
        position: v.SVECTOR,
    },
};

pub const ActionEffectRequest = extern struct {
    effectId: u16,
    count: u8,
    otherCount: u8,
    source: ActionEffectTarget,
    targets: [16]ActionEffectTarget,
    others: [16]u8,
    position: v.SVECTOR,

    comptime {
        const Shared = v.func_800CF0E8_t;
        if (@sizeOf(@This()) != @sizeOf(Shared) or @alignOf(@This()) != @alignOf(Shared) or
            @offsetOf(@This(), "source") != @offsetOf(Shared, "sourceType") or
            @offsetOf(@This(), "targets") != @offsetOf(Shared, "firstTargetType") or
            @offsetOf(@This(), "others") != @offsetOf(Shared, "others") or
            @offsetOf(@This(), "position") != @offsetOf(Shared, "position"))
            @compileError("action effect request must match the shared layout");
    }
};
