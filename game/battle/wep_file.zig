//! The weapon model file (WEP), decoded. The file is a header, an offsets block, a palette header, the palettes and the
//! texture, then the bone info; its fields are read once, by native_model's pc_nm_wep_layout (the layout below is the whole format) and
//! parseWep works from this record instead of a cursor. The payload (the offsets block with its polygons, the palettes,
//! the texture, the bone info) stays in the file's buffer, raw, where the renderer and LoadImage want it: the record
//! holds offsets relative to the active load request's file. The record lives in the port arena from the first pass
//! to the second. The request owns the payload and supplies its live address whenever a range is read.
//!
//!   +0     4 bytes (not read)
//!   +4     i32 nBones, i32 nQuads (stored into the model slot as the C's two int stores)
//!   +0xC   i32 offsets size N, then N bytes: the model's offsets block (polygons at polygonsOffset)
//!   +0x10+N   5 bytes (not read), u8 texture width in 4-byte units (x2 = texels per row), 1 byte (not read),
//!          u8 palette size (96: double palette, else 48), then the first palette (w*2 bytes, w 32 or 16)
//!          and 7 palettes of (64 or 32)*2 bytes, then the texture (texW * 32 bytes), then the bone info.
const common = @import("common");
const psx = common.psx;
const port_arena = common.port_arena;
const c = @import("c_30DB0");

pub const WepFile = extern struct {
    n_bones: c_int,
    n_quads: c_int,
    /// The offsets block's size in bytes.
    offsets_size: c_int,
    /// Texels per row of the texture (the file's byte times 2).
    tex_width: c_uint,
    /// The file's palette size byte: 96 is a double palette.
    palette_size: u8,
    offsets_start: usize,
    /// The bone info after the texture: 8 bytes per bone.
    bone_info_start: usize,

    pub fn offsets(self: *const WepFile, payload: [*c]const u8) [*]const u8 {
        return @ptrCast(payload + self.offsets_start);
    }

    pub fn boneInfo(self: *const WepFile, payload: [*c]const u8) [*]const u8 {
        return @ptrCast(payload + self.bone_info_start);
    }

    pub fn doublePalette(self: *const WepFile) bool {
        return self.palette_size == 96;
    }
};

/// Reads the file at the supplied buffer into the WEP record of the port arena (replacing the one a load that never finished left):
/// the layout is native_model's (pc_nm_wep_layout, the one decoder rood-studio reads the same files with). Null when the arena is full.
pub fn decode(data: [*c]const u8) ?*WepFile {
    const file = port_arena.put(WepFile, .wep) orelse return null;
    var parts: c.pc_nm_wep_parts = undefined;
    c.pc_nm_wep_layout(data, &parts);
    file.n_bones = parts.n_bones;
    file.n_quads = parts.n_quads;
    file.offsets_size = @intCast(parts.offsets_size);
    file.tex_width = parts.tex_width;
    file.palette_size = @intCast(parts.palette_size);
    file.offsets_start = @intFromPtr(parts.offsets) - @intFromPtr(data);
    file.bone_info_start = @intFromPtr(parts.bone_info) - @intFromPtr(data);
    return file;
}

/// The record the first pass made (the second pass finds it in the arena).
pub fn current() ?*WepFile {
    return port_arena.get(WepFile, .wep);
}

/// Done with it.
pub fn release() void {
    port_arena.clear(WepFile, .wep);
}
