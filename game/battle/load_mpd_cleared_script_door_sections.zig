//! The room's MPD cleared, script and door sections (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const psx = @import("common").psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: _loadMpdClearedScriptDoorSections (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Clears flag 0xA9 (and the room flags 32..63 on a fresh start), copies the cleared and door
/// sections into heap blocks and the entry script (compiled from its document; refused, none starts) into
/// vs_event_scriptBuffer; returns 1 (copying no script, and leaving none to start) when vs_event_roomChangeState was 1,
/// which it moves to 2.
pub fn loadMpdClearedScriptDoorSections(cleared_section: ?*anyopaque, cleared_section_len: u16, _: ?*anyopaque,
    script_section_len: u16, door_section: ?*anyopaque, door_section_len: u16, start_state: c_int) callconv(.c) c_int {
    c.vs_battle_setStateFlag(0xA9, 0);
    psx.Global(c_int, "vs_actors_lostRoomActors").ptr().* = 0; // ROOD_PC: none of this room's lost yet (script_actors.zig)
    psx.Global(c_int, "vs_actors_lostRoomTold").ptr().* = 0;
    if (start_state == 0) {
        var i: i16 = 32;
        while (i < 64) : (i += 1) c.vs_battle_setStateFlag(i, 0); // i < 64: no overflow
    }
    if (cleared_section_len != 0) {
        v.g._mpdClearedSection().* = @import("common").heap.bytes(c, "mpd_section", cleared_section_len);
        _ = c.memcpy(v.g._mpdClearedSection().*, cleared_section, psx.conv(usize, cleared_section_len));
    } else {
        v.g._mpdClearedSection().* = null;
    }
    if (door_section_len != 0) {
        v.g._mpdRoomDoorSection().* = @import("common").heap.bytes(c, "mpd_section", door_section_len);
        _ = c.memcpy(v.g._mpdRoomDoorSection().*, door_section, psx.conv(usize, door_section_len));
    } else {
        v.g._mpdRoomDoorSection().* = null;
    }
    c.pc_event_door_section(door_section_len); // a door script's place must lie inside it (pc/src/event_scripts.h)
    if (v.g.vs_event_roomChangeState().* == 1) {
        v.g.vs_event_roomChangeState().* = 2;
        // ROOD_PC: this room's entry script is not installed here, so no earlier room's may start in its place.
        v.g._mpdScriptSection().* = 0;
        return 1;
    }
    if (v.g.vs_event_roomChangeState().* == 3) {
        v.g.vs_event_playbackPhase().* = 0;
        v.g.vs_event_roomChangeState().* = 0;
        v.g.vs_event_isStartConfirmed().* = 0;
    }
    v.g._mpdScriptSection().* = @intFromBool(script_section_len != 0);
    if (v.g._mpdScriptSection().* != 0) {
        // The room's entry script, compiled from its document (pc/src/event_scripts.h); refused, it does not start.
        if (c.pc_event_install(1, 0, @ptrCast(v.g.vs_event_scriptBuffer().*), 0x1800) == 0) v.g._mpdScriptSection().* = 0;
    }
    return 0;
}
