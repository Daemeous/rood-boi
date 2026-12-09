//! An effect command: vs_render_transformBackgroundColors at its frame (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_tickBackgroundColourTrack (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// At the key's frame, apply its RGB offsets and duration with vs_render_transformBackgroundColors, then advance.
pub fn vs_effects_tickBackgroundColourTrack(script: ?*v.vs_effects_EffectInstance, cmd_arg: ?*v.func_800D5780_t) callconv(.c) c_int {
    const cmd = cmd_arg.?;
    const entry: *v.func_800D6310_t = @ptrCast(psx.at(@as([*]u32, @ptrCast(psx.get(cmd.keys).?)), @as(c_int, cmd.keyIndex) *% 2));
    if (entry.frame == psx.get(script.?.context.timeline).?.frame) {
        c.vs_render_transformBackgroundColors(entry.mode, entry.duration, psx.conv(c_short, @as(c_int, entry.red) - 0x80), psx.conv(c_short, @as(c_int, entry.green) - 0x80), psx.conv(c_short, @as(c_int, entry.blue) - 0x80));
        return c.vs_effects_advanceTimelineKey(@ptrCast(cmd));
    }
    return 1;
}
