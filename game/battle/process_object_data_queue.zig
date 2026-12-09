//! Runs the next queued object-data load, times it, and shifts the queue down
//! (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_battle_processObjectDataQueue (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Runs the first queued object-data load, times it, and removes it from the queue.
pub fn processObjectDataQueue() callconv(.c) c_int {
    const slots = v.g.vs_battle_objectDataSlots();
    const slot = &slots[0];

    v.g.vs_content_assetQueueFrameTicks().* = c.vs_main_elapsedTicks();

    const ret: c_int = switch (slot.dataType) {
        0 => return 0,
        1 => c._loadShp(@ptrCast(slot)),
        3 => c._loadWep(@ptrCast(slot)),
        7 => c.vs_content_updateActorSequenceLoad(@ptrCast(slot)),
        2 => c._parseShp(@ptrCast(slot)),
        4 => c._parseWep(@ptrCast(slot)),
        6 => c.vs_field_createGimmickInstance(@ptrCast(slot)),
        8 => c._loadSeq(@ptrCast(slot)),
        9 => c._loadEtm(@ptrCast(slot)),
        else => return -1,
    };

    const now = c.vs_main_elapsedTicks();
    v.g.vs_content_assetQueueFrameTicks().* = now -% v.g.vs_content_assetQueueFrameTicks().*;

    if (v.g._loadShpState().* == 2) {
        if (v.g.vs_content_assetQueuePeakTicks().* < v.g.vs_content_assetQueueFrameTicks().*) {
            v.g.vs_content_assetQueuePeakTicks().* = v.g.vs_content_assetQueueFrameTicks().*;
            v.g.vs_content_lastAssetRequestType().* = psx.conv(i32, slot.dataType);
            v.g.vs_content_lastLoadPhaseSnapshot().* = psx.conv(i32, v.g._loadShpState().*);
        }
    }

    if (ret == -1) return 1;

    var i: usize = 1;
    while (i < 15) : (i +%= 1) {
        c.vs_main_memcpy(&slots[i - 1], &slots[i], @sizeOf(v.vs_battle_objectData));
    }
    slots[i - 1].dataType = 0;

    return if (ret < 0) -1 else 1;
}
