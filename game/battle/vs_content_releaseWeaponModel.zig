//! Releases weapon model slot `index`: its offsets block (unless another model shares it), its texture references, and the slot itself (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;
const v = @import("views_30DB0");
const weapon_records = @import("weapon_records.zig");
const c = @import("c_30DB0");
const model_images = @import("model_images.zig");

/// orig: vs_content_releaseWeaponModel (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Releases weapon model slot `index`; returns -1 if the slot is empty.
pub fn vs_content_releaseWeaponModel(index: c_int) callconv(.c) c_int {
    const model = weapon_records.at(v.g.vs_battle_wepModels(), index) orelse return -1;
    if (model.nBones == 0) return -1;

    if (psx.getBits(model, "actorId") != 0) {
        var objData: v.vs_battle_objectData = undefined;
        objData.index = psx.conv(i8, index);
        objData.modelId = psx.conv(i16, model.modelId);

        if (index >= 4) {
            // Look for another slot that shares this model's offsets block.
            const shared = blk: {
                const wepModels = v.g.vs_battle_wepModels();
                var i: c_int = 0;
                while (i < 20) : (i +%= 1) {
                    const other = wepModels[@intCast(i)];
                    if (i != @as(c_int, objData.index) and other != null and
                        (psx.getBits(other.?, "actorId") != 0 or @as(c_int, objData.index) < 4) and
                        @as(c_int, other.?.modelId) == @as(c_int, objData.modelId))
                    {
                        objData.dataAddr = psx.conv(u32, i);
                        break :blk true;
                    }
                }
                break :blk false;
            };
            if (!shared) {
                c.vs_main_freeHeap(@ptrCast(psx.get(model.offsets)));
            }
        } else {
            c.vs_main_freeHeap(@ptrCast(psx.get(model.offsets)));
        }
    }

    // The texture slot is unchecked in the original: index without a bound. ROOD_PC: a model that holds no slot (0xFF: its load
    // failed and gave its slots back) counts none down.
    if (model.texSlot < 20) {
        const textures = v.g.vs_battle_wepTextures();
        psx.at(textures, @as(c_int, model.texSlot)).refCount -%= 1;
        var emptied = psx.at(textures, @as(c_int, model.texSlot)).refCount == 0;
        if (psx.getBits(model, "isWideTexture") != 0) {
            psx.at(textures, @as(c_int, model.texSlot) +% 1).refCount -%= 1;
            emptied = emptied or psx.at(textures, @as(c_int, model.texSlot) +% 1).refCount == 0;
        }
        // ROOD_PC: the texture's image goes when a slot it spans has no user left (another load may take that slot)
        if (emptied) model_images.release(.weapon, model.texSlot, if (psx.getBits(model, "isWideTexture") != 0) 2 else 1);
    }

    psx.at(v.g.vs_battle_wepModels(), index).* = null;
    return 0;
}
