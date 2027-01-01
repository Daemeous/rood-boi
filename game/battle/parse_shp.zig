//! Parses an actor's shape file (SHP) into its actor slot, in two passes (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");
const object_payload = @import("object_payload.zig");
const shp_file = @import("shp_file.zig");
const model_images = @import("model_images.zig");
const image = common.image;
const actor_extent = @import("actor_extent.zig");
const TileTarget = @import("tile_target.zig").TileTarget;

const Tint = extern struct {
    red: u8,
    green: u8,
    blue: u8,
    step: u8,
};

const Fade = extern struct {
    blue: u8,
    green: u8,
    red: u8,
    reserved: u8,
};

fn copyPlacement(actor: *v.vs_actors_ModelInstance, placement: *const v.vs_battle_objectData_flags) void {
    const source: *align(1) const TileTarget = @ptrCast(placement);
    const destination: *align(1) TileTarget = @ptrCast(&actor.currentTileX);
    destination.* = source.*;
}

/// The C calls memcpy and memset without a prototype: an int size goes as its 32 bits, zero-extended.
const Memcpy = *const fn (?*anyopaque, ?*const anyopaque, usize) callconv(.c) ?*anyopaque;
const Memset = *const fn (?*anyopaque, c_int, usize) callconv(.c) ?*anyopaque;
/// vs_actors_resetActorMotionState as the C calls it (2842C.h's `void vs_actors_resetActorMotionState();`): one argument.
const Reset = *const fn (c_int) callconv(.c) void;

/// *(u_int*)((char*)actor + 0x5AC): the actor's flag word.
inline fn flagWord(actor: *v.D_800F4538_t) c_uint {
    return psx.bitsAt(c_uint, &actor._bits_routePhase, 0).*;
}

/// The actor's texture slots counted as one more user each (released by vs_content_releaseActorModel).
fn holdSlots(textures: anytype, actor: *v.D_800F4538_t) void {
    var i: c_int = 0;
    while (i < @as(c_int, psx.getBits(&actor.instance, "textureSlotCountMinusOne")) + 1) : (i += 1) { // i <= 7
        const at: c_int = @as(c_int, actor.textureSlot) + i;
        if (c.pc_table_index_ok("vs_render_legacyActorTextureSlots", at, 24, "actor texture slot", @intCast(at), @intCast(i)) == 0) break;
        psx.at(textures, at).refCount +%= 1;
    }
}

/// ROOD_PC: a load that failed leaves nothing half-made for the game to use. What it made is given back (its model and the sequence it
/// loaded; it holds no slot and placed no image by then: below), and the record becomes the game's empty model (0x7F, as a model-less
/// object's: no bones, no texture slot), which nothing draws, moves, animates or copies, and whose release frees nothing more. The
/// original left the record half-made: drawn every frame with its texture slot 0xFF (vs_render_legacyActorTextureSlots[255], past the
/// 24-slot table), its texture moves run on it, and a later load of the same model copying it. The queue drops the loads that build on
/// it (process_object_data_queue.zig), and the spawn that asked for it installs no actor (vs_actors_spawnRoomEnemy.zig). Returns -2.
fn failed(actor: *v.D_800F4538_t, why: [*:0]const u8) c_int {
    v.g.vs_content_modelParsePass().* = 0; // (a failure in the second pass left the next parse in it)
    if (psx.get(actor.instance.model)) |model| c.vs_main_freeHeap(model);
    psx.put(&actor.instance.model, null);
    if (psx.get(actor.ownedSequence)) |seq| c.vs_main_freeHeap(seq);
    psx.put(&actor.ownedSequence, null);
    var line: [112]u8 = undefined;
    _ = c.sprintf(&line, @constCast("[actor] record %d: model %d did not load (%s): left as the empty model"), @as(c_int, actor.instance.slot),
        @as(c_int, actor.modelId), why);
    pc_log(&line);
    actor.modelId = 0x7F;
    actor.instance.nBones = 0;
    actor.instance.nVertexGroups = 0;
    actor.instance.nTriangles = 0;
    actor.instance.nQuads = 0;
    actor.instance.nOther = 0;
    actor.textureSlot = 0xFF;
    psx.setBits(actor, "holdsTextureSlots", 0);
    psx.setBits(&actor.instance, "skip", 1);
    psx.setBits(&actor.instance, "visible", 0);
    return -2;
}

/// A line in the game's log (boot_runtime.c).
extern fn pc_log(message: [*c]const u8) void;

