//! ROOD_PC: the effects' package textures are images the host places (pc/src/images.h, T5 A7-4): "effect.<effect>.<n>" for the effect's
//! texture file E<effect>_<n>.FBT, a page of 64 x 256 words where the game reserves it (vs_effects_updateEffectTextureLoading: page 24 +
//! the file's slot: the hint), given up where the game retires the page (vs_effects_releaseEffectPackageResources), freed after its
//! retirement frames. The effects' draws keep their page words, from data. A model's texture in the page moves off it first, as under a
//! shared image's claim: the pages are 25-31 (most effects take 25-27, effect 128 28-30, effect 272 28-31), the lent pages 25-30 where a
//! shared image's claim may have moved an enemy's texture, and page 31, slot 20's. Slot 0 (E000_0) is
//! page 24, where the interface's effect.system_sprites lies: its texels are written into that image, as the original wrote over it.
//! The image goes exactly at the page (pc_image_alloc_at: an image still retiring there, the last effect's, is written over, as the
//! original's load wrote over the page it had given up), and is checked to be there: the draws name that page and no other.
const common = @import("common");
const image = common.image;
const std = @import("std");

extern fn pc_asset_path(id: c_int) [*c]const u8;

pub const page_words: c_int = 64;
pub const rows: c_int = 256;
const prefix = "effect.";
const system_page: c_int = 24;

fn pageX(page: c_int) c_int {
    return (page & 15) * page_words;
}
fn pageY(page: c_int) c_int {
    return (page >> 4) * rows;
}

/// "effect.<effect>.<n>" from the file's name ("EFFECT/E128_5.FBT"); "effect.asset.<id>" for a file not named so.
fn name(buf: *[40]u8, asset: c_int) [*c]const u8 {
    const text = parsed: {
        const path = pc_asset_path(asset);
        if (path != null) {
            const whole = std.mem.span(path);
            const base = whole[if (std.mem.lastIndexOfScalar(u8, whole, '/')) |i| i + 1 else 0..];
            const under = std.mem.indexOfScalar(u8, base, '_');
            const dot = std.mem.indexOfScalar(u8, base, '.');
            if (base.len > 1 and base[0] == 'E' and under != null and dot != null and under.? < dot.?) {
                const effect = std.fmt.parseInt(u16, base[1..under.?], 10) catch null;
                const n = std.fmt.parseInt(u16, base[under.? + 1 .. dot.?], 10) catch null;
                if (effect != null and n != null)
                    break :parsed std.fmt.bufPrint(buf[0 .. buf.len - 1], prefix ++ "{d}.{d}", .{ effect.?, n.? }) catch unreachable;
            }
        }
        break :parsed std.fmt.bufPrint(buf[0 .. buf.len - 1], prefix ++ "asset.{d}", .{asset}) catch unreachable;
    };
    buf[text.len] = 0;
    return buf;
}

/// The models' textures lent page `page` moved off it (each gives its lent page back: model_images.zig), before the game reserves it.
pub fn claim(asset: c_int, page: c_int) void {
    if (page == system_page) return;
    var buf: [40]u8 = undefined;
    image.pc_image_claim_from_models(name(&buf, asset), pageX(page), pageY(page), page_words, rows);
}

/// The texture file `asset`'s texels (a page's words) into its image at page `page`.
pub fn place(asset: c_int, page: c_int, texels: ?*const anyopaque) void {
    const x = pageX(page);
    const y = pageY(page);
    if (page == system_page) {
        image.pc_image_write(image.pc_image_named("effect.system_sprites"), 0, 0, page_words, rows, texels);
        return;
    }
    var buf: [40]u8 = undefined;
    const text = name(&buf, asset);
    // (the texel size is the draws' own, from data: an effect draws one page at 4 or 8 bits)
    const placed = image.pc_image_alloc_at(text, page_words, rows, image.texture, 0, x, y);
    // The draws name the page by its word, from data: an image anywhere else would draw another picture. So the page its handle gives
    // must be that one, its first word at the page's start, or the effect is not drawn as made: a fault (fatal in a test run).
    var u: c_int = -1;
    var v: c_int = -1;
    if (placed == 0 or image.pc_image_page_word_as(placed, 0, 0, 0, 0, &u, &v) & 0x1F != page & 0x1F or u != 0 or v != 0) {
        image.pc_image_fault("an effect's texture is not at the page its draws name", text);
        return;
    }
    image.pc_image_write(placed, 0, 0, page_words, rows, texels);
}

/// The effect's image at page `page`, given up (none for page 24: the interface's).
pub fn release(page: c_int) void {
    if (page != system_page) image.pc_image_release_at(prefix, pageX(page), pageY(page));
}
