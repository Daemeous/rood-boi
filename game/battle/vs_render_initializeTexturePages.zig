//! Clears the battle flag table at vs_render_legacyTexturePageReservations and sets its first 25 entries to 0xFF (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");
const image = @import("common").image;
const model_images = @import("model_images.zig");

/// orig: vs_render_initializeTexturePages (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Zeroes the 32-byte flag table, sets its first 25 entries to 0xFF, and clears vs_content_overlayWorkspaceOwner (and frees the placed images).
pub fn vs_render_initializeTexturePages() callconv(.c) void {
    const table = v.g.vs_render_legacyTexturePageReservations();
    var i: usize = 0;
    while (i < 0x20) : (i += 1) {
        table[i] = 0;
    }
    i = 0;
    while (i < 0x19) : (i += 1) {
        table[i] = 0xFF;
    }
    v.g.vs_content_overlayWorkspaceOwner().* = 0;
    image.pc_image_free_placed(); // ROOD_PC: every page free, so every image the host placed in them goes
    model_images.resetPages(); // ROOD_PC: and no texture slot follows its image into a lent page
}
