//! Action selection state shared by the battle menu and its callers.
const v = @import("views_5BF94");
const std = @import("std");

pub const ActionSelection = extern struct {
    menuStatus: i16,
    selectionKind: i16,
    executeAbility: @FieldType(v.D_800F18EC_t, "executeAbility"),

    comptime {
        std.debug.assert(@offsetOf(ActionSelection, "menuStatus") == 0);
        std.debug.assert(@offsetOf(ActionSelection, "selectionKind") == 2);
        std.debug.assert(@offsetOf(ActionSelection, "executeAbility") == 4);
        std.debug.assert(@sizeOf(ActionSelection) == @sizeOf(v.D_800F18EC_t));
        std.debug.assert(@alignOf(ActionSelection) == @alignOf(v.D_800F18EC_t));
    }
};
