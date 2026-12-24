//! Collects the room's door sections that match a door key (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const nextRandom15 = @import("common").nextRandom15;
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_transitionDoorsAtTile (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Fills vs_field_matchingDoorRecords with the room's door sections matching arg0/arg1/arg2 and returns it, or null when the room has no door section.
pub fn vs_field_transitionDoorsAtTile(arg0: c_int, arg1: c_int, arg2: c_int) callconv(.c) ?*v.vs_field_DoorMatchList {
    const room = v.g.vs_battle_roomData();
    const first = psx.get(room.doorSection) orelse return null;

    const out = v.g.vs_field_matchingDoorRecords();
    // ROOD_PC: the whole list, not only the count: a slot past it would keep a door section of a room since freed.
    c.vs_main_bzero(@ptrCast(out), @sizeOf(v.vs_field_DoorMatchList));
    const temp_s1: c_int = psx.conv(c_int, room.header.doorSectionLen / 12);

    v.g.vs_main_stateFlags().opaqueAc[7] = psx.conv(u8, nextRandom15());

    var i: c_int = 0;
    while (i < temp_s1) : (i +%= 1) {
        const section = psx.at(first, i);
        const key = &section.tileLocation;
        if ((arg2 >= 2 and @as(c_int, psx.getBits(key, "floorLayer")) == arg2) or
            (@as(c_int, psx.getBits(key, "tileX")) == arg0 and
                @as(c_int, psx.getBits(key, "tileZ")) == arg1 and
                @as(c_int, psx.getBits(key, "floorLayer")) == arg2))
        {
            // values[count++]: the index is the count before the increment.
            const index = out.count;
            out.count +%= 1;
            psx.put(psx.at(&out.values, index), section);
        }
    }
    return out;
}
