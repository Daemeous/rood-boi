//! The ETM texture loader for battle objects: streams the file and uploads its image to VRAM (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const image = common.image;
const assets = @import("assets");
const v = @import("views_30DB0");
const c = @import("c_30DB0");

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
        const data = c.vs_main_allocHeapR(psx.conv(c_uint, fileSize));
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
        if (c.vs_render_retireTexturePages(psx.conv(c_uint, psx.at(v.g.vs_actors_sequenceTexturePagesOneBased(), od.index).*), 1, 4) == 0) {
            return failHolding(-3);
        }
        psx.at(v.g.vs_actors_sequenceTexturePagesOneBased(), od.index).* = 0;
    }

    if (c.vs_render_reserveTexturePages(psx.conv(c_uint, od.asset.textureSlot), 1, 4) == 0) return failHolding(-2);

    psx.at(v.g.vs_actors_sequenceTexturePagesOneBased(), od.index).* = od.asset.textureSlot;

    // ++_etmData; h = *_etmData; ++_etmData;
    v.g._etmData().* = v.g._etmData().*.? + 1;
    const h: c_int = v.g._etmData().*.?[0];
    v.g._etmData().* = v.g._etmData().*.? + 1;

    var rect: v.RECT = .{
        .x = psx.conv(i16, (@as(c_int, od.asset.textureSlot) & 0xF) << 6),
        .y = 256,
        .w = 64,
        .h = psx.conv(i16, h),
    };
    image.upload(&rect, v.g._etmData().*.?, image.texture, "effects.etm");

    v.g._loadEtmState().* = 2;
    return -1;
}
