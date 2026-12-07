//! The MPD polygon group header (_mpdGeometryHeader in 146C.h).
const psx = @import("common").psx;
const c = @import("c_boot_sdk");

pub const Group = extern struct {
    flags: u32,
    position: [3]i32,
    rotationX: i32,
    rotationY: i32,
    rotationZ: i32,
    dataOffset: i32,
    viewMatrix: c.MATRIX,

    comptime {
        if (@sizeOf(Group) != 0x40 or @offsetOf(Group, "rotationX") != 0x10 or
            @offsetOf(Group, "viewMatrix") != 0x20)
            @compileError("MPD polygon group layout changed");
    }
};

/// Swing records identify their group with a signed byte offset into the geometry section.
pub inline fn atOffset(base: *i32, offset: i32) *align(1) Group {
    const bytes: [*]u8 = @ptrCast(base);
    return @ptrCast(psx.at(bytes, offset));
}
