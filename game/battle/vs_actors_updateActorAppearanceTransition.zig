//! Battle object colour fade and CLUT animation, with its weapon models'
//! (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const fixed_angle = @import("common").fixed_angle;
const psx = @import("common").psx;
const v = @import("views_40564");
const c = @import("c_40564");

/// An object's stats block (a.unk5EC) up to the one field read here: how far its fade-out slide goes.
const SlideStats = extern struct { before: [0x50]u8, slideRadius: u16 };
/// The object's colour tint (a.baseColor): red, green and blue, then the step count of the flash.
const Tint = extern struct { r: u8, g: u8, b: u8, flashStep: u8 };
/// The two palettes of a playing object (a.unk11A4): what its colours fade from (160 entries), and the live ones the fade writes (the same).
const ClutBank = extern struct { before: [0x280]u8, reference: [0xA0]u16, current: [0xA0]u16 };
/// The same for a prop (a.unk6C): 16 entries each.
const PropClut = extern struct { before: [0xC0]u8, reference: [16]u16, current: [16]u16 };

/// orig: vs_actors_updateActorAppearanceTransition (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Runs one frame of an object's colour fade and CLUT animation, and of its weapon models'.
pub fn vs_actors_updateActorAppearanceTransition(arg0: ?*v.D_800F45E0_t) callconv(.c) void {
    const State = enum { block19, block20, block32, block38, block60, tail };
    const a = arg0.?;
    const stats: *const SlideStats = @ptrCast(@alignCast(&a.unk5EC));
    const tint: *Tint = @ptrCast(&a.baseColor);
    const bank: *ClutBank = @ptrCast(@alignCast(&a.unk11A4));
    const prop: *PropClut = @ptrCast(@alignCast(&a.unk6C));
    var sp18: v.SVECTOR = undefined;
    var sp20: v.SVECTOR = undefined;
    var sp28: [*c]u16 = null;
    var sp2C: c_int = 0;
    var sp30: [*c]u16 = null;
    var reference: [*c]u16 = null;
    var var_s0: c_int = 0;
    var var_s2: c_int = 0;
    var var_s3: c_int = 0;
    var var_s4: c_int = 0;
    var var_s5: ?*v.D_800F45E0_t = null;
    var var_s6: c_int = 0;
    var var_v0: c_int = 0;
    var var_v1: c_int = 0;
    var var_a1: c_int = 0;
    var var_fp: [*c]u16 = null;
    var weapon0: ?*v.vs_battle_wepModels_t = null;

    // Phase 1: slide the object by the sine of its angle.
    const temp_v1: c_uint = psx.bitsAt(c_uint, &a._bits_unk8_0, 0).*;
    if (((temp_v1 >> 8) & 0xF) < 6) {
        if ((temp_v1 & 0x70000) != 0) {
            var_v0 = fixed_angle.sineQ12(0x200) *% @as(c_int, stats.slideRadius);
            var_a1 = var_v0;
            if (var_v0 < 0) var_a1 = var_v0 +% 0xFFF;
            c.vs_field_sampleActorCollisionPerimeter(a, var_a1 >> 12);
            c.vs_field_applyActorWallRepulsion(a, &a.slideX);
            const temp_a2: u16 = @bitCast(a.slideZ);
            a.slideX = psx.conv(i16, @divTrunc(@as(c_int, a.slideX), 2));
            a.slideZ = psx.conv(i16, @divTrunc(@as(c_int, psx.conv(i16, temp_a2)), 2));
            c.vs_actors_updateActorJumpAndFall(@as(c_int, a.slot), @ptrCast(a));
            if ((psx.bitsAt(u16, &a._bits_unk8_0, 2).* & 7) >= 4) {
                if (a.slot != 0) {
                    _ = c.vs_actors_findActorAnimationHeader(a, 0xAB, &sp28);
                    if (sp28 != null) {
                        psx.bitsAt(u32, &a._bits_unk5AC_0, 0).* &= 0xFEFF_FFFF;
                        c.vs_actors_playActorAnimation(@as(c_int, a.slot), 0x47, 0, 8);
                        psx.bitsAt(u32, &a._bits_unk5AC_0, 0).* |= 0x0100_0000;
                    }
                }
            }
        }
    }

    // Phase 2: the fade step, from the tick speed.
    const temp_v1_2: c_uint = psx.bitsAt(c_uint, &a._bits_unk8_0, 0).*;
    const tick: c_uint = @bitCast(v.g.vs_gametime_tickspeed().*);
    const tickSum: c_int = @bitCast(tick +% (tick >> 31));
    var_s4 = tickSum >> 1;
    var_s6 = 0;
    if ((temp_v1_2 & 0x80) != 0) {
        var_s6 = 1;
        if ((psx.bitsAt(u32, &a._bits_unk5AC_0, 0).* & 0x0800_0000) != 0) {
            sp2C = 0xA0;
        } else {
            var_s6 = 0;
            sp2C = 0x10;
        }
        const entry: usize = @intCast(var_s6);
        var_fp = &bank.current[entry];
        sp30 = &bank.reference[entry];
    } else {
        var_s5 = a;
        sp2C = 0x10;
        var_fp = &prop.current;
        sp30 = &prop.reference;
        if ((temp_v1_2 & 0xF00) == 0x200) var_s4 *%= 2;
    }

    const mode: c_int = psx.conv(c_int, (psx.bitsAt(c_uint, &a._bits_unk8_0, 0).* >> 8) & 0xF);
    var st: State = undefined;
    switch (mode) {
        2 => {
            var_s2 = 0;
            st = .block19;
        },
        3 => {
            var_s3 = 0;
            var_s2 = 1;
            st = .block20;
        },
        4 => {
            if ((psx.bitsAt(u32, &a._bits_unk5AC_0, 0).* & 8) != 0) {
                var_s5 = psx.at(v.g.vs_field_gimmickInstances(), a.linkedGimmick).*;
                const v5 = var_s5.?;
                c.vs_actors_anchorPoint(@as(c_int, v5.parent), 0xF0, @ptrCast(&sp18), 1);
                c.vs_actors_anchorPoint(@as(c_int, v5.parent), 0xF1, @ptrCast(&sp20), 1);
                v5.positionX = a.positionX;
                v5.positionZ = a.positionZ;
                v5.positionY = psx.conv(i16, @divTrunc(@as(c_int, sp18.vy) + @as(c_int, sp20.vy), 2) +% 0x3C);
                const angle: c_int = @as(c_int, psx.conv(u16, a.rotationY));
                v5.mode = 0xFC;
                v5.slideX = 0;
                v5.velocityY = 0;
                v5.parent = 0xFF;
                v5.rotationY = psx.conv(i16, (@as(c_int, psx.conv(u16, v5.rotationY)) +% angle) & 0xFFF);
                psx.bitsAt(u32, &a._bits_unk5AC_0, 0).* &= 0xFFFF_FFF7;
                v.g.vs_actors_pushedGimmickIndex().* = a.linkedGimmick;
            }
            var_v1 = @as(c_int, psx.conv(u8, a.baseColor)) -% (var_s4 *% 4);
            var_s3 = 0;
            if (var_v1 < 0) var_v1 = 0;
            if (var_v1 != 0) var_s3 = 1;
            tint.r = psx.conv(u8, var_v1);
            tint.g = psx.conv(u8, var_v1);
            var_s0 = @as(c_int, psx.conv(i8, a.fadeRed));
            var_s0 +%= var_s4 *% 2;
            tint.b = psx.conv(u8, var_v1);
            if (var_s0 >= 0x41) var_s0 = 0x40;
            if (var_s0 != 0x40) var_s3 = 1;
            a.fadeRed = psx.conv(u8, var_s0);
            st = .block32;
        },
        6 => {
            var_s2 = 3;
            var_v1 = @as(c_int, tint.flashStep);
            var_v1 +%= 1;
            var_v0 = var_v1 & 255;
            var_s3 = @as(c_int, @intFromBool(psx.conv(c_uint, var_v0) < 15));
            var_s0 = @as(c_int, psx.conv(i8, a.fadeRed));
            var_s0 +%= var_s4 *% 2;
            var_v0 = @as(c_int, @intFromBool(var_s0 < 0x41));
            tint.flashStep = psx.conv(u8, var_v1);
            st = .block60;
        },
        7 => {
            var_s3 = 0;
            var_s2 = 1;
            var_s0 = @as(c_int, psx.conv(i8, a.fadeRed));
            var_s0 +%= var_s4 *% 2;
            var_v0 = @as(c_int, @intFromBool(var_s0 < 0x41));
            st = .block60;
        },
        9 => {
            var_s3 = 0;
            var_s2 = 2;
            tint.r = 0xFF;
            tint.g = 255;
            tint.b = 255;
            st = .block20;
        },
        10 => {
            var_s3 = 0;
            const temp_v1_5: c_int = @as(c_int, psx.conv(i8, a.fadeGreen));
            var_s0 = @as(c_int, psx.conv(i8, a.fadeRed));
            var_s0 -%= var_s4 *% 2;
            var_s2 = 4;
            if (var_s0 < temp_v1_5) var_s0 = temp_v1_5;
            if (var_s0 != temp_v1_5) var_s3 = 1;
            a.fadeRed = psx.conv(u8, var_s0);
            var_s3 |= c.vs_actors_stepRgbTowardTarget(&tint.r, &a.tint.red, (0 -% var_s4) *% 8);
            st = .block20;
        },
        11 => {
            psx.bitsAt(u32, &a._bits_unk8_0, 0).* &= 0xFFFF_F0FF;
            return;
        },
        12 => {
            var_s3 = 0;
            var_s2 = 5;
            st = .block20;
        },
        14 => {
            a.fadeRed = 0x40;
            var_s2 = 6;
            st = .block19;
        },
        else => return,
    }

    while (true) {
        switch (st) {
            .block19 => {
                var_s3 = 0;
                st = .block20;
            },
            .block20 => {
                var_s3 |= c.vs_actors_applyPaletteTransition(var_fp, sp2C -% var_s6, var_s4, var_s2, sp30);
                if ((psx.bitsAt(u32, &a._bits_unk8_0, 0).* & 0x80) != 0) {
                    var_s0 = 0;
                    while (true) {
                        weapon0 = psx.at(v.g.vs_battle_wepModels(), @as(c_int, a.slot) *% 2 +% var_s0).*;
                        if (weapon0) |w| {
                            reference = &w.workingPalette;
                            var_s3 |= c.vs_actors_applyPaletteTransition(&w.uploadPalette, @as(c_int, w.nClutColors), var_s4, var_s2, reference);
                        }
                        var_s0 +%= 1;
                        if (!(var_s0 < 2)) break;
                    }
                }
                if (((psx.bitsAt(u32, &a._bits_unk8_0, 0).* & 0xF00) == 0x300) and var_s3 == 0) {
                    a.baseColor = 0x404040;
                    _ = c.vs_actors_applyPaletteTransition(var_fp, sp2C -% var_s6, var_s4, 2, sp30);
                    var_s0 = 0;
                    if ((psx.bitsAt(u32, &a._bits_unk8_0, 0).* & 0x80) != 0) {
                        while (true) {
                            weapon0 = psx.at(v.g.vs_battle_wepModels(), @as(c_int, a.slot) *% 2 +% var_s0).*;
                            if (weapon0) |w| {
                                reference = &w.workingPalette;
                                _ = c.vs_actors_applyPaletteTransition(&w.uploadPalette, @as(c_int, w.nClutColors), var_s4, 2, reference);
                            }
                            var_s0 +%= 1;
                            if (!(var_s0 < 2)) break;
                        }
                        st = .block32;
                    } else {
                        st = .block38;
                    }
                } else {
                    st = .block32;
                }
            },
            .block32 => {
                if ((psx.bitsAt(u32, &a._bits_unk8_0, 0).* & 0x80) != 0) {
                    c.vs_main_loadClut(&bank.current[0], @as(c_uint, a.slot) +% 4, 0, psx.conv(c_uint, sp2C));
                    var_s0 = 0;
                    var clutOffset: c_int = 0xA0;
                    while (true) {
                        weapon0 = psx.at(v.g.vs_battle_wepModels(), @as(c_int, a.slot) *% 2 +% var_s0).*;
                        if (weapon0) |w| {
                            psx.setBits(w, "ownerMotionState", psx.getBits(a, "unk9_0"));
                            c.vs_main_loadClut(&w.uploadPalette, @as(c_uint, a.slot) +% 4, psx.conv(c_uint, clutOffset), @as(c_uint, w.nClutColors));
                        }
                        var_s0 +%= 1;
                        clutOffset +%= 0x30;
                        if (!(var_s0 < 2)) break;
                    }
                    st = .tail;
                } else {
                    st = .block38;
                }
            },
            .block38 => {
                const shown: *PropClut = @ptrCast(@alignCast(&var_s5.?.unk6C));
                c.vs_main_loadClut(&shown.current, 0x1F, @as(c_uint, var_s5.?.slot) *% 0x10, 0x10);
                st = .tail;
            },
            .block60 => {
                if (var_v0 == 0) var_s0 = 0x40;
                a.fadeRed = psx.conv(u8, var_s0);
                st = .block20;
            },
            .tail => {
                if (var_s3 == 0) {
                    const temp_v0_3: c_uint = psx.bitsAt(u32, &a._bits_unk8_0, 0).*;
                    const temp_v1_3: c_uint = (temp_v0_3 & 0xFFFF_F0FF) |
                        ((((temp_v0_3 >> 8) & 0xF) +% 1) & 0xF) << 8;
                    psx.bitsAt(u32, &a._bits_unk8_0, 0).* = temp_v1_3;
                    var_s0 = 0;
                    if ((temp_v1_3 & 0x80) != 0) {
                        while (true) {
                            weapon0 = psx.at(v.g.vs_battle_wepModels(), @as(c_int, a.slot) *% 2 +% var_s0).*;
                            if (weapon0) |w| {
                                psx.setBits(w, "ownerMotionState", psx.getBits(a, "unk9_0"));
                            }
                            var_s0 +%= 1;
                            if (!(var_s0 < 2)) break;
                        }
                    }
                }
                return;
            },
        }
    }
}
