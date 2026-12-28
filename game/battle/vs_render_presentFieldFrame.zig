//! Frame end for the battle overlay: flips the frame buffer, presents the frame and flushes text (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

pub fn prepare() void {
    v.g.vs_main_frameBuf().* = @intFromBool(v.g.vs_main_frameBuf().* == 0);
    _ = c.vs_main_getRand(0);
    common.gte.setProjectionOrigin(160, 112);
}

// Resolve host drawing hooks after the field wait.
pub noinline fn draw(otag: [*c]c_uint) void {
    c.vs_main_showFrame(v.g.vs_main_frameBuf().*);
    c.vs_main_commitClut();

    // ROOD_PC: HUD panels drawn into the ordering table (pc/src/hud).
    const HudPanels = *const fn (?*anyopaque) callconv(.c) void;
    if (psx.weak(HudPanels, "pc_hud_panels_classic")) |hud| hud(@ptrCast(otag));

    c.pc_field_frame_draw(otag);

    const SubmitUI = *const fn () callconv(.c) void;
    if (psx.weak(SubmitUI, "pc_frame_ui_submit")) |submit| submit();

    // ROOD_PC: frame-complete notification to the host.
    c.pc_battle_frame_complete();
}
