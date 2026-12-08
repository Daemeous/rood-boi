//! The battle load request shares one field between a loaded model slot and a file buffer.
const std = @import("std");
const v = @import("views_30DB0");

pub const Payload = extern union {
    slot: u64,
    file: [*c]const u8,

    comptime {
        std.debug.assert(@sizeOf(@This()) == @sizeOf(@FieldType(v.vs_battle_objectData, "dataAddr")));
    }
};

pub fn of(request: *const v.vs_battle_objectData) *const Payload {
    return @ptrCast(&request.dataAddr);
}
