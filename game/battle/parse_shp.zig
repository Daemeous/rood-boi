//! Parses an actor's shape file (SHP) into its actor slot, in two passes (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");
const object_payload = @import("object_payload.zig");
const shp_file = @import("shp_file.zig");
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

const Joint = extern struct {
    armatureValue: u16,
    reserved: u16,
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

/// The file's texels into the texture slot and its palettes into `cluts`, through the file decoded by native_model (`file` the file's start: the model block is 0xF8 bytes in).
fn loadTexture(slot: u8, file: [*]const u8, cluts: ?*anyopaque) bool {
    if (c.pc_table_index_ok("actor texture slots", slot, 24, "actor texture slot", slot, 0) == 0) return false;
    return c.pc_nm_shp_load_texture(file, slot, cluts) == 0;
}

/// The model's texels (the width and height the loader holds in D_800F22C0 and D_800F22C4) into the texture slot, through native_model's texture object (its place and its upload).
fn uploadTexture(slot: u8, texels: ?*const anyopaque) bool {
    // The table holds 24 slots (the disc's shapes need at most 8 from slot 20 in the fallback: pc/tools/event_table_scan.py); a slot the data puts outside is refused.
    if (c.pc_table_index_ok("actor texture slots", slot, 24, "actor texture slot", slot, 0) == 0) return false;
    var texture: c.pc_nm_texture = undefined;
    if (c.pc_nm_texture_at(&texture, c.PC_NM_TEXTURE_ACTOR, slot, v.g.D_800F22C0().*, v.g.D_800F22C4().*) == 0) return false;
    c.pc_nm_texture_upload(&texture, texels);
    return true;
}

/// orig: _parseShp (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// First pass (D_800E8F29 0): Ashley's palette reload (index 0, model 6), the empty model 0x7F, a copy of an
/// actor sharing the model, or the header, the model (relocated), its SEQ, the CLUTs and a texture slot
/// (returns -1, D_800E8F29 1). Second pass (1): shifts the polygons' v into the slot. Then the palettes and the
/// actor's initial state. Returns 0 when done, -2 on failure.
pub fn parseShp(object: *v.vs_battle_objectData) callconv(.c) c_int {
    const memcpy = @extern(Memcpy, .{ .name = "memcpy" });
    const memset = @extern(Memset, .{ .name = "memset" });
    const reset: Reset = @ptrCast(&c.vs_actors_resetActorMotionState);
    const actors = v.g.vs_actors_actorRecords();
    const textures = v.g.vs_render_legacyActorTextureSlots();
    const pass = v.g.D_800E8F29();
    const clutCount = v.g.D_800F22B8();

    const Stage = enum { parse, copy_shared, fix_uvs, setup_palettes };
    var stage: Stage = .parse;
    // Uninitialised in the original when the pass is neither 0 nor 1 (a pass the loader never sets): null here.
    var actor_opt: ?*v.D_800F4538_t = null;
    var data: [*c]const u8 = null;

    if (pass.* == 0) {
        if (object.index == 0 and object.modelId == 6) {
            const f = shp_file.decode(object_payload.of(object).file);
            const a = actors[0].?;
            clutCount.* = a.unk0.unkE;
            v.g.D_800F22C0().* = 0x80;
            v.g.D_800F22C4().* = 0x80;
            c.vs_main_memcpy(&a.unk11A4, @constCast(f.cluts), @as(c_uint, clutCount.*) * 4);
            if (!uploadTexture(a.unk5BB, f.cluts + @as(usize, clutCount.*) * 4)) return -2;
            object.variant = 0;
            actor_opt = a;
            stage = .setup_palettes;
        } else {
            const entry = psx.at(actors, object.index);
            if (entry.* == null) {
                entry.* = @ptrCast(@alignCast(psx.get(object.destination)));
                if (entry.* == null) return -2;
                _ = memset(entry.*, 0, common.object.region(v.D_800F4538_t));
                entry.*.?.unk5BB = 0xFF;
                entry.*.?.unk0.attachParent = 0xFF;
            }
            const a = entry.*.?;
            actor_opt = a;
            const modelId: c_int = object.modelId;
            if (modelId == 0x7F) {
                a.unk6E6 = psx.conv(u16, modelId);
                a.unk0.slot = psx.conv(u8, object.index);
                actor_extent.of(a).* = .{ .radius = 0x40, .height = 10000 };
                reset(a.unk0.slot);
                psx.setBits(&a.unk0, "skip", 0);
                c.vs_actors_placeActorInRoom(a.unk0.slot, @ptrCast(&object.placement), 0, 1);
                pass.* = 0;
                return 0;
            }
            if (object.dataAddr < 17 or c.vs_content_findSharedActorModel(@ptrCast(object)) != 0) {
                stage = .copy_shared;
            } else {
                a.unk6E6 = psx.conv(u16, object.modelId);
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
        if (psx.getBits(actor, "unk5B0_5") != 0 and actor.unk5BB != 0xFF) {
            var i: c_int = 0;
            while (i < @as(c_int, psx.getBits(&actor.unk0, "unk8_4")) + 1) : (i += 1) { // i <= 7
                const at: c_int = @as(c_int, actor.unk5BB) + i;
                if (c.pc_table_index_ok("vs_render_legacyActorTextureSlots", at, 24, "actor texture slot", @intCast(at), @intCast(i)) == 0) break;
                psx.at(textures, at).refCount +%= 1;
            }
        }
        copyPlacement(&actor.unk0, &object.placement);
        clutCount.* = if (flagWord(actor) & 0x08000000 != 0) 0xA0 else 0x10;
        stage = .setup_palettes;
    }

    if (stage == .parse) {
        const f = shp_file.decode(data);
        copyPlacement(&actor.unk0, &object.placement);
        psx.setBits(&actor.unk0, "skip", 1);
        const boneCounts: u32 = @bitCast(f.n_bones);
        const polygonCounts: u32 = @bitCast(f.n_quads);
        const instance = &actor.unk0;
        instance.nBones = @truncate(boneCounts);
        instance.nVertexGroups = @truncate(boneCounts >> 8);
        instance.nTriangles = @truncate(boneCounts >> 16);
        instance.nQuads = @truncate(polygonCounts);
        instance.nOther = @truncate(polygonCounts >> 16);
        c.vs_main_memcpy(&actor.texMapOverlays, @constCast(f.overlays), 0xE8);
        const model: ?*v.vs_actors_ShpModel = @ptrCast(@alignCast(c.vs_main_allocHeap(psx.conv(c_uint, f.model_size))));
        _ = memcpy(model, f.model, @as(u32, @bitCast(f.model_size)));
        psx.put(&actor.unk0.model, model);
        if (model == null) return -2;

        var queued: v.vs_battle_objectData = undefined;
        queued.dataType = 8;
        queued.index = object.index;
        queued.dataAddr = @intFromPtr(f.seq);
        queued.modelId = 0xFF;
        queued.actorId = 0;
        _ = c._loadSeq(@ptrCast(&queued));

        var i: c_int = 0;
        psx.setBits(actor, "unk5B0_5", 1);

        if (f.shares()) {
            const size = f.shared_model_id;
            var other: ?*v.D_800F4538_t = null;
            i = 0;
            while (i < 17) : (i += 1) { // i < 17: the actor slots
                other = actors[@intCast(i)];
                if (other != null and @as(c_int, other.?.unk6E6) == size) break;
            }
            const o = other.?;
            actor.unk0.unkE = o.unk0.unkE;
            clutCount.* = actor.unk0.unkE;
            c.vs_main_memcpy(&actor.unk11A4, &o.unk11A4, @as(c_uint, clutCount.*) * 4);
            actor.unk5BB = o.unk5BB;
            psx.setBits(&actor.unk0, "unk8_3", psx.getBits(&o.unk0, "unk8_3"));
            psx.setBits(actor, "unk5B0_5", 0);
            psx.setBits(actor, "unk5AC_27", 1);
            stage = .fix_uvs;
        } else {
            const header = v.g.D_800F22BC();
            header.* = f.flags;
            psx.setBits(actor, "unk5AC_27", psx.conv(u1, @as(c_int, psx.conv(u8, header.*))));
            psx.setBits(&actor.unk0, "unk8_3", psx.conv(u1, header.* >> 4));
            v.g.D_800F22C0().* = f.width;
            v.g.D_800F22C4().* = f.height;
            clutCount.* = f.clut_count;
            actor.unk0.unkE = clutCount.*;

            var n: c_int = @divTrunc(v.g.D_800F22C4().*, 64);
            if (v.g.D_800F22C0().* == 0x100) n = 8;
            psx.setBits(&actor.unk0, "unk8_4", psx.conv(u3, n -% 1));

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
            if (found < 0) {
                if (c.vs_render_reserveTexturePages(31, 1, 4) == 0) {
                    actor.unk5BB = 0;
                    psx.setBits(&actor.unk0, "unk8_4", 0);
                    textures[0].refCount +%= 1;
                    stage = .setup_palettes;
                } else {
                    i = 20;
                }
            } else {
                i = found;
            }

            if (stage == .parse) {
                var j: c_int = 0;
                while (j < n) : (j += 1) {
                    // (the fallback at slot 20 with an 8-slot texture would run past the 24)
                    if (c.pc_table_index_ok("vs_render_legacyActorTextureSlots", i +% j, 24, "actor texture slot", @intCast(i), @intCast(j)) == 0) return -2;
                    psx.at(textures, i +% j).refCount = 1;
                }
                actor.unk5BB = psx.conv(u8, i);
                const slot = psx.at(textures, actor.unk5BB);
                if (flagWord(actor) & 0x08000000 != 0) {
                    slot.tpage = psx.conv(i16, @as(c_int, slot.tpage) | 0x80);
                } else {
                    slot.tpage = psx.conv(i16, @as(c_int, slot.tpage) & ~@as(c_int, 0x180));
                }
                // the palettes into the actor and the texels into the texture slot, from the file decoded by native_model
                if (!loadTexture(actor.unk5BB, f.model - 0xF8, &actor.unk11A4)) return -2;
                pass.* = 1;
                return -1;
            }
        }
    }

    if (stage == .fix_uvs) {
        const header = psx.get(actor.unk0.model).?;
        const modelBytes: [*]u8 = @ptrCast(header);
        const prim: [*]u8 = @ptrCast(psx.at(modelBytes, header.polyOffset));
        const slot_index: c_int = actor.unk5BB;
        if (c.pc_table_index_ok("actor texture slots", slot_index, 24, "actor texture slot", @intCast(slot_index), 0) == 0) return -2;
        var place: c.pc_nm_texture_slot = undefined;
        if (c.pc_nm_actor_texture_slot(slot_index, &place) == 0) return -2;
        const texV: c_int = place.v_add;
        // the slot's rows added to every texture coordinate (native_model's: the flat records, or the coloured ones when the texture block's flags say so)
        c.pc_nm_fix_records(prim, actor.unk0.nTriangles, actor.unk0.nQuads, actor.unk0.nOther, psx.getBits(&actor.unk0, "unk8_3"), 0, texV);
    }

    // setupPalettes
    const palettes = &actor.unk1424;
    const colors: c_uint = @as(c_uint, clutCount.*) * 2;
    c.vs_main_memcpy(palettes, psx.at(&actor.unk11A4, @as(c_int, object.variant) * 0x140), colors);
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

    actor.unk0.slot = psx.conv(u8, object.index);
    actor.unk0.variant = object.variant;
    psx.setBits(&actor.unk0, "unk8_7", 1);
    psx.setBits(&actor.unk0, "unk9_0", 0);
    actor.travelAnimation = 13;
    psx.put(&actor.unk5D4, null);
    psx.put(&actor.unk5D8, null);
    psx.put(&actor.unk5DC[3], null);
    actor.unk5B4 = 0;
    actor.unk5B5 = 0;
    actor.unk5B6 = 0;
    actor.idleTicks = 0;
    actor.unk5B1 = 0;
    actor.animationLength = 0;
    actor.unk6DC = 0;
    psx.setBits(&actor.unk0, "weaponDrawn", 0);
    psx.setBits(actor, "unk5AC_18", 0);
    psx.setBits(actor, "unk5AC_8", 0);
    actor.moveRate = 8;
    actor.turnRate = 0x20;
    actor.unk0.scaleX = 0x1000;
    actor.unk0.scaleY = 0x1000;
    actor.unk0.scaleZ = 0x1000;
    actor.framesPerStep = 1;
    psx.setBits(&actor.unk0, "unkC_0", 0);
    psx.setBits(&actor.unk0, "unkC_4", 0);
    psx.setBits(actor, "unk5AC_11", 0);
    psx.setBits(&actor.unk0, "unk9_7", 1);
    const fade: *Fade = @ptrCast(&actor.unk6F0);
    fade.* = .{ .blue = 0, .green = 0, .red = 0, .reserved = 0 };
    psx.setBits(actor, "unk648_0", 800);
    actor.unk0.unk54 = 0x808080;
    const tint: *Tint = @ptrCast(&actor.unk0.tint);
    tint.* = .{ .red = 0x40, .green = 0x40, .blue = 0x40, .step = 0 };
    actor.scale = psx.conv(i16, v.g.vs_actors_roomActorScale().vx);

    var i: c_int = 0;
    while (i < actor.unk0.nBones) : (i += 1) {
        const armature = psx.at(&psx.get(actor.unk0.model).?.armatures, i);
        if (armature.auxiliaryTag >= 3 and armature.auxiliaryTag < 7) {
            const joints: *align(1) [4]Joint = @ptrCast(&actor.unk1880);
            joints[armature.auxiliaryTag - 3] = .{
                .armatureValue = @as(u16, armature.unkA) | (@as(u16, armature.unkB) << 8),
                .reserved = 0,
            };
        }
    }
    i = 0;
    while (i < 4) : (i += 1) {
        const state = psx.at(&actor.unk181C, i * 8);
        const bounds = psx.at(&actor.unk614, i * 8 + 8);
        const s: [*]u8 = @ptrCast(state);
        const b: [*]const u8 = @ptrCast(bounds);
        s[0] = b[0];
        s[1] = b[1];
        s[2] = b[4];
        s[3] = b[5];
        s[4] = b[7];
        s[5] = 0;
    }
    psx.put(&actor.unk5DC[0], null);
    psx.put(&actor.unk5DC[1], null);
    const effects = v.g.vs_actors_sharedSequenceData();
    i = 0;
    while (i < 3) : (i += 1) {
        if (effects[@intCast(i)] != null) c.vs_content_bindSharedActorSequence(@ptrCast(actor), i);
    }
    c.vs_battle_setActorSway(object.index, 0);
    reset(actor.unk0.slot);
    actor.unk0.unk13 = 0;
    psx.setBits(&actor.unk0, "unk9_5", 0);

    if (object.actorId == 0xFF) {
        c.vs_actors_placeActorInRoom(object.index, @ptrCast(&object.placement), 0, object.material);
        actor.unk0.attachParent = 0xFF;
    } else if (object.unk11 == 0xFC) {
        actor.unk0.attachParent = object.actorId;
        actor.unk0.unk13 = 0xFC;
        psx.at(actors, actor.unk0.attachParent).*.?.companionSlot = psx.conv(u8, object.index);
        psx.at(actors, actor.unk0.attachParent).*.?.unk6F4.unk0 = 0;
        psx.at(actors, actor.unk0.attachParent).*.?.unk6F4.unk1 = 0;
        psx.at(actors, actor.unk0.attachParent).*.?.unk6F4.unk2 = 0;
        psx.at(actors, actor.unk0.attachParent).*.?.unk6F4.unk3 = 8;
    } else {
        actor.unk0.attachParent = 0xFF;
        c.vs_actors_attachActorToParentBone(object.index, object.actorId, object.unk11, 0);
    }
    pass.* = 0;
    return 0;
}
