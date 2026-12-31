//! ROOD_PC: the models' and weapons' textures are images the host places (pc/src/images.h, T5 A7-3): "model.<SHP id>.texture" and
//! "weapon.<WEP id>.texture" (a second load of an id the game does not share: "<what>.<id>.<n>.texture"), at their texture slot's place
//! (native_model's slot tables: the hint), written by handle, and freed when the game's count of the slot's users reaches 0. The texels
//! come from native_model's decoders (pc_nm_shp_load_texture, pc_nm_wep_load_texture). A slot's image is found where its slot record's page
//! word says: when a shared image claims the place (boot_sdk.c pc_image_move_tenants: the help's and the card screens' sheets over page
//! 31), the image moves to a lent page and the page words of the slots it spans follow it (pc_model_image_moved), the lent page reserved
//! while it is there; with no lent page free the host parks its texels until the place is clear (pc_model_image_parked,
//! pc_model_image_may_return), the slot's page word unchanged; the slot's last user puts its own page back. The texture moves of the actors' texture maps
//! (vs_actors_textureFrameMove, vs_actors_textureOverlayMove, vs_actors_stepTextureScrolling) and a script's patch copy into the image where
//! it lies (origin), or into its kept texels while it is parked (move).
const common = @import("common");
const image = common.image;
const std = @import("std");
const c = @import("c_30DB0");
const v = @import("views_30DB0");
const pages = @import("views_146C"); // (the page reservations)
const psx = common.psx;

pub const What = enum { model, weapon };

fn name(buf: *[40]u8, what: What, id: c_int, instance: c_int) [*c]const u8 {
    const text = (if (instance == 0)
        std.fmt.bufPrint(buf[0 .. buf.len - 1], "{s}.{d}.texture", .{ @tagName(what), id })
    else
        std.fmt.bufPrint(buf[0 .. buf.len - 1], "{s}.{d}.{d}.texture", .{ @tagName(what), id, instance })) catch unreachable;
    buf[text.len] = 0;
    return buf;
}

/// The decoded texture (`texture`: its slot's place and size, `texels` from the decoder, freed here) into a new image at the slot's place,
/// `depth` its texel size (0 4-bit, 1 8-bit). false when it could not be placed.
pub fn place(what: What, id: c_int, depth: c_int, texture: *const c.pc_nm_texture, texels: ?*anyopaque) bool {
    defer c.pc_nm_texels_free(texels);
    if (texels == null) return false;
    var buf: [40]u8 = undefined;
    var instance: c_int = 0;
    var text = name(&buf, what, id, instance);
    while (image.pc_image_held(text) != 0) {
        instance += 1;
        text = name(&buf, what, id, instance);
    }
    const handle = image.pc_image_alloc(text, texture.words, texture.rows, image.texture, depth, texture.place.x, texture.place.y);
    if (handle == 0) return false;
    image.pc_image_write(handle, 0, 0, texture.words, texture.rows, texels);
    return true;
}

/// A model's texture with no texture slot left (parse_shp.zig): the decoded texels (`texture`'s size, `texels` freed here) into an image
/// born parked that actor record `record` draws with (boot_sdk.c pc_image_unplaced_place: no place in the space, drawn through its twin,
/// its texels kept with the image table). false when there is no room for it (a fault, named).
pub fn placeUnplaced(id: c_int, depth: c_int, texture: *const c.pc_nm_texture, texels: ?*anyopaque, record: c_int) bool {
    defer c.pc_nm_texels_free(texels);
    if (texels == null) return false;
    var buf: [40]u8 = undefined;
    var instance: c_int = 0;
    var text = name(&buf, .model, id, instance);
    while (image.pc_image_held(text) != 0) {
        instance += 1;
        text = name(&buf, .model, id, instance);
    }
    return image.pc_image_unplaced_place(text, texture.words, texture.rows, depth, texels, record) != 0;
}

