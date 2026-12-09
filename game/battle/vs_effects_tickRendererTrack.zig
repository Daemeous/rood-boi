//! An effect command: starts an effect renderer at its frame (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_tickRendererTrack (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// At the command's frame: vs_effects_attachEffectRenderer(script, the renderer it names, its parameters), then the next command; else 1.
pub fn vs_effects_tickRendererTrack(script: ?*v.vs_effects_EffectInstance, cmd_arg: ?*v.func_800D5780_t) callconv(.c) c_int {
    const cmd = cmd_arg.?;
    const keys: [*c]align(1) v.func_800D5D74_t = @ptrCast(psx.get(cmd.keys));
    // The byte displacement in the original zero-extends even a negative index.
    const index = psx.conv(u32, @as(c_int, cmd.keyIndex) *% @sizeOf(v.func_800D5D74_t)) / @sizeOf(v.func_800D5D74_t);
    const entry = psx.at(keys, index);
    if (@as(c_int, psx.getBits(entry, "frame")) == psx.get(script.?.context.timeline).?.frame) {
        const renderer = v.g.vs_battle_effectRenderers()[psx.getBits(entry, "effectRenderer")];
        const params = (@as(c_int, psx.getBits(entry, "parameterLow")) +% @as(c_int, psx.getBits(entry, "parameterMiddle")) *% 256) | (@as(c_int, entry.parameterHigh) << 0x10);
        _ = c.vs_effects_attachEffectRenderer(@ptrCast(script), @ptrCast(renderer), params);
        return c.vs_effects_advanceTimelineKey(@ptrCast(cmd));
    }
    return 1;
}
