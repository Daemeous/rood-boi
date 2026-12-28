//! Frees the gim_t block at vs_render_gimLayers and its three sub-images (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");
const gim_images = @import("gim_images.zig");

/// orig: vs_render_releaseGimImageSet (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Releases the gim_t block at vs_render_gimLayers once its image header is marked done, and clears the pointer.
pub fn vs_render_releaseGimImageSet() callconv(.c) void {
    const base: ?*v.gim_t = v.g.vs_render_gimLayers().*;
    if (base) |p| {
        if (psx.getBits(p, "loadState") == 3) {
            _ = c.vs_render_retireTexturePages(@as(c_uint, p.vramSlot), @as(c_uint, psx.getBits(p, "pageCount")), 6);
            gim_images.release(p.id); // ROOD_PC: its images given up with its pages
            c.vs_main_freeHeapR(@ptrCast(v.g.vs_render_gimLayers().*));
            v.g.vs_render_gimLayers().* = null;
        }
    }
}
