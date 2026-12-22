//! Uploads into the texture space, each named where the game makes it (the image table, T5: pc/src/image_table.h,
//! pc/docs/plans/2026-12-22-t5-texture-space.md). `name` is "subsystem.what".

/// What the upload is (pc/src/upload_mode.h pc_image_kind).
pub const texture: c_int = 1;
pub const palette: c_int = 2;
pub const picture: c_int = 3;

extern fn pc_surface_upload(rect: *const anyopaque, pixels: ?*const anyopaque, role: c_int, kind: c_int, name: [*c]const u8) void;

/// The upload of `pixels` into the rectangle `rect` (a RECT), as a `kind` named `name`.
pub fn upload(rect: *const anyopaque, pixels: ?*const anyopaque, kind: c_int, name: [*c]const u8) void {
    pc_surface_upload(rect, pixels, 0, kind, name);
}
