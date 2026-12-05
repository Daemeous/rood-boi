//! The room's sky for the Zig ports: which sky the room shows and what drives it, handed to the renderer, which makes the polygons
//! (pc/src/draw_items.c "The sky", sky_native.inc). The game builds no polygon of it. Each is placed in the ordering table where the
//! sky's packets were linked (the table's far slot).
const psx = @import("psx.zig");

const Sphere = *const fn ([*]const c_int, ?*const anyopaque) callconv(.c) c_int;
const Flat = *const fn (c_int, c_int, c_int, c_int, c_int) callconv(.c) c_int;
const Panorama = *const fn (?*const anyopaque, c_int, c_int, c_int, c_int, c_int, c_int) callconv(.c) c_int;

/// The gradient sphere: its five ring colours (0xBBGGRR, zenith to nadir) and the camera's view (a vs_gte_view) whose rotation turns it.
pub fn sphere(colours: [*]const c_int, view: ?*const anyopaque) void {
    _ = psx.weak(Sphere, "vs_battle_skySphereItem").?(colours, view);
}

/// The flat backdrop: texel (`u`, `v`) of texture page `page` through CLUT `clut`, stretched over the view and tinted `rgb` (0xBBGGRR).
pub fn flat(rgb: c_int, page: c_int, clut: c_int, u: c_int, v: c_int) void {
    _ = psx.weak(Flat, "vs_battle_skyFlatItem").?(rgb, page, clut, u, v);
}

/// The scrolling panorama: the layout (width, height, a word, then 24-byte tiles), its page and CLUT, the scroll in pixels and the
/// camera's roll as cosine and sine (4.12).
pub fn panorama(layout: ?*const anyopaque, page: c_int, clut: c_int, scroll_x: c_int, scroll_y: c_int, roll_cos: c_int, roll_sin: c_int) void {
    _ = psx.weak(Panorama, "vs_battle_skyPanoramaItem").?(layout, page, clut, scroll_x, scroll_y, roll_cos, roll_sin);
}
