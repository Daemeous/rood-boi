//! Fills gim's sine table and steps its keystream-driven angle (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const fixed_angle = @import("common").fixed_angle;
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_render_activateGimLayer (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Marks gim `arg0` as set up; in mode 2 fills its sine table, in mode 3 calls vs_render_reserveTexturePages on the base gim.
pub fn vs_render_activateGimLayer(arg0: c_uint, _: ?*anyopaque, _: [*c]u8) callconv(.c) void {
    const base: *v.gim_t = v.g.vs_render_gimLayers().*.?;
    const gim: *v.gim_t = psx.at(base, arg0);

    psx.setBits(gim, "visible", 1);

    if (psx.getBits(gim, "drawMode") == 2) {
        const p = &gim.scanlineWipeWidths;
        var angle: c_int = psx.conv(c_int, c.vs_battle_keystreamBits(9));
        var target: c_int = psx.conv(c_int, c.vs_battle_keystreamBits(10));

        var i: c_int = 0;
        while (i < 240) : (i +%= 1) {
            p[@as(usize, @intCast(i))] = psx.conv(i16, (fixed_angle.sineQ12(angle) >> 3) +% 320);
            const step: c_int = psx.conv(c_int, c.vs_battle_keystreamBits(8) -% 64);
            const next: c_int = psx.conv(c_int, c.vs_battle_keystreamBits(10));

            if (target < angle) {
                angle -%= step;

                if (target >= angle) {
                    target = next;
                }
            } else {
                angle +%= step;

                if (angle >= target) {
                    target = next;
                }
            }

            if (angle < 0) {
                angle = 128;
                target = psx.conv(c_int, c.vs_battle_keystreamBits(10));
            }
        }
    }

    if (psx.getBits(gim, "drawMode") == 3) {
        const sum: c_int = @as(c_int, base.vramSlot) +% @as(c_int, psx.getBits(base, "pageCount"));
        _ = c.vs_render_reserveTexturePages(psx.conv(c_uint, sum), 1, 6);
    }
}
