//! Parses a weapon model file (WEP) into its model slot, in two passes (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");
const object_payload = @import("object_payload.zig");
const wep_file = @import("wep_file.zig");
const model_images = @import("model_images.zig");

/// The C calls memcpy and memset without a prototype: an int size goes as its 32 bits, zero-extended.
const Memcpy = *const fn (?*anyopaque, ?*const anyopaque, usize) callconv(.c) ?*anyopaque;
const Memset = *const fn (?*anyopaque, c_int, usize) callconv(.c) ?*anyopaque;

inline fn intBits(size: c_int) usize {
    return @as(u32, @bitCast(size));
}

/// orig: _parseWep (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// First pass (vs_content_modelParsePass 0): shares an identical model already loaded, or reads the header, the offsets block,
/// a free texture slot, the palettes and the texture (returns -1, vs_content_modelParsePass 1). Second pass (1): shifts the
/// polygons' UVs into the texture slot and copies the bone info. Returns 0 when done, -2/-3 on failure.
pub fn parseWep(object: *v.vs_battle_objectData) callconv(.c) c_int {
    const memcpy = @extern(Memcpy, .{ .name = "memcpy" });
    const memset = @extern(Memset, .{ .name = "memset" });
    const models = v.g.vs_battle_wepModels();
    // ROOD_PC: a weapon's load into a record past the table (an actor past slot 9: weapon_records.zig) would write the next block's words
    if (c.pc_table_index_ok("vs_battle_wepModels", object.index, models.len, "a weapon model's record (an actor slot's two)", @intCast(@as(u8, @bitCast(object.index))), 0) == 0) return -2;
    var model = psx.at(models, object.index).*;
    const payload = object_payload.of(object);

    const Next = enum { parse, copy_slot, fix_prims };
    var next: Next = .parse;
    const pass = v.g.vs_content_modelParsePass();
    if (pass.* == 0) {
        if (model == null) {
            psx.at(models, object.index).* = @ptrCast(@alignCast(psx.get(object.destination)));
            model = psx.at(models, object.index).*;
            if (model == null) return -2;
            _ = memset(model, 0, @sizeOf(v.vs_battle_wepModels_t));
            model.?.texSlot = 0xFF;
        }
        if (model.?.nBones != 0) return -3;

        if (payload.slot < 20) {
            next = .copy_slot;
        } else {
            var found = false;
            var j: c_int = 0;
            while (j < 20) : (j += 1) { // j < 20: the slot count
                if (j != object.index) {
                    if (models[@intCast(j)]) |other| {
                        if ((psx.getBits(other, "actorId") != 0 or object.index < 4) and
                            @as(c_int, other.modelId) == object.modelId)
                        {
                            object.dataAddr = @intCast(j);
                            found = true;
                            break;
                        }
                    }
                }
            }
            if (found) {
                next = .copy_slot;
            } else {
                model.?.modelId = psx.conv(u8, object.modelId);
            }
        }
    } else if (pass.* == 1) {
        next = .fix_prims;
    }

    switch (next) {
        .copy_slot => {
            const m = model.?;
            const slot: usize = payload.slot;
            c.vs_main_memcpy(m, models[slot], @sizeOf(v.vs_battle_wepModels_t));
            if (m.texSlot != 0xFF) {
                const textures = v.g.vs_battle_wepTextures();
                psx.at(textures, m.texSlot).refCount +%= 1;
                if (psx.getBits(m, "isWideTexture") != 0) {
                    psx.at(textures, @as(c_int, m.texSlot) + 1).refCount +%= 1;
                }
            }
            if (object.index < 4) {
                const source = psx.get(m.offsets);
                var buf: ?*v._wepModelOffsets = undefined;
                if (object.index < 2) {
                    buf = v.g.vs_battle_commonWepBuffs()[@intCast(object.index)];
                    psx.put(&m.offsets, buf);
                } else {
                    buf = @ptrCast(@alignCast(@import("common").heap.new(c, v._wepModelOffsets)));
                    psx.put(&m.offsets, buf);
                }
                c.vs_main_memcpy(buf, source, @sizeOf(v._wepModelOffsets));
            }
            m.clutSlotOffset = psx.conv(u8, @as(c_int, object.asset.clutSlotOffset) +% (@as(c_int, object.actorId) << 1) +% 16);
            c._loadMaterialPalette(object.index, object.material);
            m.scale = 64;
            psx.setBits(m, "shown", 0);
            psx.setBits(m, "brightnessOverride", 0);
            m.scaleSteps = 0;
            psx.setBits(m, "actorId", psx.conv(u4, object.actorId));
            m.attachmentSlot = object.asset.attachmentSlot;
            m.attachmentBone = psx.conv(u8, c.vs_actors_findBoneIndex(object.actorId, object.asset.attachmentSlot, 0));
            pass.* = 0;
            return 0;
        },
        .fix_prims => {
            const file = wep_file.current() orelse return -2;
            const m = model.?;
            const offsets = psx.get(m.offsets).?;
            const modelBytes: [*]u8 = @ptrCast(offsets);
            const records: [*]u8 = @ptrCast(psx.at(modelBytes, @as(u32, @bitCast(offsets.polygonsOffset))));
            var place: c.pc_nm_texture_slot = undefined;
            if (c.pc_nm_weapon_texture_slot(m.texSlot, &place) == 0) return -2;
            // the texture slot's column and row added to every texture coordinate: native_model's, the flat records' layout
            c.pc_nm_fix_records(records, m.nTriangles, m.nQuads, m.nOther, 0, place.u_add, place.v_add);
            _ = memcpy(&m.unkBoneInfo, file.boneInfo(payload.file), intBits(@as(c_int, m.nBones) * 8));
            wep_file.release();
            c._loadMaterialPalette(object.index, object.material);
            m.scale = 64;
            psx.setBits(m, "shown", 0);
            psx.setBits(m, "brightnessOverride", 0);
            m.scaleSteps = 0;
            psx.setBits(m, "actorId", psx.conv(u4, object.actorId));
            m.attachmentSlot = object.asset.attachmentSlot;
            m.attachmentBone = psx.conv(u8, c.vs_actors_findBoneIndex(object.actorId, object.asset.attachmentSlot, 0));
            pass.* = 0;
            return 0;
        },
        .parse => {},
    }

    // A pass other than 0 and 1 parses into the slot as it is (null: the C crashes on it).
    const m = model.?;
    const file = wep_file.decode(payload.file) orelse return -2;
    @as(*align(1) c_int, @ptrCast(&m.nBones)).* = file.n_bones;
    @as(*align(1) c_int, @ptrCast(&m.nQuads)).* = file.n_quads;

    var buf: ?*v._wepModelOffsets = null;
    if (object.index == 0) {
        buf = v.g.vs_battle_commonWepBuffs()[0];
    } else if (object.index == 1) {
        buf = v.g.vs_battle_commonWepBuffs()[1];
    }
    var dst = buf;
    if (dst == null) dst = @ptrCast(@alignCast(@import("common").heap.sized(c, v._wepModelOffsets, psx.conv(c_uint, file.offsets_size))));
    _ = memcpy(dst, file.offsets(payload.file), intBits(file.offsets_size));
    psx.put(&m.offsets, dst);
    if (dst == null) return -2;

    const texW = file.tex_width;
    const textures = v.g.vs_battle_wepTextures();
    // the slot (or the page's pair, for a wide texture) from native_model's search of the slot records' counts, marked taken
    const wide = @as(c_int, @bitCast(texW)) >= 65;
    psx.setBits(m, "isWideTexture", @intFromBool(wide));
    const i: c_int = c.pc_nm_weapon_slots_take(&psx.at(textures, 0).refCount, @sizeOf(@TypeOf(psx.at(textures, 0).*)), @intFromBool(wide));
    if (i < 0) return -2;

    m.texSlot = psx.conv(u8, i);
    m.clutSlotOffset = psx.conv(u8, @as(c_int, object.asset.clutSlotOffset) +% (@as(c_int, object.actorId) << 1) +% 16);
    if (file.doublePalette()) {
        psx.setBits(m, "isDoubleClut", 1);
        m.nClutColors = 96;
    } else {
        psx.setBits(m, "isDoubleClut", 0);
        m.nClutColors = 48;
    }
    // the palettes into the model slot and the texels into the texture slot, from the file decoded by native_model
    var texture: c.pc_nm_texture = undefined;
    const texels = c.pc_nm_wep_load_texture(payload.file, i, &m.workingPalette, &m.palettes, @sizeOf(@TypeOf(m.palettes[0])), &texture);
    if (!model_images.place(.weapon, object.modelId, 1, &texture, texels)) {
        // ROOD_PC: a load that fails leaves no slot counted (the original left the slots it took counted)
        psx.at(textures, i).refCount = 0;
        if (wide) psx.at(textures, i + 1).refCount = 0;
        m.texSlot = 0xFF;
        return -2;
    }
    pass.* = 1;
    return -1;
}
