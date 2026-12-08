//! The shared particle texture animation cursor and frame record.
pub inline fn view(state: anytype) *TextureAnimation(@TypeOf(state.*)) {
    return @ptrCast(state);
}

fn TextureAnimation(comptime Shared: type) type {
    return extern struct {
        reserved0: i32,
        reserved4: i16,
        frameTimer: u8,
        reserved7: u8,
        frameOffsetX: i16,
        frameOffsetY: i16,
        reservedC: i16,
        cursor: u16,
        reserved10: i32,
        rotation: i16,
        textureIndex: u8,
        reserved17: u8,
        program: ?*u8,
        textureInfo: @FieldType(Shared, "unk1C"),

        comptime {
            if (@sizeOf(@This()) != @sizeOf(Shared) or @alignOf(@This()) != @alignOf(Shared) or
                @offsetOf(@This(), "frameTimer") != @offsetOf(Shared, "unk6") or
                @offsetOf(@This(), "cursor") != @offsetOf(Shared, "unkE") or
                @offsetOf(@This(), "program") != @offsetOf(Shared, "unk18") or
                @offsetOf(@This(), "textureInfo") != @offsetOf(Shared, "unk1C"))
                @compileError("texture animation must match the shared layout");
        }
    };
}
