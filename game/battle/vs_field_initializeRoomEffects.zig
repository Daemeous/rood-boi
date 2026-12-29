//! Room data's texture-effect and section D records: fills the entry table at vs_field_roomEffectInstances (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const psx = @import("common").psx;
const v = @import("views_2842C");
const c = @import("c_2842C");

const RoomEffectInstance = v.vs_field_RoomEffectInstance;

/// The slots' links, and the objects a running script's slot holds (vs_field_createRoomEffectObjects: from slot 64, the
/// heap array its currentData points at while it is not originalData, kindOrObjectCount entries with links into the room).
export const pc_snapshot_room_effect_layout: extern struct {
    count: usize,
    bytes: usize,
    script_links: [2]usize,
    first_script: usize,
    object_count: usize,
    object_bytes: usize,
    object_links: [2]usize,
} = .{
    .count = @typeInfo(@TypeOf(v.g.vs_field_roomEffectInstances().*)).array.len,
    .bytes = @sizeOf(RoomEffectInstance),
    .script_links = .{
        @offsetOf(RoomEffectInstance, "currentData"),
        @offsetOf(RoomEffectInstance, "originalData"),
    },
    .first_script = 64,
    .object_count = @offsetOf(RoomEffectInstance, "kindOrObjectCount"),
    .object_bytes = @sizeOf(v.func_80092F74_t),
    .object_links = .{
        @offsetOf(v.func_80092F74_t, "sceneEntry"),
        @offsetOf(v.func_80092F74_t, "scriptCursor"),
    },
};

const RoomEffectCommandHeader = extern struct {
    size: i16,
    opcode: i16,
};

fn sectionDRecordSize(cursor: [*]u8) c_int {
    const command: *align(1) const RoomEffectCommandHeader = @ptrCast(cursor);
    return if (command.opcode == 11) @sizeOf(RoomEffectCommandHeader) else command.size;
}

/// orig: vs_field_initializeRoomEffects (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Walks the room's texture-effect and section D records, filling the entry table and calling each active entry's setup.
pub fn vs_field_initializeRoomEffects() callconv(.c) void {
    comptime {
        _ = &pc_snapshot_room_effect_layout;
    }
    const sizes = [7]c_int{ 24, 20, 32, 0, 0, 0, 36 };
    const room = v.g.vs_battle_roomData();

    v.g.vs_field_roomEffectSoundId().* = -1;
    v.g.vs_field_isRoomEffectSoundRestored().* = 0;
    v.g.vs_field_textureEffectCount().* = 0;
    if (psx.conv(c_int, room.header.textureEffectsSectionLen) > 0) {
        var data: [*]u8 = @ptrCast(room.textureEffectsSection.?);
        const total: c_int = psx.conv(c_int, room.header.textureEffectsSectionLen);
        var consumed: c_int = 0;
        var index: c_int = 0;
        while (consumed < total) {
            const rec: *align(1) v.vs_field_SwingEffectRecord = @ptrCast(data);
            if (rec.kind < 7 and sizes[rec.kind] != 0) {
                const entry = psx.at(v.g.vs_field_roomEffectInstances(), index);
                psx.put(&entry.currentData, rec);
                entry.isActive = @intFromBool(rec.startsInactive == 0);
                entry.isUpdateEnabled = 1;
                entry.reserved03 = 0;
                entry.kindOrObjectCount = rec.kind;
                rec.needsReset = 1;
                const step: c_int = sizes[rec.kind];
                consumed +%= step;
                data = @ptrCast(psx.at(data, step));
                index +%= 1;
            } else {
                consumed = total;
            }
        }
        v.g.vs_field_textureEffectCount().* = psx.conv(u8, index);
    }

    v.g.vs_field_roomEffectScriptCount().* = 0;
    if (psx.conv(c_int, room.header.sectionDLen) > 0) {
        var data: [*]u8 = @ptrCast(room.sectionD.?);
        const total: c_int = psx.conv(c_int, room.header.sectionDLen);
        var offset: c_int = 0;
        var count: c_int = 64;
        while (offset < total) {
            const entry = psx.at(v.g.vs_field_roomEffectInstances(), count);
            const rec: *align(1) v.func_80092548_t = @ptrCast(data);
            entry.isActive = rec.active;
            entry.kindOrObjectCount = rec.count;
            entry.isUpdateEnabled = 1;
            entry.reserved03 = 0;
            const scriptRecord: *align(1) v.vs_field_SwingEffectRecord = @ptrCast(rec);
            psx.put(&entry.currentData, scriptRecord);
            psx.put(&entry.originalData, scriptRecord);
            if (entry.isActive != 0) {
                c.vs_field_createRoomEffectObjects(psx.cptr(c.vs_field_RoomEffectInstance, entry));
            }

            var size: c_int = @as(c_int, entry.kindOrObjectCount) +% 4;
            if ((entry.kindOrObjectCount & 3) != 0) {
                const alignedSize: c_int = @as(c_int, entry.kindOrObjectCount) +% 8;
                size = alignedSize -% (@as(c_int, entry.kindOrObjectCount) & 3);
            }
            data = @ptrCast(psx.at(data, size));
            offset +%= size;

            size = sectionDRecordSize(data);
            while (size != 0) {
                data = @ptrCast(psx.at(data, size));
                offset +%= size;
                size = sectionDRecordSize(data);
            }
            offset +%= @sizeOf(RoomEffectCommandHeader);
            data += @sizeOf(RoomEffectCommandHeader);
            v.g.vs_field_roomEffectScriptCount().* +%= 1;
            count +%= 1;
        }
    }
}
