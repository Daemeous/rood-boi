//! Object slot release: frees a battle object's model data and clears its slot
//! (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");
const model_images = @import("model_images.zig");
const image = common.image;

/// orig: vs_content_releaseActorModel (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Releases object slot `slot`: frees its model data unless another slot shares it, then clears the slot. Returns -1 for an empty slot.
pub fn vs_content_releaseActorModel(slot: c_int) callconv(.c) c_int {
    if (slot >= 0x11) return -1;

    const temp = psx.at(v.g.vs_actors_actorRecords(), slot).* orelse return -1;

    if (@as(c_int, temp.modelId) != 0x7F) {
        var sp10: v.vs_battle_objectData = undefined;
        sp10.index = psx.conv(i8, slot);
        sp10.modelId = psx.conv(i16, temp.modelId);

        // Another slot (not this one) with the same model: its data is shared, so nothing is freed.
        const found: bool = blk: {
            const d = v.g.vs_actors_actorRecords();
            var i: usize = 0;
            while (i < 17) : (i += 1) {
                const ci: c_int = @intCast(i);
                const other = d[i];
                if (ci != @as(c_int, sp10.index) and other != null and
                    @as(c_int, other.?.modelId) == @as(c_int, sp10.modelId))
                {
                    sp10.dataAddr = psx.conv(u32, ci);
                    break :blk true;
                }
            }
            break :blk false;
        };

        if (!found) {
            const model = psx.get(temp.instance.model).?;
            const bytes: [*]align(4) u8 = @ptrCast(model);
            const bank: *c_int = @ptrCast(@alignCast(bytes + model.akaoOffset));
            c.vs_audio_stopBankSfx(0x180, bank, 0);
            c.vs_main_freeHeap(model);
            c.vs_main_freeHeap(psx.get(temp.ownedSequence));
        }

        if (psx.get(temp.commonSequence) != null) {
            const shared: bool = blk: {
                const d = v.g.vs_actors_actorRecords();
                var i: usize = 0;
                while (i < 17) : (i += 1) {
                    const ci: c_int = @intCast(i);
                    const other = d[i];
                    if (ci != slot and other != null and
                        psx.get(other.?.commonSequence) == psx.get(temp.commonSequence))
                    {
                        break :blk true;
                    }
                }
                break :blk false;
            };
            if (!shared) {
                c.vs_main_freeHeap(psx.get(temp.commonSequence));
            }
        }

        _ = c.vs_content_releaseActorSequence(slot, 0);

        if (slot < 10) {
            _ = c.vs_content_releaseWeaponModel(slot *% 2);
            _ = c.vs_content_releaseWeaponModel((slot *% 2) | 1);
        }

        if (psx.getBits(temp, "holdsTextureSlots") != 0) {
            var emptied = false;
            var i: c_int = 0;
            while (i < @as(c_int, psx.getBits(&temp.instance, "textureSlotCountMinusOne")) +% 1) : (i +%= 1) {
                const at: c_int = @as(c_int, temp.textureSlot) +% i;
                if (c.pc_table_index_ok("vs_render_legacyActorTextureSlots", at, 24, "actor texture slot", @intCast(at), @intCast(i)) == 0) break;
                // ROOD_PC: a release past the slot's last user is a fault (every holder counted it once: parse_shp.zig holdSlots).
                if (psx.at(v.g.vs_render_legacyActorTextureSlots(), at).refCount == 0) image.pc_image_fault("an actor texture slot released with no user", "vs_render_legacyActorTextureSlots");
                psx.at(v.g.vs_render_legacyActorTextureSlots(), at).refCount -%= 1;
                emptied = emptied or psx.at(v.g.vs_render_legacyActorTextureSlots(), at).refCount == 0;
            }
            // ROOD_PC: the texture's image goes when a slot it spans has no user left (another load may take that slot), and page 31
            // of the slot-20 fallback with it: the original retired the page at the first release of any actor on slot 20, while
            // others still drew from it.
            if (emptied) {
                model_images.release(.model, temp.textureSlot, @as(c_int, psx.getBits(&temp.instance, "textureSlotCountMinusOne")) +% 1);
                if (temp.textureSlot == 20) {
                    _ = c.vs_render_retireTexturePages(31, 1, 4);
                }
            }
        }
    }

    // ROOD_PC: a record that drew with an unplaced texture (parse_shp.zig: no slot left) leaves its records, the last freeing it; one
    // record is a slot's user or an unplaced texture's, never both (boot_sdk.c pc_image_unplaced_drop).
    if (image.pc_image_unplaced_drop(slot) != 0 and psx.getBits(temp, "holdsTextureSlots") != 0)
        image.pc_image_fault("an actor record released that held texture slots and drew with an unplaced texture", "vs_actors_actorRecords");
    psx.at(v.g.vs_actors_actorRecords(), slot).* = null;
    return 0;
}
