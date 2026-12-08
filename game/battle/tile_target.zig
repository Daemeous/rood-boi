//! The four bytes of a tile target, shared with func_8006EBF8_t_fields.
pub const TileTarget = packed struct(u32) {
    tileX: u8,
    tileLayer: u8,
    tileZ: u8,
    facing: u8,
};

pub inline fn gimmickTile(instance: anytype) *align(1) const TileTarget {
    const Instance = @TypeOf(instance.*);
    comptime {
        if (@offsetOf(Instance, "unk5D") != @offsetOf(Instance, "unk5C") + 1 or
            @offsetOf(Instance, "unk5E") != @offsetOf(Instance, "unk5C") + 2 or
            @offsetOf(Instance, "unk5F") != @offsetOf(Instance, "unk5C") + 3)
            @compileError("shared gimmick tile layout changed");
    }
    return @ptrCast(&instance.unk5C);
}
