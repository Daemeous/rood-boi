//! Runs the handler of each set flag bit 24..31 of vs_effects_loadedTextureSlots and clears it, then frees the pfile buffer (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_6F014");
const c = @import("c_6F014");
const effect_images = @import("effect_images.zig");

/// orig: vs_effects_releaseEffectPackageResources (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Runs the handler of each set flag bit 24..31 of vs_effects_loadedTextureSlots and clears it, then frees the pfile buffer.
pub fn vs_effects_releaseEffectPackageResources() callconv(.c) void {
    var i: c_int = 24;
    while (i < 32) : (i +%= 1) {
        const flags: c_int = v.g.vs_effects_loadedTextureSlots().*;
        // i is 24..31: the shift amount is always in range.
        const bit: c_int = @bitCast(@as(c_uint, 1) << @intCast(i));
        if ((flags & bit) != 0) {
            _ = c.vs_render_retireTexturePages(psx.conv(c_uint, i), 1, 2);
            effect_images.release(i); // ROOD_PC: the page's image given up with it
            // Reads vs_effects_loadedTextureSlots again: the handler may have changed it.
            v.g.vs_effects_loadedTextureSlots().* &= ~bit;
        }
    }
    if (v.g.vs_battle_pfileBuf().*) |buf| {
        c.vs_main_freeHeapR(buf);
        v.g.vs_battle_pfileBuf().* = null;
    }
}
