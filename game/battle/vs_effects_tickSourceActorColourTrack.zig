//! An effect command: vs_render_transformActorColors on the script's actor at its frame (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_tickSourceActorColourTrack (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// At the command's frame, for a kind-4 unkC target whose vs_actors_actorStateFlags has bit 1: vs_render_transformActorColors; then the next command; else 1.
pub fn vs_effects_tickSourceActorColourTrack(script_arg: ?*v.vs_effects_EffectInstance, cmd_arg: ?*v.func_800D5780_t) callconv(.c) c_int {
    const script = script_arg.?;
    const cmd = cmd_arg.?;
    const entry: *v.func_800D6310_t = @ptrCast(psx.at(@as([*]u32, @ptrCast(psx.get(cmd.keys).?)), @as(c_int, cmd.keyIndex) *% 2));
    if (entry.frame == psx.get(script.context.timeline).?.frame) {
        if (script.context.emitFrom.type == 4 and (c.vs_actors_actorStateFlags(@as(c_int, psx.conv(u8, script.context.emitFrom.value.actor.actorWord))) & 2) != 0) {
            c.vs_render_transformActorColors(entry.mode, entry.duration, @as(c_int, psx.conv(u8, script.context.emitFrom.value.actor.actorWord)), psx.conv(c_short, @as(c_int, entry.red) - 0x80), psx.conv(c_short, @as(c_int, entry.green) - 0x80), psx.conv(c_short, @as(c_int, entry.blue) - 0x80));
        }
        return c.vs_effects_advanceTimelineKey(@ptrCast(cmd));
    }
    return 1;
}
