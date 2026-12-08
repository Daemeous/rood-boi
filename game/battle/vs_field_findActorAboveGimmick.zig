//! Object lookup for a vs_field_gimmickInstances slot (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const v = @import("views_3A1A0");
const c = @import("c_3A1A0");

/// orig: vs_field_findActorAboveGimmick (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Finds the object for a vs_field_gimmickInstances slot's key and index; null for an empty slot.
pub fn vs_field_findActorAboveGimmick(slot: ?*v.D_800F45E0_t, index: c_uint) callconv(.c) ?*v.D_800F4538_t {
    // ROOD_PC: vs_field_dropUnsupportedGimmickStack passes vs_field_gimmickInstances[0] when no object stacks on the
    // removed one; the slot can be empty (the PS1 reads low RAM here).
    const e = slot orelse return null;

    const raw: ?*anyopaque = c.vs_field_findActorOccupyingTile(
        @as(c_int, e.unk5C),
        @as(c_int, e.unk5E),
        @as(c_int, e.positionY),
        @bitCast(index),
    );
    const aligned: ?*align(4) anyopaque = @alignCast(raw);
    return @ptrCast(@alignCast(aligned));
}
