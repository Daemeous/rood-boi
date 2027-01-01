//! Queues a damage-number entry over an actor's limb (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const std = @import("std");
const psx = @import("common").psx;
const v = @import("views_2842C");
const c = @import("c_2842C");

/// orig: vs_battle_queueActorValueLabel (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Queues the number `value` (low 15 bits, capped at 999; bit 31 kept as bit 15) at `actor`'s limb `limbIndex`
/// (-1: the actor itself), stacked over its earlier entries; bit 7 of `flags` skips actors off screen.
/// Returns 0, or -2 when the limb or a position cannot be read.
pub fn vs_battle_queueActorValueLabel(actor: c_int, limbIndex: c_int, value: c_int, flags: c_int) callconv(.c) c_int {
    var position: v.SVECTOR = undefined;
    var limb: c_int = undefined;
    if (limbIndex != -1) {
        limb = c.vs_actors_findBoneIndex(actor, limbIndex, 2);
        if (limb < 0) return -2;
    } else {
        limb = 255;
    }

    var count: c_int = 0;
    var frame: c_int = 0;
    var i: c_int = 0;
    while (i < @as(c_int, v.g.vs_battle_floatingLabelCount().*)) : (i +%= 1) {
        const e = psx.at(queue(), i);
        if (e.key.u8[0] == 1 and @as(c_int, e.key.u8[1]) == actor and e.queueDelay >= 0) {
            frame = e.frame;
            count +%= 1;
        }
    }
    var stacked: c_int = 0;
    i = 0;
    while (i < @as(c_int, v.g.vs_battle_floatingLabelCount().*)) : (i +%= 1) {
        const e = psx.at(queue(), i);
        if (e.key.u8[0] == 1 and @as(c_int, e.key.u8[1]) == actor and @as(c_int, e.limb) == limb and
            @as(c_int, e.queueDelay) == count -% 1)
        {
            stacked = 128;
            break;
        }
    }

    const p: *v.D_800F1BAC_t = @ptrCast(@alignCast(c.vs_battle_reserveFloatingLabel()));
    const result = if (limb != 255)
        @import("bone_in_world.zig").point(actor, limb, @ptrCast(p), .middle)
    else
        c.vs_actors_anchorPoint(actor, 255, @ptrCast(p), 2);
    if (result != 0) return -2;

    var mode = flags;
    if (mode & 128 != 0) {
        if (c.vs_actors_targetPoint(actor, 251, @ptrCast(&position), 0) != 0) return 0;
        if (@as(u16, @bitCast(position.vx)) >= 321) return 0;
        if (@as(u16, @bitCast(position.vy)) >= 241) return 0;
    }
    mode &= 127;
    if (c.vs_actors_anchorPoint(actor, 251, @ptrCast(&position), 0) != 0) return -2;

    p.scaleX = 4096;
    p.scaleY = 4096;
    p.positionX = psx.conv(i16, @as(c_int, p.positionX) -% position.vx);
    p.positionY = psx.conv(i16, @as(c_int, p.positionY) -% position.vy);
    p.positionZ = psx.conv(i16, @as(c_int, p.positionZ) -% position.vz);
    p.key.u8[0] = 1;
    p.queueDelay = psx.conv(i16, count);
    p.frame = psx.conv(u8, frame);
    p.key.u8[1] = psx.conv(u8, actor);
    p.limb = psx.conv(u8, limb);
    p.colorFlags = psx.conv(u8, mode | stacked);
    const amount = value & 0x7FFF;
    const sign: c_uint = (psx.conv(c_uint, value) >> 16) & 0x8000;
    if (amount > 999) {
        p.value = psx.conv(u16, @as(c_uint, 999) | sign);
    } else {
        p.value = psx.conv(u16, psx.conv(c_uint, amount) | sign);
    }
    // The amount's digits, written no further than the record's text (held to 999 above: three digits and the NUL the original's
    // "%d" wrote). The original formatted it with the overlay's format string, unbounded.
    const digits = std.fmt.bufPrint(&p.displayText, "{d}", .{p.value & 0x7FFF}) catch p.displayText[0..0];
    if (digits.len < p.displayText.len) p.displayText[digits.len] = 0;
    p.displayTextLen = psx.conv(u8, digits.len);
    v.g.vs_battle_floatingLabelCount().* +%= 1;
    return 0;
}

/// *vs_battle_floatingLabels as its entries (the views give the pointer opaque), read each time as the C does.
inline fn queue() [*c]v.D_800F1BAC_t {
    return @ptrCast(@alignCast(v.g.vs_battle_floatingLabels().*));
}
