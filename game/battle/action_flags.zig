//! An action row's flag halfword.
const psx = @import("common").psx;
const v = @import("views_battle_helpers");

/// An action's flag halfword (its flagsE_* bit groups put back together: bits 0-6, 7, 8-12, 13, 14-15).
pub fn of(action: *const v.vs_action_t) c_uint {
    return @as(c_uint, psx.getBits(action, "flagsE_0")) | (@as(c_uint, psx.getBits(action, "flagsE_3")) << 7) |
        (@as(c_uint, psx.getBits(action, "flagsE_4")) << 8) | (@as(c_uint, psx.getBits(action, "flagsE_13")) << 13) |
        (@as(c_uint, psx.getBits(action, "flagsE_14")) << 14);
}
