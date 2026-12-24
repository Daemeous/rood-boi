//! Loads a GIM image set (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

// The snapshot follows vs_render_gimLayers through the same typed view as the game.
export const pc_snapshot_gim_layout: extern struct { size: usize, data: usize, queue: usize } = .{
    .size = 3 * @sizeOf(v.gim_t),
    .data = @offsetOf(v.gim_t, "data"),
    .queue = @offsetOf(v.gim_t, "cdQueueSlot"),
};

/// orig: vs_battle_loadGim (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Once (vs_render_gimLayers null): three image records for GIM `id` (palette arg1), a heap buffer of its size and a CD read of its file (_gimFiles) into the buffer.
pub fn loadGim(id: c_int, palette: c_int) callconv(.c) void {
    comptime {
        _ = &pc_snapshot_gim_layout;
    }
    if (v.g.vs_render_gimLayers().* == null) {
        var gim: [*]v.gim_t = @ptrCast(@alignCast(c.vs_main_allocHeapR(@sizeOf(v.gim_t) * 3).?));
        v.g.vs_render_gimLayers().* = &gim[0];
        const file = psx.at(v.g._gimFiles(), id);
        psx.put(&gim[0].data, @as(?*u16, @ptrCast(@alignCast(c.vs_main_allocHeapR(psx.conv(c_uint, file.size))))));
        var i: c_int = 0;
        while (i < 3) : (i += 1) { // i < 3
            @as(*u16, @ptrCast(&gim[0])).* = 0;
            psx.setBits(&gim[0], "loading", 1);
            psx.setBits(&gim[0], "loadState", 1);
            gim[0].vramSlot = psx.conv(u8, palette);
            gim[0].brightness = 0x80;
            gim[0].id = psx.conv(i16, id);
            gim[0].x = 0;
            gim[0].y = 0;
            gim[0].scale = 0x1000;
            gim += 1;
        }
        const first = v.g.vs_render_gimLayers().*.?;
        psx.put(&first.cdQueueSlot, @as(?*v.vs_main_CdQueueSlot, @ptrCast(c.vs_main_allocateAssetSlot(file.asset, file.size))));
        c.vs_main_cdEnqueue(@ptrCast(@alignCast(psx.get(first.cdQueueSlot))), psx.get(first.data));
    }
}
