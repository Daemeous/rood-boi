//! Battle teardown: clears the two frame buffers' order tables and transitions,
//! then frees the zone's enemy list and the battle's heap blocks (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

fn transitionTable(frame: c_int) [*]u32 {
    return @ptrCast(@alignCast(psx.at(v.g.vs_render_legacyOrderingTables(), frame).*.?));
}

pub fn prepareFade() void {
    const slots = transitionTable(v.g.vs_main_frameBuf().*) + 4;
    psx.put(&v.g.vs_scratch().depthOt, slots);
    c.pc_frame_table_clear(slots, 0x800, 1);
    _ = c.vs_field_emptyRoomUnloadHook();
    c._drawScreenTransition(slots);
}

pub fn fadeOrderingTable() [*c]u32 {
    return transitionTable(1 - v.g.vs_main_frameBuf().*) + 0x803;
}

/// orig: vs_field_unloadCurrentRoom (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Release the room after the transition has covered both frame buffers.
pub fn vs_field_unloadCurrentRoom() callconv(.c) void {
    c.vs_event_freeRoomEventSections();
    c._setRoomSeen();
    _ = c.vs_field_releaseOwnedRoomSections(0);

    if (psx.get(v.g._zoneContext().mpdEnemies)) |mpd| {
        c.vs_main_freeHeap(mpd);
    }

    if (v.g.vs_field_auxiliaryActor().*) |actor| {
        c.vs_battle_aiFreeActorAiState(@ptrCast(actor));
    }
    c.vs_field_removeRoomActors();
    c.vs_battle_aiFreeRoomAiState();
    c.vs_battle_setActorMarker(0, 0);
    c.vs_actors_resetAllActorMovement();
    c.vs_items_clearRoomLootList();
    c.vs_main_freeHeap(v.g.vs_render_legacyPrimitiveBuffers()[1]);
    c.vs_main_freeHeap(v.g.vs_render_legacyPrimitiveBuffers()[0]);
}