/// A test's forced failure of record `record`'s actor texture load (enemy_spawn.c: RPC spawn_enemy {fail_texture}, the next load;
/// RPC fail_actor_textures, every load of Ashley's record or the others'): 1 when it fails.
extern fn pc_actor_texture_fails(record: c_int) c_int;

/// The file's texels into the texture slot and its palettes into `cluts`, through the file decoded by native_model (`file` the file's start: the model block is 0xF8 bytes in):
/// the texture an image the host places, "model.<model>.texture", `depth` its texel size (0 4-bit, 1 8-bit), at the slot's place.
fn loadTexture(record: c_int, slot: u8, model: c_int, depth: c_int, file: [*]const u8, cluts: ?*anyopaque) bool {
    if (pc_actor_texture_fails(record) != 0) return false; // (a test's: as a file that does not decode)
    var texture: c.pc_nm_texture = undefined;
    return model_images.place(.model, model, depth, &texture, c.pc_nm_shp_load_texture(file, slot, cluts, &texture));
}

/// The model's texels (the width and height the loader holds in vs_content_legacyShpTextureWidth and vs_content_legacyShpTextureHeight) into the texture slot's image, through
/// native_model's texture object (Ashley's palette reload: new texels for the image the slot holds).
fn uploadTexture(slot: u8, texels: ?*const anyopaque) bool {
    // The table holds 24 slots (the fallback takes four at most from slot 20, above: an 8-slot texture goes unplaced); a slot the data puts outside is refused.
    if (c.pc_table_index_ok("actor texture slots", slot, 24, "actor texture slot", slot, 0) == 0) return false;
    var texture: c.pc_nm_texture = undefined;
    if (c.pc_nm_texture_at(&texture, c.PC_NM_TEXTURE_ACTOR, slot, v.g.vs_content_legacyShpTextureWidth().*, v.g.vs_content_legacyShpTextureHeight().*) == 0) return false;
    return model_images.rewrite(.model, slot, &texture, texels);
}

