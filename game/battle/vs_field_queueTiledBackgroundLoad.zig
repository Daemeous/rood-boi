//! Queues the room's section-10 CD files into heap blocks (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

const BackgroundSection = extern struct {
    texturePageCount: u16,
    beforeTextureFile: [0x3E]u8,
    textureFile: v.vs_main_CdFile,
    beforeLayoutFile: [0x44 - @sizeOf(v.vs_main_CdFile)]u8,
    layoutFile: v.vs_main_CdFile,

    comptime {
        @import("std").debug.assert(@offsetOf(@This(), "textureFile") == 0x40);
        @import("std").debug.assert(@offsetOf(@This(), "layoutFile") == 0x84);
    }
};

/// orig: vs_field_queueTiledBackgroundLoad (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Queues the room's two section-10 CD files into fresh heap blocks; returns 1 when queued, 0 otherwise.
pub fn vs_field_queueTiledBackgroundLoad(arg0: c_int) callconv(.c) c_int {
    const section: ?*BackgroundSection = @ptrCast(@alignCast(psx.get(v.g.vs_battle_roomData().section10)));
    v.g.vs_field_legacyBackgroundTexturePage().* = psx.conv(u8, arg0);
    if (section) |background| {
        v.g.vs_field_legacyBackgroundTextureReservationId().* = psx.conv(i16, background.texturePageCount);
        if (c.vs_render_reserveTexturePages(psx.conv(c_uint, v.g.vs_field_legacyBackgroundTexturePage().*), psx.conv(c_uint, v.g.vs_field_legacyBackgroundTextureReservationId().*), 5) != 0) {
            const new_var: c_int = 0x800;
            const temp_s2 = &background.textureFile;
            const temp_s3 = &background.layoutFile;
            var var_a0: c_int = temp_s2.size;
            var var_s0: c_int = temp_s3.size;
            if ((var_a0 & 0x7FF) != 0) {
                var_a0 = (var_a0 +% new_var) -% (var_a0 & 0x7FF);
            }
            if ((var_s0 & 0x7FF) != 0) {
                var_s0 = (var_s0 +% new_var) -% (var_s0 & 0x7FF);
            }
            const heap0: ?*align(4) anyopaque = @alignCast(c.vs_main_allocHeapR(psx.conv(c_uint, var_a0)));
            v.g.vs_field_legacyBackgroundTimBuffer().* = @ptrCast(heap0);
            const heap1: ?*align(4) anyopaque = @alignCast(c.vs_main_allocHeapR(psx.conv(c_uint, var_s0)));
            v.g.vs_field_loadedBackgroundLayout().* = @ptrCast(heap1);
            if (v.g.vs_field_legacyBackgroundTimBuffer().* == null or v.g.vs_field_loadedBackgroundLayout().* == null) {
                return 0;
            }
            var textureFile: v.vs_main_DataFile = undefined;
            var layoutFile: v.vs_main_DataFile = undefined;
            c.vs_main_dataFileOf(psx.cptr(c.vs_main_CdFile, temp_s2), psx.cptr(c.vs_main_DataFile, &textureFile));
            c.vs_main_dataFileOf(psx.cptr(c.vs_main_CdFile, temp_s3), psx.cptr(c.vs_main_DataFile, &layoutFile));
            v.g.vs_field_backgroundTextureDiscRequest().* = @ptrCast(c.vs_main_allocateDataSlot(psx.cptr(c.vs_main_DataFile, &textureFile)));
            v.g.vs_field_backgroundLayoutDiscRequest().* = @ptrCast(c.vs_main_allocateDataSlot(psx.cptr(c.vs_main_DataFile, &layoutFile)));
            c.vs_main_cdEnqueue(@ptrCast(v.g.vs_field_backgroundTextureDiscRequest().*), @ptrCast(v.g.vs_field_legacyBackgroundTimBuffer().*));
            c.vs_main_cdEnqueue(@ptrCast(v.g.vs_field_backgroundLayoutDiscRequest().*), @ptrCast(v.g.vs_field_loadedBackgroundLayout().*));
            return 1;
        }
    }
    v.g.vs_field_backgroundTextureDiscRequest().* = null;
    v.g.vs_field_backgroundLayoutDiscRequest().* = null;
    return 0;
}
