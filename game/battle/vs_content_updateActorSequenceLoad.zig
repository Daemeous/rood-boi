//! The sequence loader: stages an object's sequence data from disc, one step per call (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const std = @import("std");
const common = @import("common");
const assets = @import("assets");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_battleFindSharedSequence (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Looks for another loaded actor on the same sequence set and, if found, shares its data address.
fn findSharedSequence(object: *v.vs_battle_objectData) bool {
    const table = v.g.vs_actors_actorRecords();
    const t1: c_int = @as(c_int, psx.at(table, object.index).*.?.modelId);
    var a2: c_int = if (object.index >= 2) 2 else 0;
    while (a2 < 17) : (a2 +%= 1) {
        if (a2 != @as(c_int, object.index)) {
            const temp = table[@intCast(a2)];
            if (temp) |t| {
                if (@as(c_int, t.modelId) == t1) {
                    const matches = (object.modelId == 0 and psx.get(t.commonSequence) != null) or
                        (object.modelId != 0 and @as(c_int, t.sequenceModelId) == @as(c_int, object.modelId));
                    if (matches) {
                        object.dataAddr = psx.conv(u32, a2);
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

/// orig: vs_battleQueueSequenceObject (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Copies an object into the first free object slot; returns the slot or -1 when none is free.
fn queueSequenceObject(objectData: *const v.vs_battle_objectData) c_int {
    const slots = psx.GlobalMany(v.vs_battle_objectData, "vs_battle_objectDataSlots").ptr();
    var slot: c_int = -1;
    var i: usize = 0;
    while (i < 16) : (i += 1) {
        if (slots[i].dataType == 0) {
            slot = @intCast(i);
            break;
        }
    }
    if (slot == -1) return -1;
    slots[@intCast(slot)] = objectData.*;
    return slot;
}

/// The shared "special" load: sequence set from the material and model, falling back to set 2.
/// Returns null to continue, or the failure value. `asset` is the file's id (the executable's offset tables count sectors from
/// 00BT1B00.SEQ), or stays -1 for a file a disc's own data names by sector.
fn loadSpecial(object: *v.vs_battle_objectData, sectors: *c_uint, asset: *c_int) ?c_int {
    const row = psx.at(v.g.vs_content_legacyMaterialModelSequenceSectorCounts(), object.material);
    sectors.* = psx.at(row, object.modelId).*;
    if (sectors.* == 0) {
        sectors.* = psx.at(psx.at(v.g.vs_content_legacyMaterialModelSequenceSectorCounts(), @as(c_int, 2)), @as(c_int, 0)).*;
        object.material = 2;
        object.modelId = 0;
    }
    v.g.vs_content_legacySequenceFileBuffer().* = c.vs_main_allocHeapR(sectors.* << 11);
    object.dataAddr = @intFromPtr(v.g.vs_content_legacySequenceFileBuffer().*);
    if (v.g.vs_content_legacySequenceFileBuffer().* == null) return -2;
    const lba: c_int = @as(c_int, psx.at(psx.at(v.g.vs_content_legacyMaterialModelSequenceDiscOffsets(), object.material), object.modelId).*);
    asset.* = c.vs_main_assetAfter(assets.VS_00BT1B00_SEQ_ASSET, lba);
    return null;
}

/// Chooses the sequence to load for the object's actor kind; null continues to the disc request.
fn startLoad(object: *v.vs_battle_objectData, actor: ?*v.D_800F4538_t, sectors: *c_uint, asset: *c_int) ?c_int {
    switch (object.actorId) {
        0 => {
            const record = actor.?;
            sectors.* = @as(c_uint, psx.at(&record.chainAttackAnimationIds, object.modelId).* >> 11);
            if (sectors.* == 0) return 0;
            v.g.vs_content_legacySequenceFileBuffer().* = c.vs_main_allocHeapR(sectors.* << 11);
            object.dataAddr = @intFromPtr(v.g.vs_content_legacySequenceFileBuffer().*);
            if (v.g.vs_content_legacySequenceFileBuffer().* == null) return -2;
            v.g.vs_content_legacySequenceFileLocation().lba = psx.conv(i32, psx.at(&record.btSeqLbas, object.modelId).*);
            if (object.index == 0) {
                const model = object.modelId;
                if (model != 0) {
                    // The original leaves the unset fields of `queued` uninitialised; they are zero here.
                    var queued = std.mem.zeroes(v.vs_battle_objectData);
                    queued.dataType = 7;
                    queued.index = 0;
                    queued.actorId = 3;
                    queued.material = psx.conv(u8, model);
                    _ = queueSequenceObject(&queued);
                }
            }
        },
        1, 2 => {
            sectors.* = psx.at(v.g.vs_content_legacySequenceSectorCounts(), object.modelId).*;
            if (sectors.* == 0) return -2;
            v.g.vs_content_legacySequenceFileBuffer().* = c.vs_main_allocHeap(sectors.* << 11);
            object.dataAddr = @intFromPtr(v.g.vs_content_legacySequenceFileBuffer().*);
            if (v.g.vs_content_legacySequenceFileBuffer().* == null) return -2;
            const lba: c_int = @as(c_int, psx.at(v.g.vs_content_legacySequenceDiscOffsets(), object.modelId).*);
            asset.* = c.vs_main_assetAfter(assets.VS_E001_ESQ_ASSET, lba);
        },
        3 => {
            sectors.* = psx.at(v.g.vs_content_legacyMaterialSequenceSectorCounts(), object.material).*;
            v.g.vs_content_legacySequenceFileBuffer().* = c.vs_main_allocHeapR(sectors.* << 11);
            object.dataAddr = @intFromPtr(v.g.vs_content_legacySequenceFileBuffer().*);
            if (v.g.vs_content_legacySequenceFileBuffer().* == null) return -2;
            const lba: c_int = @as(c_int, psx.at(v.g.vs_content_legacyMaterialSequenceDiscOffsets(), object.material).*);
            asset.* = c.vs_main_assetAfter(assets.VS_00CCBT1_SEQ_ASSET, lba);
        },
        4 => return loadSpecial(object, sectors, asset),
        5 => {
            if (object.modelId == 0) return 0;
            object.modelId -%= 1;
            if (actor.?.modelId == 2) return loadSpecial(object, sectors, asset);
            // The four leading words of unk6BC precede the special sequence lengths.
            const SpecialSequences = extern struct { prefix: [4]i32, lengths: [8]u16 };
            const seq: *const SpecialSequences = @ptrCast(&actor.?.unk6BC);
            sectors.* = @as(c_uint, psx.at(&seq.lengths, object.modelId).* >> 11);
            if (sectors.* == 0) return -2;
            v.g.vs_content_legacySequenceFileLocation().lba = psx.conv(i32, psx.at(&actor.?.spSeqLbas, object.modelId).*);
            v.g.vs_content_legacySequenceFileBuffer().* = c.vs_main_allocHeapR(sectors.* << 11);
            object.dataAddr = @intFromPtr(v.g.vs_content_legacySequenceFileBuffer().*);
            if (v.g.vs_content_legacySequenceFileBuffer().* == null) return -2;
        },
        // No other actor kind has a case: the original leaves `sectors` uninitialised here;
        // it is zero in this port.
        else => {},
    }
    return null;
}

/// Waits for the queued disc read: -1 while it is still loading, then frees the slot and moves on.
fn waitForLoad() c_int {
    const slot = v.g.vs_content_legacySequenceDiscRequest().*;
    if (c.vs_main_cdSlotLoaded(@ptrCast(slot.?)) == 0) return -1;
    c.vs_main_freeCdQueueSlot(psx.cptr(c.vs_main_CdQueueSlot, slot.?));
    v.g._loadShpState().* = 2;
    return -1;
}

/// Parses the loaded sequence and releases the staging buffer when this load owned it.
fn parseSequence(object: *v.vs_battle_objectData) c_int {
    const result = c._loadSeq(@ptrCast(object));
    if (result == -1) return -1;
    if (v.g.vs_content_legacySequenceBufferOwned().* != 0) {
        v.g.vs_content_legacySequenceBufferOwned().* = 0;
        c.vs_main_freeHeapR(v.g.vs_content_legacySequenceFileBuffer().*);
    }
    v.g._loadShpState().* = 0;
    return result;
}

/// orig: vs_content_updateActorSequenceLoad (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Runs one step of loading an object's sequence data; returns -1 while the disc read is pending.
pub fn vs_content_updateActorSequenceLoad(object_: ?*v.vs_battle_objectData) callconv(.c) c_int {
    const object = object_.?;
    const actor = psx.at(v.g.vs_actors_actorRecords(), object.index).*;
    const state = v.g._loadShpState().*;

    if (state == 1) return waitForLoad();
    if (state == 2) return parseSequence(object);
    if (state == 0) {
        switch (object.actorId) {
            0 => {
                if (object.index != 0 and findSharedSequence(object)) {
                    v.g.vs_content_legacySequenceBufferOwned().* = 0;
                    return parseSequence(object);
                }
                v.g.vs_content_legacySequenceBufferOwned().* = 1;
            },
            1, 2 => {
                v.g.vs_content_legacySequenceBufferOwned().* = 0;
            },
            else => {
                v.g.vs_content_legacySequenceBufferOwned().* = 1;
            },
        }
    }

    var sectors: c_uint = 0;
    var asset: c_int = -1;
    if (startLoad(object, actor, &sectors, &asset)) |result| return result;

    v.g.vs_content_legacySequenceFileLocation().size = psx.conv(i32, sectors << 11);
    v.g._loadShpState().* = 1;
    // the sequence's file: an id when the code's tables name it, else the sector the actor's own data holds
    var dataFile: c.vs_main_DataFile = undefined;
    if (asset < 0) c.vs_main_dataFileOf(psx.cptr(c.vs_main_CdFile, v.g.vs_content_legacySequenceFileLocation()), psx.cptr(c.vs_main_DataFile, &dataFile));
    const slot = if (asset >= 0)
        c.vs_main_allocateAssetSlot(asset, psx.conv(i32, sectors << 11))
    else
        c.vs_main_allocateDataSlot(psx.cptr(c.vs_main_DataFile, &dataFile));
    v.g.vs_content_legacySequenceDiscRequest().* = @ptrCast(slot);
    const file: *const ?[*]u8 = @ptrCast(&object.dataAddr);
    c.vs_main_cdEnqueue(slot, file.*);
    return waitForLoad();
}
