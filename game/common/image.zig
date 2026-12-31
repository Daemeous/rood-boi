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

/// Images by name (pc/src/images.h): an image asked for by its public name and size gives a handle (0: none); its words are written by
/// handle at places in the image; a draw names it by the page and palette words its handle gives (until draws carry handles).
pub const Image = c_int;
pub extern fn pc_image_create(name: [*c]const u8, w: c_int, h: c_int) Image;
pub extern fn pc_image_named(name: [*c]const u8) Image;
pub extern fn pc_image_write(image: Image, x: c_int, y: c_int, w: c_int, h: c_int, words: ?*const anyopaque) void;
pub extern fn pc_image_page_word(image: Image, blend: c_int) c_ushort;
pub extern fn pc_image_palette_word(image: Image, x: c_int, y: c_int) c_ushort;
pub extern fn pc_image_page_word_as(image: Image, x: c_int, y: c_int, depth: c_int, blend: c_int, u: *c_int, v: *c_int) c_ushort;

/// Images the host places (pc/src/images.h): asked for by name, size, kind and texel size where the game reserved pages (the hint: the
/// place it used, until the draws carry handles), given up where it retires them, freed after its retirement frames.
pub extern fn pc_image_alloc(name: [*c]const u8, w: c_int, h: c_int, kind: c_int, depth: c_int, hint_x: c_int, hint_y: c_int) Image;
pub extern fn pc_image_alloc_near(name: [*c]const u8, w: c_int, h: c_int, kind: c_int, depth: c_int, hint_x: c_int, hint_y: c_int, places: [*c]const c_short, n: c_int) Image;
/// pc_image_alloc_at: exactly at (x, y), what is retiring there written over (a loader whose draws name the place by its word);
/// pc_image_fault: an image fault (fatal in a test run).
pub extern fn pc_image_alloc_at(name: [*c]const u8, w: c_int, h: c_int, kind: c_int, depth: c_int, x: c_int, y: c_int) Image;
pub extern fn pc_image_fault(what: [*c]const u8, name: [*c]const u8) void;
pub extern fn pc_image_release_named(name: [*c]const u8) void;
pub extern fn pc_image_release_at(prefix: [*c]const u8, x: c_int, y: c_int) void;
pub extern fn pc_image_advance_retirements() void;
pub extern fn pc_image_free_placed() void;
pub extern fn pc_image_free(image: Image) void;
/// The model's or weapon's texture image whose place starts at (x, y) (given_up: one that is parked, its texels kept by the host),
/// and the placed image of a name: 0 for none (no fault).
pub extern fn pc_image_model_at(x: c_int, y: c_int, given_up: c_int) Image;
pub extern fn pc_image_parked_move(image: Image, rect: *const anyopaque, x: c_int, y: c_int) c_int;
pub extern fn pc_image_kept_move(image: Image, rect: *const anyopaque, x: c_int, y: c_int) c_int;
pub extern fn pc_image_unplaced_place(name: [*c]const u8, w: c_int, h: c_int, depth: c_int, texels: ?*const anyopaque, record: c_int) Image;
pub extern fn pc_image_unplaced_of(record: c_int) Image;
pub extern fn pc_image_unplaced_add(record: c_int, from: c_int) void;
pub extern fn pc_image_unplaced_drop(record: c_int) c_int;
pub extern fn pc_image_unplaced_move(image: Image, rect: *const anyopaque, x: c_int, y: c_int, ox: c_int, oy: c_int) c_int;
/// The models' and weapons' textures in the rectangle moved off it (a GIM picture's pages, before it is placed there).
pub extern fn pc_image_claim_from_models(name: [*c]const u8, x: c_int, y: c_int, w: c_int, h: c_int) void;
/// The claim of that name given up (its claimer not placed: a load that failed after its claim).
pub extern fn pc_image_unclaim(name: [*c]const u8) void;
pub extern fn pc_image_held(name: [*c]const u8) Image;

/// The whole of a new `w` x `h` image named `name`, written from `words`.
pub fn create(name: [*c]const u8, w: c_int, h: c_int, words: ?*const anyopaque) void {
    pc_image_write(pc_image_create(name, w, h), 0, 0, w, h, words);
}
