//! Battle object setup: fills an object's data block from a matching object or from its definition
//! (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;
const v = @import("views_30DB0");
const c = @import("c_30DB0");
const tile = @import("tile_target.zig");

const ModelCounts = packed struct(u32) {
    bones: u8,
    vertexGroups: u8,
    triangles: u16,
};

/// The object actor's data: the header, eight bone records and three words (vs_battle_actor_dat2 from unk9B4).
const object_bytes: usize = @offsetOf(v.D_800F45E0_t, "modelData") + 8 * @sizeOf(v.D_800F4538_t2) + 12;

/// orig: vs_field_createGimmickInstance (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Sets up battle object `arg0`'s data block: copies a matching object's block, or builds its own.
pub fn vs_field_createGimmickInstance(arg0: ?*v.vs_battle_objectData) callconv(.c) c_int {
    const obj = arg0.?;
    const t = v.g.vs_field_gimmickInstances();

    if (psx.at(t, obj.index).* != null) return -3;
    // The ids the disc's room objects use are 0..6 (pc/tools/event_table_scan.py): the tables take no more; anything else is refused.
    if (c.pc_gimmick_index_ok("vs_field_gimmickPaletteColors", 7, obj.actorId, obj.index) == 0 or
        c.pc_gimmick_index_ok("vs_field_gimmickTemplateIndices", 8, obj.actorId, obj.index) == 0) return -2;

    const raw = psx.get(obj.destination);
    const fetched: ?*v.D_800F45E0_t = if (raw) |p| @ptrCast(@alignCast(p)) else null;
    psx.at(t, obj.index).* = fetched;
    const s1 = fetched orelse return -2;

    _ = c.memset(@as(?*anyopaque, @ptrCast(s1)), @as(c_int, 0), object_bytes);

    var found = false;
    var i: c_int = 0;
    while (i < 16) : (i += 1) {
        if (i != @as(c_int, obj.index)) {
            if (t[@intCast(i)]) |e| {
                if (@as(c_int, psx.getBits(&e.modelData.object.info, "actorId")) == @as(c_int, obj.actorId)) {
                    obj.dataAddr = psx.conv(u32, i);
                    found = true;
                    break;
                }
            }
        }
    }

    if (found) {
        c.vs_main_memcpy(@ptrCast(s1), @ptrCast(psx.at(t, obj.dataAddr).*), @intCast(object_bytes));
    } else {
        const idx = v.g.vs_field_gimmickTemplateIndices()[obj.actorId];
        if (c.pc_gimmick_index_ok("vs_field_gimmickModelTemplates", 3, idx, obj.index) == 0) {
            psx.at(t, obj.index).* = null;
            return -2;
        }
        const ent: *v.D_800E8FB4_t = @ptrCast(@alignCast(psx.at(v.g.vs_field_gimmickModelTemplates(), idx).*.?));
        const counts: *align(1) ModelCounts = @ptrCast(&s1.boneCount);
        counts.* = @bitCast(ent.instanceFlags);
        s1.reserved4 = ent.instanceWord4;
        const temp_s0: c_int = ent.polygonCount;
        const after: *anyopaque = @ptrCast(@as([*]v.D_800E8FB4_t, @ptrCast(ent)) + 1);
        psx.put(&s1.model, c.vs_content_copyModelGeometry(null, after, ent.modelDataSize));

        if (psx.get(s1.model) == null) return -2;
        const header = psx.get(s1.model).?;
        const model: *align(1) v.vs_actors_ShpModel = @ptrCast(header);
        const modelBytes: [*]u8 = @ptrCast(model);
        const polygons = psx.at(modelBytes, model.polyOffset);

        var j: c_int = obj.actorId;
        if (j >= 6) {
            j = 5;
        }

        c.vs_content_offsetModelTextureCoordinates(
            polygons,
            temp_s0,
            1,
            @as(c_int, v.g.vs_field_gimmickPaletteParameters()[@intCast(j * 2)]),
            @as(c_int, v.g.vs_field_gimmickPaletteParameters()[@intCast(j * 2 + 1)]),
        );
    }

    const var_s0 = &s1.modelData.palette.reference;

    s1.slot = psx.conv(u8, obj.index);
    psx.setBits(&s1.modelData.object.info, "actorId", psx.conv(u3, obj.actorId));

    const src = @as([*]u8, @ptrCast(v.g.vs_field_gimmickPaletteColors())) + @as(usize, psx.getBits(&s1.modelData.object.info, "actorId")) *% 32;
    c.vs_main_memcpy(@ptrCast(var_s0), @ptrCast(src), @sizeOf(v.D_800F4538_t2));
    c.vs_main_loadClut(@ptrCast(var_s0), 0xD, @as(c_uint, s1.slot) *% 0x10, 0x10);

    s1.modelData.object.info.carrier = 0xFF;
    s1.parent = 0xFF;

    if (psx.getBits(&s1.modelData.object.info, "actorId") == 1) {
        s1.modelData.object.info.subtype = obj.asset.gimmickSubtype;
    }

    s1.baseColor = 0x808080;
    s1.scaleX = 0x40;
    s1.scaleY = 0x40;
    s1.scaleZ = 0x40;
    s1.mode = 0;
    s1.palettePulse.pulse.kind = 0;
    psx.setBits(s1, "unk8_0", 1);
    psx.setBits(s1, "unk8_1", 0);
    const placement: *align(1) const tile.TileTarget = @ptrCast(&obj.placement);
    const currentTile = @constCast(tile.gimmickTile(s1));
    currentTile.* = placement.*;
    currentTile.facing = 0;
    s1.positionX = psx.conv(i16, (@as(c_int, s1.tileX) << 7) +% 0x40);
    s1.positionZ = psx.conv(i16, (@as(c_int, s1.tileZ) << 7) +% 0x40);
    s1.positionY = psx.conv(i16, c.vs_field_sampleActorSupportHeight(@ptrCast(&s1.positionX), 0, 0, 1) -% (@as(c_int, obj.variant) << 7));
    _ = c.vs_field_setGimmickOrientation(@as(c_int, obj.index), @as(c_int, obj.material));
    c.vs_battle_aiAddAiTileOccupant(@ptrCast(s1));
    psx.setBits(&s1.modelData.object.info, "stackState", 0);

    if (@as(c_int, psx.getBits(&s1.modelData.object.info, "actorId")) > 4) {
        var j: c_int = 0;
        while (j < @as(c_int, obj.index)) : (j += 1) {
            const temp_a0 = psx.at(t, j).* orelse continue;
            if (@as(u32, @bitCast(tile.gimmickTile(temp_a0).*)) == @as(u32, @bitCast(currentTile.*)) and
                @as(c_int, temp_a0.positionY) == @as(c_int, s1.positionY) +% 0x80 and
                @as(c_int, psx.getBits(&temp_a0.modelData.object.info, "actorId")) > 4)
            {
                if (@as(c_int, psx.getBits(&temp_a0.modelData.object.info, "actorId")) !=
                    @as(c_int, psx.getBits(&s1.modelData.object.info, "actorId")))
                {
                    psx.setBits(&s1.modelData.object.info, "stackState", 1);
                } else {
                    psx.setBits(&s1.modelData.object.info, "stackState", 2);
                    s1.positionY = psx.conv(i16, @as(c_int, s1.positionY) -% 0x80);
                    c.vs_battle_aiAddAiTileOccupant(@ptrCast(s1));
                }
                break;
            }
        }
    }

    return 0;
}