/// A slot's place in the native slot tables (its page and where it lies in the page). null outside the kind's table.
fn slotPlace(what: What, slot: c_int) ?c.pc_nm_texture_slot {
    var place_: c.pc_nm_texture_slot = undefined;
    const ok = if (what == .weapon) c.pc_nm_weapon_texture_slot(slot, &place_) else c.pc_nm_actor_texture_slot(slot, &place_);
    return if (ok == 0) null else place_;
}

/// The slot record's page word and count of users.
fn pageWordOf(what: What, slot: c_int) *i16 {
    return if (what == .weapon) &psx.at(v.g.vs_battle_wepTextures(), slot).tpage else &psx.at(v.g.vs_render_legacyActorTextureSlots(), slot).tpage;
}
/// The slot record's page word read at 8 bits a texel (`eight`: its depth bit set), else at 4 (its depth bits cleared).
pub fn texelDepth(what: What, slot: c_int, eight: bool) void {
    const word = pageWordOf(what, slot);
    word.* = psx.conv(i16, if (eight) @as(c_int, word.*) | 0x80 else @as(c_int, word.*) & ~@as(c_int, 0x180));
}

fn usersOf(what: What, slot: c_int) c_int {
    return if (what == .weapon) psx.at(v.g.vs_battle_wepTextures(), slot).refCount else psx.at(v.g.vs_render_legacyActorTextureSlots(), slot).refCount;
}
fn count(what: What) c_int {
    return if (what == .weapon) 20 else 24;
}

/// A page word's page bits (x / 64, y / 256, the 1024-row bit) for the page holding (x, y).
const page_bits: c_int = 0x81F;
fn pageWord(x: c_int, y: c_int) c_int {
    return ((x >> 6) & 15) | (((y >> 8) & 1) << 4) | (((y >> 9) & 1) << 11);
}
fn pageX(word: c_int) c_int {
    return (word & 15) << 6;
}
fn pageY(word: c_int) c_int {
    return (((word >> 4) & 1) << 8) | (((word >> 11) & 1) << 9);
}
/// The reservation table's entry of a lent page (0x19-0x1F: the second row's pages past 576), the value the slot-20 fallback reserves with.
const lent_value: c_int = 4;
fn lentPage(x: c_int, y: c_int) c_int {
    return (x >> 6) + ((y >> 8) & 1) * 16;
}

/// Where the slot's image lies: the page its slot record's page word names (the draws' page: the image's), at the slot's place in its page
/// (native_model's slot tables). null for a slot outside the kind's table.
pub const Origin = struct { x: c_int, y: c_int };
pub fn origin(what: What, slot: c_int) ?Origin {
    const place_ = slotPlace(what, slot) orelse return null;
    const own_word: c_int = pageWordOf(what, slot).*;
    return .{ .x = pageX(own_word) + place_.x - place_.page_x, .y = pageY(own_word) + place_.y - place_.page_y };
}

/// The point (x, y) of the slot's own place (its home, the slot tables') where the slot's image lies now (origin). null for a slot outside
/// the kind's table.
pub fn follow(what: What, slot: c_int, x: c_int, y: c_int) ?Origin {
    const home = slotPlace(what, slot) orelse return null;
    const at = origin(what, slot).?;
    return .{ .x = at.x + x - home.x, .y = at.y + y - home.y };
}

extern fn pc_frame_move(packet: *anyopaque, rect: *const anyopaque, x: c_int, y: c_int) void;
/// A texture move into the slot's image (the texture maps' frames, overlays and scrolls, a script's patch): the copy of `rect` (in the
/// space) to (x, y), the image's place (origin). Queued as the game's move packet at `packet`, made in the frame; when the image is parked
/// (a claimer's texels lie there now, and are not the slot's to change), made now into its kept texels instead (boot_sdk.c
/// pc_image_parked_move), so that it comes back showing the frame and the overlays it would show had it stayed. A source that is parked
/// (an ETM's page while an effect holds it) is read from its kept texels either way. true when the packet was queued (the caller moves the
/// packet cursor past it).
pub fn move(what: What, slot: c_int, packet: *anyopaque, rect: *const anyopaque, x: c_int, y: c_int) bool {
    const kept = heldOr(what, slot, 1);
    if (kept != 0) {
        _ = image.pc_image_parked_move(kept, rect, x, y);
        return false;
    }
    // (a source in a parked image's place, an ETM's under an effect: from its kept texels, made now; the claimer's lie there)
    const here = held(what, slot);
    if (here != 0 and image.pc_image_kept_move(here, rect, x, y) != 0) return false;
    pc_frame_move(packet, rect, x, y);
    return true;
}

