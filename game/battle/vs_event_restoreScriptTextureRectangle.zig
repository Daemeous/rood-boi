//! Draws the move packet at the head of the scratchpad's packet slot and advances the slot past it (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");
const c = @import("c_40564");
const model_images = @import("model_images.zig");

/// orig: vs_event_restoreScriptTextureRectangle (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Sets up a 18x36 move packet at (470, 384), draws it to (16, 400), and advances the packet slot past it.
pub fn vs_event_restoreScriptTextureRectangle() callconv(.c) void {
    var sp10: v.RECT = .{ .x = 470, .y = 384, .w = 18, .h = 36 };

    const temp_s0: [*c]c.DR_MOVE = @ptrCast(@alignCast(common.scratch.get().nextPrim));

    // ROOD_PC: (16, 400) lies in actor slot 0's texture (its rows 16-51): written into the image where it lies, or into its kept texels
    // when it is parked (model_images.zig)
    const to = model_images.follow(.model, 0, 16, 400).?;
    if (!model_images.move(.model, 0, @ptrCast(temp_s0), @ptrCast(&sp10), to.x, to.y)) return;

    // One DR_MOVE past the packet.
    common.scratch.get().nextPrim = temp_s0 + 1;
}
