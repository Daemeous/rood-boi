//! Queues a stat-change display entry for a weapon or armor stat change (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const std = @import("std");
const psx = @import("common").psx;
const v = @import("views_2842C");
const c = @import("c_2842C");

/// orig: vs_battle_queueEquipmentStatChangeLabel (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Queues a stat-change display entry when the matching setting is on, after counting the queued kind-6 and kind-7 entries.
pub fn vs_battle_queueEquipmentStatChangeLabel(stat: c_int, slot: c_int, value: c_int) callconv(.c) c_int {
    const settings = v.g.vs_main_settings();
    if ((psx.getBits(settings, "weaponStatChange") != 0 and stat == 240) or
        (psx.getBits(settings, "armorStatChange") != 0 and stat != 240))
    {
        var kind: c_int = stat;
        switch (kind) {
            1 => {
                kind = 4;
            },
            2 => {
                kind = 2;
            },
            3 => {
                kind = 3;
            },
            4 => {
                kind = 6;
            },
            6 => {
                kind = 5;
            },
            241 => {
                kind = 1;
            },
            240 => {
                kind = 0;
            },
            else => {},
        }

        const base: [*c]v.D_800F1BAC_t = @ptrCast(@alignCast(v.g.vs_battle_floatingLabels().*));
        var count: c_int = 0;
        var i: c_int = 0;
        while (i < @as(c_int, v.g.vs_battle_floatingLabelCount().*)) : (i +%= 1) {
            const entry = psx.at(base, i);
            if (entry.key.u8[0] == 6 or entry.key.u8[0] == 7) {
                count +%= 1;
            }
        }

        const p: *v.D_800F1BAC_t = @ptrCast(@alignCast(c.vs_battle_reserveFloatingLabel()));
        p.key.u8[0] = 7;
        p.key.u8[1] = 0x7F;
        p.queueDelay = psx.conv(i16, count);
        p.scaleY = 0;
        p.frame = 0;
        p.colorFlags = psx.conv(u8, kind);
        p.limb = psx.conv(u8, slot);

        const sign: c_uint = (psx.conv(c_uint, value) & 0x8000_0000) >> 16;
        if ((value & 0x7FFF) >= 1000) {
            p.value = psx.conv(u16, @as(c_uint, 999) | sign);
        } else {
            p.value = psx.conv(u16, (psx.conv(c_uint, value) & 0x7FFF) | sign);
        }

        // The amount's digits, written no further than the record's text (held to 999 above: three digits and the NUL the original's
        // "%d" wrote). The original formatted it with the overlay's format string, unbounded.
        const digits = std.fmt.bufPrint(&p.displayText, "{d}", .{p.value & 0x7FFF}) catch p.displayText[0..0];
        if (digits.len < p.displayText.len) p.displayText[digits.len] = 0;
        p.displayTextLen = psx.conv(u8, digits.len);
        v.g.vs_battle_floatingLabelCount().* +%= 1;
    }

    return 0;
}