/// A texture move for actor record `record` drawing with slot `slot` (move's arguments): into the record's unplaced texture when it has
/// one (its draws name the slot, whose image is another's: the move made now into its kept texels, the slot's place its origin), else
/// as move.
pub fn moveFor(record: c_int, slot: c_int, packet: *anyopaque, rect: *const anyopaque, x: c_int, y: c_int) bool {
    const own = image.pc_image_unplaced_of(record);
    if (own != 0) {
        const at = origin(.model, slot) orelse return false;
        _ = image.pc_image_unplaced_move(own, rect, x, y, at.x, at.y);
        return false;
    }
    return move(.model, slot, packet, rect, x, y);
}

/// The image the slot holds where it lies, 0 for none (a slot whose image is parked holds none there: given_up, the parked entry instead).
pub fn held(what: What, slot: c_int) image.Image {
    return heldOr(what, slot, 0);
}
fn heldOr(what: What, slot: c_int, given_up: c_int) image.Image {
    const at = origin(what, slot) orelse return 0;
    return image.pc_image_model_at(at.x, at.y, given_up);
}

/// New texels for the image the slot holds (Ashley's palette reload). false when the slot holds none.
pub fn rewrite(what: What, slot: c_int, texture: *const c.pc_nm_texture, texels: ?*const anyopaque) bool {
    const handle = held(what, slot);
    if (handle == 0) return false;
    image.pc_image_write(handle, 0, 0, texture.words, texture.rows, texels);
    return true;
}

/// The slot's image freed (its last user gone), and the slot put back as it was: the page words of the `n` slot records the texture
/// spans name their own pages again, and a lent page its image was moved to is retired (the reservation goes with the image).
pub fn release(what: What, slot: c_int, n: c_int) void {
    const handle = held(what, slot);
    if (handle != 0) image.pc_image_free(handle);
    const parked = heldOr(what, slot, 1); // (parked: its kept texels go with it)
    if (parked != 0) image.pc_image_free(parked);
    const own_word: c_int = pageWordOf(what, slot).*;
    const home = slotPlace(what, slot) orelse return;
    if (pageX(own_word) != home.page_x or pageY(own_word) != home.page_y) {
        _ = c.vs_render_retireTexturePages(@intCast(lentPage(pageX(own_word), pageY(own_word))), 1, lent_value);
    }
    var j: c_int = 0;
    while (j < n and slot + j < count(what)) : (j += 1) ownPage(what, slot + j);
}

fn ownPage(what: What, slot: c_int) void {
    const own = slotPlace(what, slot).?;
    const word = pageWordOf(what, slot);
    word.* = psx.conv(i16, (@as(c_int, word.*) & ~page_bits) | pageWord(own.page_x, own.page_y));
}

/// Every slot record's page word names its own page again (vs_render_initializeTexturePages: every placed image goes with the pages, so no
/// slot follows one into a lent page any more).
pub fn resetPages() void {
    for ([_]What{ .model, .weapon }) |what| {
        var slot: c_int = 0;
        while (slot < count(what)) : (slot += 1) ownPage(what, slot);
    }
}

/// The slot (of either kind, its count of users above 0) whose image lies at (x, y), and how many slot records the image spans.
const Found = struct { what: What, slot: c_int, n: c_int };
fn slotAt(x: c_int, y: c_int, w: c_int, h: c_int) ?Found {
    for ([_]What{ .model, .weapon }) |what| {
        var slot: c_int = 0;
        while (slot < count(what)) : (slot += 1) {
            if (usersOf(what, slot) <= 0) continue;
            const at = origin(what, slot).?;
            if (at.x == x and at.y == y) return .{ .what = what, .slot = slot, .n = if (what == .weapon) @divTrunc(w + 31, 32) else @divTrunc(h + 63, 64) };
        }
    }
    return null;
}