/// orig: _parseShp (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// First pass (vs_content_modelParsePass 0): Ashley's palette reload (index 0, model 6), the empty model 0x7F, a copy of an
/// actor sharing the model, or the header, the model (relocated), its SEQ, the CLUTs and a texture slot
/// (returns -1, vs_content_modelParsePass 1). Second pass (1): shifts the polygons' v into the slot. Then the palettes and the
/// actor's initial state. Returns 0 when done, -2 on failure.
pub fn parseShp(object: *v.vs_battle_objectData) callconv(.c) c_int {
    const memcpy = @extern(Memcpy, .{ .name = "memcpy" });
    const memset = @extern(Memset, .{ .name = "memset" });
    const reset: Reset = @ptrCast(&c.vs_actors_resetActorMotionState);
    const actors = v.g.vs_actors_actorRecords();
    const textures = v.g.vs_render_legacyActorTextureSlots();
    const pass = v.g.vs_content_modelParsePass();
    const clutCount = v.g.vs_content_legacyShpClutCount();

    const Stage = enum { parse, copy_shared, fix_uvs, setup_palettes };
    var stage: Stage = .parse;
    // Uninitialised in the original when the pass is neither 0 nor 1 (a pass the loader never sets): null here.
    var actor_opt: ?*v.D_800F4538_t = null;
    var data: [*c]const u8 = null;

    if (pass.* == 0) {
        if (object.index == 0 and object.modelId == 6) {
            const f = shp_file.decode(object_payload.of(object).file);
            const a = actors[0].?;
            clutCount.* = a.instance.copiedWordCount;
            v.g.vs_content_legacyShpTextureWidth().* = 0x80;
            v.g.vs_content_legacyShpTextureHeight().* = 0x80;
            c.vs_main_memcpy(&a.palettes, @constCast(f.cluts), @as(c_uint, clutCount.*) * 4);
            if (!uploadTexture(a.textureSlot, f.cluts + @as(usize, clutCount.*) * 4)) return -2;
            object.variant = 0;
            actor_opt = a;
            stage = .setup_palettes;
        } else {
            const entry = psx.at(actors, object.index);
            if (entry.* == null) {
                entry.* = @ptrCast(@alignCast(psx.get(object.destination)));
                if (entry.* == null) return -2;
                _ = memset(entry.*, 0, common.object.region(v.D_800F4538_t));
                entry.*.?.textureSlot = 0xFF;
                entry.*.?.instance.attachParent = 0xFF;
            }
            const a = entry.*.?;
            actor_opt = a;
            const modelId: c_int = object.modelId;
            if (modelId == 0x7F) {
                a.modelId = psx.conv(u16, modelId);
                a.instance.slot = psx.conv(u8, object.index);
                actor_extent.of(a).* = .{ .radius = 0x40, .height = 10000 };
                reset(a.instance.slot);
                psx.setBits(&a.instance, "skip", 0);
                c.vs_actors_placeActorInRoom(a.instance.slot, @ptrCast(&object.placement), 0, 1);
                pass.* = 0;
                return 0;
            }
            if (object.dataAddr < 17 or c.vs_content_findSharedActorModel(@ptrCast(object)) != 0) {
                stage = .copy_shared;
            } else {
                a.modelId = psx.conv(u16, object.modelId);
                a.instance.slot = psx.conv(u8, object.index); // (named in a failure's line: set again below)
                data = object_payload.of(object).file;
            }
        }
    } else if (pass.* == 1) {
        actor_opt = psx.at(actors, object.index).*;
        stage = .fix_uvs;
    }
    const actor = actor_opt.?;

    if (stage == .copy_shared) {
        c.vs_main_memcpy(actor, psx.at(actors, object.dataAddr).*, @intCast(common.object.region(v.D_800F4538_t))); // the object's room in its block
        if (psx.getBits(actor, "holdsTextureSlots") != 0 and actor.textureSlot != 0xFF) holdSlots(textures, actor);
        // ROOD_PC: a copy of an actor whose texture is unplaced (no slot: below) draws with that image, so it is one of its records too
        if (image.pc_image_unplaced_of(@intCast(object.dataAddr)) != 0) image.pc_image_unplaced_add(object.index, @intCast(object.dataAddr));
        copyPlacement(&actor.instance, &object.placement);
        clutCount.* = if (flagWord(actor) & 0x08000000 != 0) 0xA0 else 0x10;
        stage = .setup_palettes;
    }

    if (stage == .parse) {
        const f = shp_file.decode(data);
        copyPlacement(&actor.instance, &object.placement);
        psx.setBits(&actor.instance, "skip", 1);
        const boneCounts: u32 = @bitCast(f.n_bones);
        const polygonCounts: u32 = @bitCast(f.n_quads);
        const instance = &actor.instance;
        instance.nBones = @truncate(boneCounts);
        instance.nVertexGroups = @truncate(boneCounts >> 8);
        instance.nTriangles = @truncate(boneCounts >> 16);
        instance.nQuads = @truncate(polygonCounts);
        instance.nOther = @truncate(polygonCounts >> 16);
        c.vs_main_memcpy(&actor.texMapOverlays, @constCast(f.overlays), 0xE8);
        const model: ?*v.vs_actors_ShpModel = @ptrCast(@alignCast(common.heap.sized(c, v.vs_actors_ShpModel, psx.conv(c_uint, f.model_size))));
        _ = memcpy(model, f.model, @as(u32, @bitCast(f.model_size)));
        psx.put(&actor.instance.model, model);
        if (model == null) return failed(actor, "no heap for its model");

        var queued: v.vs_battle_objectData = undefined;
        queued.dataType = 8;
        queued.index = object.index;
        queued.dataAddr = @intFromPtr(f.seq);
        queued.modelId = 0xFF;
        queued.actorId = 0;
        _ = c._loadSeq(@ptrCast(&queued));

        var i: c_int = 0;
        psx.setBits(actor, "holdsTextureSlots", 1);

        if (f.shares()) {
            const size = f.shared_model_id;
            var other: ?*v.D_800F4538_t = null;
            i = 0;
            while (i < 17) : (i += 1) { // i < 17: the actor slots
                other = actors[@intCast(i)];
                if (other != null and @as(c_int, other.?.modelId) == size) break;
                other = null; // (ROOD_PC: none found is null, not the last record looked at)
            }
            // ROOD_PC: the model whose texture it draws with did not load (or never was): this one fails too (the original read
            // whatever the last record was)
            const o = other orelse return failed(actor, "the model whose texture it shares is not loaded");
            actor.instance.copiedWordCount = o.instance.copiedWordCount;
            clutCount.* = actor.instance.copiedWordCount;
            c.vs_main_memcpy(&actor.palettes, &o.palettes, @as(c_uint, clutCount.*) * 4);
            actor.textureSlot = o.textureSlot;
            psx.setBits(&actor.instance, "uvLayout", psx.getBits(&o.instance, "uvLayout"));
            psx.setBits(actor, "holdsTextureSlots", 0);
            psx.setBits(actor, "is8bitTexture", 1);
            // ROOD_PC: the part that draws with the other's texture (a two-part enemy's second part) holds its slots too, as a copy of a
            // loaded actor does (.copy_shared), so the slots, and the texture's image, last while either part draws with them: the
            // original counted only the first, and freed them (its image, and the place for another load) while the second still drew.
            if (psx.getBits(o, "holdsTextureSlots") != 0 and o.textureSlot != 0xFF) {
                psx.setBits(&actor.instance, "textureSlotCountMinusOne", psx.getBits(&o.instance, "textureSlotCountMinusOne"));
                psx.setBits(actor, "holdsTextureSlots", 1);
                holdSlots(textures, actor);
            } else if (image.pc_image_unplaced_of(i) != 0) {
                // (the other's texture unplaced: this part draws with that image, one of its records, as above with slots)
                image.pc_image_unplaced_add(object.index, i);
                stage = .setup_palettes; // (its texture coordinates are the image's own, as the other's: below)
            }
            if (stage == .parse) stage = .fix_uvs;
        } else {
            const header = v.g.vs_content_legacyShpHeaderWord();
            header.* = f.flags;
            psx.setBits(actor, "is8bitTexture", psx.conv(u1, @as(c_int, psx.conv(u8, header.*))));
            psx.setBits(&actor.instance, "uvLayout", psx.conv(u1, header.* >> 4));
            v.g.vs_content_legacyShpTextureWidth().* = f.width;
            v.g.vs_content_legacyShpTextureHeight().* = f.height;
            clutCount.* = f.clut_count;
            actor.instance.copiedWordCount = clutCount.*;

            var n: c_int = @divTrunc(v.g.vs_content_legacyShpTextureHeight().*, 64);
            if (v.g.vs_content_legacyShpTextureWidth().* == 0x100) n = 8;
            psx.setBits(&actor.instance, "textureSlotCountMinusOne", psx.conv(u3, n -% 1));

            var lo: c_int = undefined;
            var hi: c_int = undefined;
            if (object.index == 1 or object.index == 16) {
                lo = 12;
                hi = 20;
            } else {
                lo = @as(c_int, @intFromBool(n >= 3)) * 4;
                hi = 12;
            }

            // the slots the texture takes: native_model's search of the slot records' counts (-1: none fits)
            const found = c.pc_nm_actor_slots_find(&psx.at(textures, 0).refCount, @sizeOf(@TypeOf(psx.at(textures, 0).*)), n, lo, hi);
            var reserved = false;
            if (found < 0) {
                // ROOD_PC: the fallback is slot 20's four slots (20-23, page 31); the original took it for an 8-slot texture too, and
                // counted slots 24-27 past the table's 24. A texture of more than four slots goes the way of no fallback, below.
                if (n > 4 or c.vs_render_reserveTexturePages(31, 1, 4) == 0) {
                    // ROOD_PC: no slot and page 31 held: the original drew the actor with slot 0's texture (another's texels and
                    // palettes), counted as one more of slot 0's users. Here its texture is an image of its own with no place in the
                    // space (model_images.zig placeUnplaced), drawn through its twin, holding no slot: its record names slot 0 still
                    // (the game's value, which the host does not read for it: actor_prepare.c, model_images.zig moveFor), and its
                    // texture coordinates stay the image's own (no slot's rows added: no fix_uvs). A load with no room for it fails.
                    var texture: c.pc_nm_texture = undefined;
                    const texels = c.pc_nm_shp_load_texture(f.model - 0xF8, 0, &actor.palettes, &texture);
                    const forced = pc_actor_texture_fails(actor.instance.slot) != 0; // (a test's: as a file that does not decode)
                    if (forced) c.pc_nm_texels_free(texels);
                    if (forced or !model_images.placeUnplaced(actor.modelId, psx.getBits(actor, "is8bitTexture"), &texture, texels, object.index))
                        return failed(actor, "its texture did not load (no slot left, and no room for an image of its own)");
                    actor.textureSlot = 0;
                    psx.setBits(&actor.instance, "textureSlotCountMinusOne", 0);
                    psx.setBits(actor, "holdsTextureSlots", 0);
                    stage = .setup_palettes;
                } else {
                    i = 20;
                    reserved = true;
                }
            } else {
                i = found;
            }

            if (stage == .parse) {
                // ROOD_PC: a load that fails leaves no slot counted, no image and no page reserved (the original counted the slots
                // first and left them taken): the texture placed, then the slots counted.
                // the palettes into the actor and the texels into the texture slot, from the file decoded by native_model
                if (!loadTexture(actor.instance.slot, psx.conv(u8, i), actor.modelId, psx.getBits(actor, "is8bitTexture"), f.model - 0xF8, &actor.palettes)) {
                    if (reserved) _ = c.vs_render_retireTexturePages(31, 1, 4);
                    return failed(actor, "its texture did not load");
                }
                var j: c_int = 0;
                while (j < n) : (j += 1) psx.at(textures, i +% j).refCount = 1;
                actor.textureSlot = psx.conv(u8, i);
                model_images.texelDepth(.model, actor.textureSlot, flagWord(actor) & 0x08000000 != 0);
                pass.* = 1;
                return -1;
            }
        }
    }

    if (stage == .fix_uvs) {
        const header = psx.get(actor.instance.model).?;
        const modelBytes: [*]u8 = @ptrCast(header);
        const prim: [*]u8 = @ptrCast(psx.at(modelBytes, header.polyOffset));
        const slot_index: c_int = actor.textureSlot;
        // (Neither refusal leaves a slot counted: both refuse only a slot past the 24 (pc_nm_actor_texture_slot checks the range
        // alone). A record counts slots only at a slot of the table: its own, from the search (at most 20 plus its count, to 24) or
        // the fallback at 20 (four slots at most), or a shared model's, held only when that one holds them at a slot (holdSlots).
        // What comes here past the table is a shared model's texture held by none, 0xFF: nothing counted.)
        if (c.pc_table_index_ok("actor texture slots", slot_index, 24, "actor texture slot", @intCast(slot_index), 0) == 0)
            return failed(actor, "no texture slot");
        var place: c.pc_nm_texture_slot = undefined;
        if (c.pc_nm_actor_texture_slot(slot_index, &place) == 0) return failed(actor, "no texture slot");
        const texV: c_int = place.v_add;
        // the slot's rows added to every texture coordinate (native_model's: the flat records, or the coloured ones when the texture block's flags say so)
        c.pc_nm_fix_records(prim, actor.instance.nTriangles, actor.instance.nQuads, actor.instance.nOther, psx.getBits(&actor.instance, "uvLayout"), 0, texV);
    }

    // setupPalettes
    const palettes = &actor.basePalette;
    const colors: c_uint = @as(c_uint, clutCount.*) * 2;
    c.vs_main_memcpy(palettes, psx.at(&actor.palettes, @as(c_int, object.variant) * 0x140), colors);
    c.vs_main_memcpy(psx.at(palettes, 0x140), palettes, colors);
    c.vs_main_memcpy(psx.at(palettes, 0x280), palettes, colors);
    // the actor's palette rows are native_model's (the CLUT manager's slot and column from them): the second slot's pair for the object 16, the object's own otherwise
    var first: c_int = undefined;
    var second: c_int = undefined;
    var column: c_int = undefined;
    if (object.index == 16) {
        c.pc_nm_actor_palette_clut(1, 1, &first, &column);
        c.vs_main_loadClut(@ptrCast(@alignCast(palettes)), psx.conv(c_uint, first), psx.conv(c_uint, column), clutCount.*);
        actor.clutA = textures[1].clut1;
        actor.clutB = textures[1].clut1;
    } else {
        c.pc_nm_actor_palette_clut(object.index, 0, &first, &column);
        c.pc_nm_actor_palette_clut(object.index, 1, &second, &column);
        c.vs_main_loadClut(@ptrCast(@alignCast(palettes)), psx.conv(c_uint, first), psx.conv(c_uint, column), clutCount.*);
        c.vs_main_loadClut(@ptrCast(@alignCast(palettes)), psx.conv(c_uint, second), psx.conv(c_uint, column), clutCount.*);
        actor.clutA = psx.at(textures, object.index).clut0;
        actor.clutB = psx.at(textures, object.index).clut1;
    }
    if (object.index == 0 and object.modelId == 6) return 0;

    actor.instance.slot = psx.conv(u8, object.index);
    actor.instance.variant = object.variant;
    psx.setBits(&actor.instance, "isParsed", 1);
    psx.setBits(&actor.instance, "actionAnimationState", 0);
    actor.travelAnimation = 13;
    psx.put(&actor.commonSequence, null);
    psx.put(&actor.battleSequence, null);
    psx.put(&actor.sharedSequences[3], null);
    actor.commonEntryCount = 0;
    actor.commonAnimationCount = 0;
    actor.battleAnimationCount = 0;
    actor.idleTicks = 0;
    actor.sequenceModelId = 0;
    actor.animationLength = 0;
    actor.opaque6dc = 0;
    psx.setBits(&actor.instance, "weaponDrawn", 0);
    psx.setBits(actor, "advanceRequested", 0);
    psx.setBits(actor, "customTint", 0);
    actor.moveRate = 8;
    actor.turnRate = 0x20;
    actor.instance.scaleX = 0x1000;
    actor.instance.scaleY = 0x1000;
    actor.instance.scaleZ = 0x1000;
    actor.framesPerStep = 1;
    psx.setBits(&actor.instance, "supportLayer", 0);
    psx.setBits(&actor.instance, "placementLayer", 0);
    psx.setBits(actor, "ignoredByCollision", 0);
    psx.setBits(&actor.instance, "soundEnabled", 1);
    const fade: *Fade = @ptrCast(&actor.fadeBlue);
    fade.* = .{ .blue = 0, .green = 0, .red = 0, .reserved = 0 };
    psx.setBits(actor, "unk648_0", 800);
    actor.instance.baseColor = 0x808080;
    const tint: *Tint = @ptrCast(&actor.instance.tint);
    tint.* = .{ .red = 0x40, .green = 0x40, .blue = 0x40, .step = 0 };
    actor.scale = psx.conv(i16, v.g.vs_actors_roomActorScale().vx);

    var i: c_int = 0;
    while (i < actor.instance.nBones) : (i += 1) {
        const armature = psx.at(&psx.get(actor.instance.model).?.armatures, i);
        if (armature.auxiliaryTag >= 3 and armature.auxiliaryTag < 7) {
            actor.jointSlots[armature.auxiliaryTag - 3].initialization = .{
                .armatureValue = @as(u16, armature.jointInitValueLow) | (@as(u16, armature.jointInitValueHigh) << 8),
                .initialAngle = 0,
            };
        }
    }
    i = 0;
    while (i < 4) : (i += 1) {
        const state = psx.at(&actor.textureScroll, i * 8);
        const bounds = psx.at(&actor.textureCellOrigins, i * 8 + 8);
        const s: [*]u8 = @ptrCast(state);
        const b: [*]const u8 = @ptrCast(bounds);
        s[0] = b[0];
        s[1] = b[1];
        s[2] = b[4];
        s[3] = b[5];
        s[4] = b[7];
        s[5] = 0;
    }
    psx.put(&actor.sharedSequences[0], null);
    psx.put(&actor.sharedSequences[1], null);
    const effects = v.g.vs_actors_sharedSequenceData();
    i = 0;
    while (i < 3) : (i += 1) {
        if (effects[@intCast(i)] != null) c.vs_content_bindSharedActorSequence(@ptrCast(actor), i);
    }
    c.vs_battle_setActorSway(object.index, 0);
    reset(actor.instance.slot);
    actor.instance.attachment.companionMarker = 0;
    psx.setBits(&actor.instance, "isAttached", 0);

    if (object.actorId == 0xFF) {
        c.vs_actors_placeActorInRoom(object.index, @ptrCast(&object.placement), 0, object.material);
        actor.instance.attachParent = 0xFF;
    } else if (object.asset.attachmentSlot == 0xFC) {
        actor.instance.attachParent = object.actorId;
        actor.instance.attachment.companionMarker = 0xFC;
        psx.at(actors, actor.instance.attachParent).*.?.companionSlot = psx.conv(u8, object.index);
        psx.at(actors, actor.instance.attachParent).*.?.companionState.x = 0;
        psx.at(actors, actor.instance.attachParent).*.?.companionState.y = 0;
        psx.at(actors, actor.instance.attachParent).*.?.companionState.z = 0;
        psx.at(actors, actor.instance.attachParent).*.?.companionState.otDepth = 8;
    } else {
        actor.instance.attachParent = 0xFF;
        c.vs_actors_attachActorToParentBone(object.index, object.actorId, object.asset.attachmentSlot, 0);
    }
    pass.* = 0;
    return 0;
}
