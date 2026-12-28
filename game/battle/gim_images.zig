//! ROOD_PC: a GIM picture's images (pc/src/images.h): its texel words, "gim.<id>" (the pages it loads, 64 words each, 255 rows), and its
//! palette row, "gim.<id>.palette" (a CLUT every 16 colours, or one of 256). The game reserves pages for them (vs_render_reserveTexturePages
//! at the GIM's vramSlot); the host places the images there (the hint, until the draws carry handles), and they are given up where the game
//! retires the pages (vs_render_releaseGimImageSet). The draws name them by handle (so a picture moved off its pages draws the same). The
//! tiles' page numbers count from two pages before the picture's first (vramSlot - 18; the picture starts at vramSlot - 16).
const common = @import("common");
const image = common.image;
const std = @import("std");

pub const page_words: c_int = 64;
pub const rows: c_int = 255;

fn name(buf: *[32]u8, id: c_int, of_palette: bool) [*c]const u8 {
    const text = (if (of_palette) std.fmt.bufPrint(buf[0 .. buf.len - 1], "gim.{d}.palette", .{id}) else std.fmt.bufPrint(buf[0 .. buf.len - 1], "gim.{d}", .{id})) catch unreachable;
    buf[text.len] = 0;
    return buf;
}

/// The place the game reserved for the picture's pages (`slot`: its vramSlot) and its palette row: the hint.
pub fn pageX(slot: c_int) c_int {
    return (slot - 16) * page_words;
}

/// The pages a picture may be moved to (0x19-0x1C: the game's reserved pages below the actors' texture slots, 12-23) when the pages the game
/// reserved for it are still held by a picture it gave up (vs_render_releaseGimImageSet: kept until its last draws have run). `flags`: the
/// game's page reservations (vs_render_legacyTexturePageReservations); a page it has not reserved is free.
const first_spare: c_int = 0x19;
const last_spare: c_int = 0x1C;

/// The places (x, y pairs) of `pages` free pages in a row, `y` the row of the pages to place at, into `out`: their count.
fn sparePlaces(flags: [*c]const u8, pages: c_int, y: c_int, out: *[2 * (last_spare - first_spare + 1)]c_short) c_int {
    var n: c_int = 0;
    var first = first_spare;
    while (first + pages - 1 <= last_spare) : (first += 1) {
        var page = first;
        while (page < first + pages and flags[@intCast(page)] == 0) page += 1;
        if (page < first + pages) continue;
        out[@intCast(2 * n)] = @intCast(pageX(first));
        out[@intCast(2 * n + 1)] = @intCast(y);
        n += 1;
    }
    return n;
}

/// Asks for the picture's images: `pages` pages of texels at `depth` (layer 0's), a palette `colours` wide. A picture of no tiles (BLACK.GIM:
/// its ground colour only) has no pages, so no texels image (0). The same picture given up and loaded again before its last draws keeps its
/// images; another whose place a given-up picture still holds goes to free pages (`flags`: the game's page reservations), its draws by handle.
pub fn place(id: c_int, slot: c_int, pages: c_int, depth: c_int, colours: c_int, flags: [*c]const u8) struct { texels: image.Image, palette: image.Image } {
    var buf: [32]u8 = undefined;
    var spare: [2 * (last_spare - first_spare + 1)]c_short = undefined;
    // ROOD_PC: a model's texture in the picture's pages moves off them first, its slot following (as under a shared image's claim):
    // Game Over's picture lies in page 31, where a slot-20 model's texture may still be
    if (pages > 0) image.pc_image_claim_from_models(name(&buf, id, false), pageX(slot), 256, pages * page_words, rows);
    const texels = if (pages > 0) image.pc_image_alloc_near(name(&buf, id, false), pages * page_words, rows, image.texture, depth, pageX(slot), 256, &spare, sparePlaces(flags, pages, 256, &spare)) else 0;
    const palette_pages = @divTrunc(colours + page_words - 1, page_words);
    return .{
        .texels = texels,
        .palette = image.pc_image_alloc_near(name(&buf, id, true), colours, 1, image.palette, 0, pageX(slot), 511, &spare, sparePlaces(flags, palette_pages, 511, &spare)),
    };
}

/// The picture's texels, looked up by name when a draw first needs them (a draw of a picture of no tiles asks for none).
pub const Texels = struct {
    id: c_int,
    handle: image.Image = 0,

    /// The page word of the tiles' page `page` (counted as the tiles count, from two before the picture's first), its texels read at
    /// `depth`, with blend mode `blend`.
    pub fn pageWord(self: *Texels, page: c_int, depth: c_int, blend: c_int) c_int {
        if (self.handle == 0) {
            var buf: [32]u8 = undefined;
            self.handle = image.pc_image_named(name(&buf, self.id, false));
        }
        var u: c_int = 0;
        var v: c_int = 0;
        return image.pc_image_page_word_as(self.handle, (page - 2) * page_words, 0, depth, blend, &u, &v);
    }
};

pub fn palette(id: c_int) image.Image {
    var buf: [32]u8 = undefined;
    return image.pc_image_named(name(&buf, id, true));
}

/// Gives the picture's images up (freed after the game's retirement frames).
pub fn release(id: c_int) void {
    var buf: [32]u8 = undefined;
    image.pc_image_release_named(name(&buf, id, false)); // (none for a picture of no tiles)
    image.pc_image_release_named(name(&buf, id, true));
}