/// Whether the slot's page word names a lent page it was moved to (not its own), and that page.
fn lentAway(found: Found, x: c_int, y: c_int) ?usize {
    const home = slotPlace(found.what, found.slot).?;
    const word = pageWordOf(found.what, found.slot).*;
    if (pageX(word) == home.page_x and pageY(word) == home.page_y) return null;
    const page = lentPage(x, y);
    return if (page >= 0x19 and page <= 0x1F) @intCast(page) else null;
}

/// boot_sdk.c pc_image_move_tenants: the image at (x, y) is parked (its place claimed, no lent page free): a lent page it had been moved
/// to goes back at once, so that the claimer's reservation takes it; the slot's page words stay (its image comes back there, or moves).
export fn pc_model_image_parked(x: c_int, y: c_int, w: c_int, h: c_int) callconv(.c) void {
    const found = slotAt(x, y, w, h) orelse return;
    const page = lentAway(found, x, y) orelse return;
    const reservations = pages.g.vs_render_legacyTexturePageReservations();
    if (psx.at(reservations, page).* == lent_value) psx.at(reservations, page).* = 0;
}

/// boot_sdk.c pc_image_unpark: whether the parked image at (x, y) may come back there (its place clear of images and of claims whose
/// claimer is not placed yet: the host's own hold, pc_image_claims): in a lent page it had been moved to, only when the game has not
/// reserved the page since for a load of its own (then reserved again for it); in its own page, always. 0 when no slot holds it.
export fn pc_model_image_may_return(x: c_int, y: c_int, w: c_int, h: c_int) callconv(.c) c_int {
    const found = slotAt(x, y, w, h) orelse return 0;
    const page = lentAway(found, x, y) orelse return 1;
    const reservations = pages.g.vs_render_legacyTexturePageReservations();
    if (psx.at(reservations, page).* != 0) return 0;
    psx.at(reservations, page).* = psx.conv(u8, lent_value);
    return 1;
}

/// boot_sdk.c pc_image_move_tenants: the image at `from` moved to `to` (the same place in another page: a shared image claimed its home).
/// The slot follows in the same step: the page words of the slot records it spans name the new page (the draws, the slot's texture moves
/// and its release find the image there), and the lent page is reserved while the image is in it. 0 when no slot holds an image there.
export fn pc_model_image_moved(from_x: c_int, from_y: c_int, to_x: c_int, to_y: c_int, w: c_int, h: c_int) callconv(.c) c_int {
    const found = slotAt(from_x, from_y, w, h) orelse return 0;
    // From a lent page (moved there earlier, now claimed by an effect's texture): the page goes back at once, so that the claimer's
    // reservation takes it (vs_effects_updateEffectTextureLoading claims before it reserves); the image's words are already moved.
    const home = slotPlace(found.what, found.slot).?;
    const from_page = lentPage(from_x, from_y);
    const reservations = pages.g.vs_render_legacyTexturePageReservations();
    if ((pageX(pageWordOf(found.what, found.slot).*) != home.page_x or pageY(pageWordOf(found.what, found.slot).*) != home.page_y) and
        from_page >= 0x19 and from_page <= 0x1E and psx.at(reservations, from_page).* == lent_value)
        psx.at(reservations, from_page).* = 0;
    var j: c_int = 0;
    while (j < found.n and found.slot + j < count(found.what)) : (j += 1) {
        const word = pageWordOf(found.what, found.slot + j);
        word.* = psx.conv(i16, (@as(c_int, word.*) & ~page_bits) | pageWord(to_x, to_y));
    }
    psx.at(pages.g.vs_render_legacyTexturePageReservations(), lentPage(to_x, to_y)).* = psx.conv(u8, lent_value);
    return 1;
}
