//! The object-info record stored in entry 8 of the shared gimmick instance.
const ObjectInfo = extern struct {
    flags: packed struct(u8) {
        objectId: u3,
        isFalling: bool,
        interaction: u2,
        reservedBits: u2,
    },
    subtype: u8,
    material: u8,
    carrier: u8,
    motionFrame: u8,
    reserved: [3]u8,
    reservedWord: i32,
};

pub inline fn objectInfo(instance: anytype) *ObjectInfo {
    const Instance = @TypeOf(instance.*);
    const Slot = @TypeOf(instance.modelData.object.info);
    comptime {
        if (@sizeOf(Slot) != 32 or @offsetOf(Slot, "subtype") != @offsetOf(ObjectInfo, "subtype") or
            @offsetOf(Slot, "material") != @offsetOf(ObjectInfo, "material") or
            @offsetOf(Slot, "carrier") != @offsetOf(ObjectInfo, "carrier") or
            @offsetOf(Slot, "motionFrame") != @offsetOf(ObjectInfo, "motionFrame") or
            @offsetOf(Slot, "unk8") != @offsetOf(ObjectInfo, "reservedWord") or
            @offsetOf(Instance, "modelData") != @offsetOf(Instance, "model") + @sizeOf(?*anyopaque))
            @compileError("gimmick object info must match the shared instance layout");
    }
    return @ptrCast(&instance.modelData.object.info);
}
