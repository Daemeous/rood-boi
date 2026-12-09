//! Queues a display entry for an actor in the list at vs_battle_floatingLabels, rejecting off-screen positions when arg3 bit 7 is set (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const std = @import("std");
const common = @import("common");
const psx = common.psx;
const v = @import("views_2842C");
const c = @import("c_2842C");

/// orig: vs_battle_queueActorStatusLabel (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Adds an entry for `arg0` to the display list, counting earlier entries for it and keeping the last display length and kind.
pub fn vs_battle_queueActorStatusLabel(arg0: c_int, arg1: c_int, arg2: c_int, arg3: c_int) callconv(.c) c_int {
    var sp10: v.SVECTOR = std.mem.zeroes(v.SVECTOR);
    var i: c_int = 0;
    var found: c_int = 0;
    var frame: c_int = 0;
    var kind: c_int = 0;
    const list: ?[*]v.D_800F1BAC_t = @ptrCast(@alignCast(v.g.vs_battle_floatingLabels().*));

    while (i < v.g.vs_battle_floatingLabelCount().*) : (i +%= 1) {
        const e = psx.at(list.?, i);
        if (e.key.u8[0] == 2 and @as(c_int, e.key.u8[1]) == arg0) {
            frame = @as(c_int, e.displayTextLen) + 0xC;
            if (e.queueDelay >= 0) {
                kind = @as(c_int, e.frame);
                found +%= 1;
            }
        }
    }

    const slot: *v.D_800F1BAC_t = @ptrCast(@alignCast(c.vs_battle_reserveFloatingLabel()));
    if ((arg3 & 0x80) != 0) {
        if (c.vs_actors_targetPoint(arg0, 0xFB, psx.cptr(c.SVECTOR, &sp10), 0) != 0) return 0;
        if (psx.conv(u16, sp10.vx) >= 0x141) return 0;
        if (psx.conv(u16, sp10.vy) >= 0xF1) return 0;
    }
    const arg3_masked = arg3 & 0x7F;

    slot.key.u8[0] = 2;
    slot.positionX = 0;
    slot.positionY = 0;
    slot.positionZ = 0;
    slot.queueDelay = psx.conv(i16, found);
    slot.displayTextLen = if (frame < 0x25) psx.conv(u8, frame) else 0;
    slot.frame = psx.conv(u8, kind);
    slot.key.u8[1] = psx.conv(u8, arg0);
    slot.limb = psx.conv(u8, arg1);
    slot.colorFlags = psx.conv(u8, arg3_masked);
    slot.value = psx.conv(u16, arg2);

    const count = v.g.vs_battle_floatingLabelCount();
    count.* = psx.conv(i16, @as(c_int, count.*) +% 1);
    return 0;
}
