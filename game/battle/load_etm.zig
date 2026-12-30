//! The ETM texture loader for battle objects: streams the file and uploads its image to VRAM (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
//! ROOD_PC: the ETM's texels are an image the host places (pc/src/images.h, T5 A7): "etm.<file>.<page>", 64 words by the file's rows,
//! exactly at the page the game reserves for it (the scripts' 0x1A-0x1D, row 256: vs_event_scriptLoadObjectModel), given up where the game
//! retires the page (here, for the object's last page, and vs_content_releaseSequenceEffectTexture), freed after its retirement frames.
//! It lives as long as the game's reservation of the page: a shared sequence's load forgets the bank's page (load_seq.zig) without
//! retiring it, and the page and its texels stay, as in the original, until the room's pages are freed (named by its page: one per page).
//! The actors' texture moves copy their frames from that page (vs_actors_textureFrameMove, vs_actors_textureOverlayMove): it is named by
//! its page, so the image must be there. A model's texture in the page moves off it first, as under an effect's claim (the pages are lent
//! pages, where a shared image's claim may have moved an enemy's texture); on the PS1 the reservation failed there and the load with it.
const common = @import("common");
const psx = common.psx;
const image = common.image;
const assets = @import("assets");
const v = @import("views_30DB0");
const c = @import("c_30DB0");
const std = @import("std");

pub const prefix = "etm.";
const page_words: c_int = 64;

/// The ETM image's place: page `page`'s first word, row 256 (the original's rectangle).
pub fn pageX(page: c_int) c_int {
    return (page & 0xF) << 6;
}

fn imageName(buf: *[40]u8, file: c_int, page: c_int) [*c]const u8 {
    const text = std.fmt.bufPrint(buf[0 .. buf.len - 1], prefix ++ "{d}.{d}", .{ file, page }) catch unreachable;
    buf[text.len] = 0;
    return buf;
}

/// The ETM image at page `page`, given up with the page (freed after the game's retirement frames).
pub fn release(page: c_int) void {
    image.pc_image_release_at(prefix, pageX(page), 256);
}

/// A failed load leaves nothing held and the loader idle, so the next request starts afresh (the queue drops a failed request;
/// a loader left at 1 would take the dropped load's freed read for its own).
fn fail(code: c_int) c_int {
    v.g._loadEtmState().* = 0;
    return code;
}

/// A load that fails once its buffer is allocated (its read already freed) frees the buffer too.
fn failHolding(code: c_int) c_int {
    c.vs_main_freeHeapR(@ptrCast(v.g._etmData().*));
    v.g._etmData().* = null;
    return fail(code);
}

/// orig: _loadEtm (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Steps the ETM texture load of object `objdata`: -1 while it takes another step (the read's, as the original's poll), -2/-3 on failure, 0 when done.
pub fn loadEtm(objdata: ?*v.vs_battle_objectData) callconv(.c) c_int {
    const state = v.g._loadEtmState().*;

    // case 2: free the buffer and finish.
    if (state == 2) {
        c.vs_main_freeHeapR(@ptrCast(v.g._etmData().*.? - 2));
        v.g._loadEtmState().* = 0;
        return 0;
    }

    // default: start the load, then fall through to case 1.
    if (state != 1) {
        v.g._loadEtmState().* = 1;
        const od = objdata.?;
        const sectorSize: c_int = @as(c_int, psx.at(v.g._etmFileSectorSizes(), od.modelId).*);
        if (sectorSize == 0) return fail(-2);

        // sectorSize is at most 255 here: the shift cannot overflow.
        const fileSize: c_int = sectorSize << 11;
        const data = common.heap.bytesR(c, "etm_file", psx.conv(c_uint, fileSize));
        v.g._etmData().* = @ptrCast(@alignCast(data));
        if (v.g._etmData().* == null) return fail(-2);

        v.g._etmFile().asset = c.vs_main_assetAfter(assets.VS_E001_ETM_ASSET, @as(c_int, psx.at(v.g._etmLbaOffsets(), od.modelId).*));
        v.g._etmFile().size = fileSize;
        const slot = c.vs_main_allocateAssetFileSlot(psx.cptr(c.vs_main_AssetFile, v.g._etmFile()));
        v.g._etmFileCdSlot().* = slot;
        c.vs_main_cdEnqueue(slot, data);
    }

    // case 1: the file is in (a read is in when it is queued): upload its image.
    const od = objdata.?;
    c.vs_main_freeCdQueueSlot(v.g._etmFileCdSlot().*);

    if (psx.at(v.g.vs_actors_sequenceTexturePagesOneBased(), od.index).* != 0) {
        const last: c_int = psx.at(v.g.vs_actors_sequenceTexturePagesOneBased(), od.index).*;
        if (c.vs_render_retireTexturePages(psx.conv(c_uint, last), 1, 4) == 0) {
            return failHolding(-3);
        }
        release(last); // ROOD_PC: its image given up with the page
        psx.at(v.g.vs_actors_sequenceTexturePagesOneBased(), od.index).* = 0;
    }

    // (the file's rows: its second halfword)
    const h: c_int = v.g._etmData().*.?[1];
    const page: c_int = od.asset.textureSlot;
    var buf: [40]u8 = undefined;
    const text = imageName(&buf, od.modelId, page);
    // ROOD_PC: a model's texture in the page moves off it first, and gives a lent page back (as an effect's claim: effect_images.zig)
    image.pc_image_claim_from_models(text, pageX(page), 256, page_words, h);
    if (c.vs_render_reserveTexturePages(psx.conv(c_uint, page), 1, 4) == 0) {
        image.pc_image_unclaim(text);
        return failHolding(-2);
    }

    psx.at(v.g.vs_actors_sequenceTexturePagesOneBased(), od.index).* = od.asset.textureSlot;

    // ++_etmData; h = *_etmData; ++_etmData;
    v.g._etmData().* = v.g._etmData().*.? + 2;

    // ROOD_PC: the image at the page the game reserved (the texture moves name the page: anywhere else they would copy another picture)
    const placed = image.pc_image_alloc_at(text, page_words, h, image.texture, 0, pageX(page), 256);
    if (placed != 0) image.pc_image_write(placed, 0, 0, page_words, h, v.g._etmData().*.?);

    v.g._loadEtmState().* = 2;
    return -1;
}
