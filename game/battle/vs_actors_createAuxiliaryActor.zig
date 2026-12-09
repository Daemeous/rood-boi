//! Creates an actor in a free slot (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const std = @import("std");
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// Queue an auxiliary actor in the requested slot (0xFF selects the first free slot from 2 through 15).
pub fn queue(slot: c_int, actorId: c_int, flags: ?*v.vs_battle_objectData_flags, material: c_int) ?*v.vs_battle_actor {
    var index = slot;
    // The C's local leaves dataAddr uninitialised, and vs_battle_populateDataSlot copies all of it into the
    // slot: those bytes are 0 here (PORTING.md §11.4).
    var request = std.mem.zeroes(v.vs_battle_objectData);
    const actors = v.g.vs_battle_actors();
    if (index == 0xFF) {
        var i: c_int = 2;
        while (i < 16) : (i += 1) { // i < 16
            if (actors[@intCast(i)] == null) {
                index = i;
                break;
            }
        }
        if (i >= 16) {
            c.vs_main_nop10(0x86, 0);
            return null;
        }
    }
    // the slot is not bounded by the C
    if (psx.at(actors, index).* == null) {
        const block: *v.vs_battle_actor_dat2 = @ptrCast(@alignCast(c.vs_main_allocHeap(@sizeOf(v.vs_battle_actor_dat2))));
        c.vs_main_bzero(block, @sizeOf(v.vs_battle_actor_dat2_actorAndStats));
        const actor = &block.actorAndStats.record;
        psx.put(&actor.stats, &block.actorAndStats.stats);
        psx.put(&actor.model, &block.model);
        actor.modelId = 0xFE;
        actor.allegiance = 0x10;
        actor.allocationKind = 0;
        actor.id = index;
        psx.put(&actor.next, null);
        actor.retainAfterDefeat = 0;
        request.dataType = 6;
        request.index = psx.conv(i8, index);
        request.placement = flags.?.*;
        psx.setBits(&request.placement, "unk0_8", psx.getBits(&request.placement, "unk0_8") & 1);
        var high = actorId;
        psx.put(&request.destination, @as(?*anyopaque, psx.get(actor.model)));
        request.actorId = psx.conv(u8, actorId);
        if (actorId < 0) {
            high = actorId +% 0xFF;
        }
        request.unk11 = psx.conv(u8, high >> 8);
        request.material = psx.conv(u8, material);
        request.variant = psx.getBits(flags.?, "unk0_8") >> 4;
        _ = c.vs_battle_populateDataSlot(@ptrCast(&request));
        return actor;
    }
    return null;
}

pub fn complete(actor: *v.vs_battle_actor, actorId: c_int) void {
    const index = actor.id;
    psx.at(v.g.vs_battle_actors(), index).* = actor;
    c.vs_actors_buildPlaceholderActorStats(index, actorId);
    _ = c.vs_battle_aiCreateActorAiState(@ptrCast(actor), -1);
    c.vs_actors_setActorDisplayFlags(index, 0x1846);
}

/// orig: vs_actors_createAuxiliaryActor (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Slot 0xFF takes the first free of 2..15 (none: vs_main_nop10(0x86) and null). An empty slot gets a cleared heap
/// actor (its stats and model block inside it, unk18 0xFE, allegiance 0x10), a model request (object data type 6,
/// the flags with unk0_8 cut to its low bit, variant from its high nibble, actorId and its high byte, the
/// material), waits for the object data queue, then is set up (vs_actors_buildPlaceholderActorStats, vs_battle_aiCreateActorAiState, vs_actors_setActorDisplayFlags).
/// Returns the new actor, or null for a slot already in use.
pub fn vs_actors_createAuxiliaryActor(slot: c_int, actorId: c_int, flags: ?*v.vs_battle_objectData_flags, material: c_int, _: c_int) callconv(.c) ?*v.vs_battle_actor {
    const actor = queue(slot, actorId, flags, material) orelse return null;
    while (c.vs_battle_getEmptyObjectDataSlot() != 0) {
        _ = c.vs_battle_processObjectDataQueue();
        _ = c.vs_main_gametimeUpdate(0);
    }
    complete(actor, actorId);
    return actor;
}
