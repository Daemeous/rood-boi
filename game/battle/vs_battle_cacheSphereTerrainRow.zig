//! Fills one row of the 9x9 height and collision grid around the character
//! (pc/src/game/BATTLE/BATTLE.PRG/58578.c).
const objectInfo = @import("gimmick_object_info.zig").objectInfo;
const psx = @import("common").psx;
const v = @import("views_58578");
const c = @import("c_58578");

/// orig: vs_battle_cacheSphereTerrainRow (pc/src/game/BATTLE/BATTLE.PRG/58578.c)
/// Recomputes grid row `row` (0..8) of the height and collision tables from the map around `position`.
pub fn vs_battle_cacheSphereTerrainRow(position: [*c]c_ushort, row: c_uint) callconv(.c) void {
    if (row >= 9) {
        return;
    }
    // The original calls libc memset (it is built -fno-builtin): keep the call.
    const memset = @extern(*const fn (?*anyopaque, c_int, usize) callconv(.c) ?*anyopaque, .{ .name = "memset" });
    _ = memset(@ptrCast(&v.g.vs_battle_targetSphere().*.?.cellKinds[row *% 9]), 0, 9);

    const dims: c_int = c._getCollisionMapDimensions(0);
    const width: c_int = (dims & 0xFFFF) >> 4;
    const height: c_int = dims >> 20;

    var column: c_int = 0;
    while (column < 9) : (column +%= 1) {
        const cell: usize = @as(usize, row *% 9 +% psx.conv(c_uint, column));

        const baseX: c_int = @as(c_int, psx.conv(i16, position[0])) >> 7;
        const tileX: c_int = column -% 4;
        const x: c_int = baseX +% tileX;
        const baseZ: c_int = @as(c_int, psx.conv(i16, position[2])) >> 7;
        const tileZ: c_int = psx.conv(c_int, row -% 4);
        const z: c_int = baseZ +% tileZ;

        var value: c_int = 0x10000;
        const inside = (psx.conv(c_uint, x) < psx.conv(c_uint, width)) and (psx.conv(c_uint, z) < psx.conv(c_uint, height));
        // (a room without cells: every place is as one outside the map)
        if (if (inside) c.vs_field_collisionCellAt(psx.conv(c_uint, x), psx.conv(c_uint, z), 0) else null) |found| {
            const room: *v._mpdRoomSection3 = @ptrCast(found);

            if (((@as(c_int, psx.getBits(room, "unk0_5")) >> 1) & 1) != 0) {
                value = @bitCast(@as(c_uint, 0xF0800000));
                v.g.vs_battle_targetSphere().*.?.cellKinds[cell] = 0;
            } else if (@as(c_int, psx.getBits(room, "passability")) < 5 or ((@as(c_int, psx.getBits(room, "occlusionAndFloorFlags")) >> 1) != 0)) {
                var offset: c_int = 0;
                _ = c.vs_field_measureTileStack(x, z, &offset);
                if (offset != 0) {
                    const p = psx.at(v.g.vs_field_gimmickInstances(), c.vs_field_findTopGimmickAtTile(x, z, 0)).*.?;
                    if (@as(c_int, objectInfo(p).flags.objectId) < 2) {
                        value = 0;
                        offset +%= 0x20;
                    } else {
                        offset +%= 0x10;
                    }
                }

                const sx: c_int = x << 7;
                const sz: c_int = z << 7;
                var low: c_int = 0x4000;
                var high: c_int = -0x4000;
                var top: c_int = -0x4000;
                var dz: c_int = 0;
                while (dz < 0x80) : (dz +%= 0x20) {
                    var dx: c_int = 0;
                    while (dx < 0x80) : (dx +%= 0x20) {
                        const height2: c_int = c.vs_field_floorAndCeilingHeightsAt(sx +% dx, sz +% dz);
                        var t: c_int = (height2 << 17) >> 17;
                        t +%= offset;
                        if (t < low) {
                            low = t;
                        }
                        if (high < t) {
                            high = t;
                        }
                        t = (height2 << 1) >> 17;
                        if (top < t) {
                            top = t;
                        }
                    }
                }

                if (value != 0) {
                    value = @as(c_int, @intFromBool(low == high));
                }
                if (psx.conv(c_uint, @as(c_int, psx.getBits(room, "passability")) -% 1) < 4) {
                    low = high;
                    v.g.vs_battle_targetSphere().*.?.cellKinds[cell] = psx.conv(u8, @as(c_int, psx.getBits(room, "passability")) *% 6);
                }
                value |= ((top +% 0x30) << 17) | ((low & 0x7FFF) << 2);
            }
        }
        v.g.vs_battle_targetSphere().*.?.cellValues[cell] = value;
    }
}
