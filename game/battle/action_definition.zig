//! The targeting fields of the shared action definition (vs_action_t).
const psx = @import("common").psx;
const v = @import("views_146C");

const ActionTargeting = extern struct {
    id: u8,
    effectId: u8,
    flags: packed struct(u8) {
        returnsToMenuOnCancel: bool,
        actionType: u3,
        category: u4,
    },
    cost: u8,
    rangeX: u8,
    rangeY: u8,
    rangeZ: u8,
    rangeShape: packed struct(u8) {
        shape: u3,
        angle: u5,
    },

    comptime {
        if (@offsetOf(@This(), "flags") != v.vs_action_t.bitfields.category.byte or
            @offsetOf(@This(), "rangeShape") != v.vs_action_t.bitfields.angle.byte or
            @sizeOf(@This()) != @offsetOf(v.vs_action_t, "aoe_0"))
            @compileError("action targeting layout changed");
    }
};

pub inline fn targeting(action: *v.vs_action_t) *const ActionTargeting {
    return @ptrCast(action);
}

pub inline fn categoryIncludesActingActor(category: u4) bool {
    return psx.GlobalMany(u8, "vs_battle_actionCategoryIncludesSource").ptr()[category] != 0;
}

pub inline fn categoryTargetActorMask(category: u4) u8 {
    return psx.GlobalMany(u8, "vs_battle_actionCategoryTargetActorMasks").ptr()[category];
}
