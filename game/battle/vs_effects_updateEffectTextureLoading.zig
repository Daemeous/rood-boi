//! Battle file loader step: loads the next queued file into its VRAM slot and frees the load buffer when the queue is done (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const common = @import("common");
const psx = common.psx;
const image = common.image;
const effect_images = @import("effect_images.zig");
const v = @import("views_6F014");
const c = @import("c_6F014");

/// Starts one CD read into `buf`, or at the next call frees it (a read is in when it is queued): the static `_loadfile` of 6F014.c, carried here.
fn loadFile(asset: c_int, size: c_int, buf: ?*anyopaque) c_int {
    const cur = v.g.vs_effects_resourceReadSlot();
    if (cur.* == 0) {
        cur.* = c.vs_main_allocateAssetSlot(asset, size);
        c.vs_main_cdEnqueue(cur.*, buf);
        return 1;
    }

    c.vs_main_freeCdQueueSlot(cur.*);
    cur.* = 0;
    return 0;
}

/// orig: vs_effects_updateEffectTextureLoading (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Advances the battle file loader one step: loads the next queued file into its VRAM slot, and frees the load buffer when the queue is finished.
pub fn vs_effects_updateEffectTextureLoading() callconv(.c) c_int {
    if (v.g.vs_effects_textureLoadState().* == 0 and v.g.vs_effects_textureLoads().assetCount != 0) {
        v.g.vs_effects_textureLoadIndex().* = 0;
        c.vs_effects_setEffectTextureLoadState(1);
    }

    const temp_s1: c_uint = v.g.vs_effects_textureLoadState().*;
    // Uninitialised in the original for values other than 0..2; 0 is returned here.
    var var_s0: c_int = 0;

    // A plain switch (a labelled `continue :sw` emits a writable jump table in the
    // engine library's .data): case 2 falls through to case 0's store.
    switch (temp_s1) {
        1 => {
            if (v.g.vs_effects_textureLoadBuffer().* == null) {
                v.g.vs_effects_textureLoadBuffer().* = @ptrCast(@alignCast(common.heap.bytesR(c, "texture_load", 32768)));
            }

            const ctx = psx.at(&v.g.vs_effects_textureLoads().loadContexts, v.g.vs_effects_textureLoadIndex().*);
            var_s0 = loadFile(
                @as(c_int, ctx.asset),
                @as(c_int, ctx.size),
                @ptrCast(v.g.vs_effects_textureLoadBuffer().*),
            );

            if (var_s0 == 0) {
                var slot: c_int = @as(c_int, psx.at(&v.g.vs_effects_textureLoads().slots, v.g.vs_effects_textureLoadIndex().*).*);
                var region: v.RECT = undefined;

                if (psx.at(&v.g.vs_effects_textureLoads().isClut, v.g.vs_effects_textureLoadIndex().*).* == 0) {
                    slot +%= 24;
                    // ROOD_PC: a model's texture lent this page moves off it first, and gives the page back, so the reservation is the
                    // effect's (effect_images.zig; the original's reservation failed there and its load wrote over the model's texture)
                    effect_images.claim(@as(c_int, ctx.asset), slot);
                    _ = c.vs_render_reserveTexturePages(psx.conv(c_uint, slot), 1, 2);
                    // x86 shifts count by the low 5 bits.
                    const sh: u5 = @truncate(psx.conv(c_uint, slot));
                    v.g.vs_effects_loadedTextureSlots().* |= @bitCast(@as(c_uint, temp_s1) << sh);
                    // ROOD_PC: the page's image, placed where the game reserved it (effect_images.zig)
                    effect_images.place(@as(c_int, ctx.asset), slot, v.g.vs_effects_textureLoadBuffer().*);
                } else {
                    region.x = 768;
                    region.y = psx.conv(i16, slot +% 240);
                    region.w = 256;
                    region.h = psx.conv(i16, 5 -% slot);
                    image.upload(&region, v.g.vs_effects_textureLoadBuffer().*, image.palette, "effects.palettes");
                }

                v.g.vs_effects_textureLoadIndex().* +%= 1;

                if (v.g.vs_effects_textureLoads().assetCount == v.g.vs_effects_textureLoadIndex().*) {
                    c.vs_effects_setEffectTextureLoadState(2);
                }

                var_s0 = 1;
            }
        },
        2 => {
            if (v.g.vs_effects_textureLoadBuffer().* != null) {
                c.vs_main_freeHeapR(@ptrCast(v.g.vs_effects_textureLoadBuffer().*));
                v.g.vs_effects_textureLoadBuffer().* = null;
            }
            var_s0 = 0;
        },
        0 => {
            var_s0 = 0;
        },
        else => {},
    }

    return var_s0;
}
