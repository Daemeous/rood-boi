//! An effect command: vs_render_transformActorColors on every effect target at its frame (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_tickOtherActorColourTrack (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// At the command's frame: vs_render_transformActorColors for each of vs_effects_actionRequest's otherCount targets whose vs_actors_actorStateFlags has bit 1, then the next command; else 1.
pub fn vs_effects_tickOtherActorColourTrack(script: ?*v.vs_effects_EffectInstance, cmd_arg: ?*v.func_800D5780_t) callconv(.c) c_int {
    const cmd = cmd_arg.?;
    const entry: *v.func_800D6310_t = @ptrCast(psx.at(@as([*]u32, @ptrCast(psx.get(cmd.keys).?)), @as(c_int, cmd.keyIndex) *% 2));
    if (entry.frame == psx.get(script.?.context.timeline).?.frame) {
        const request = v.g.vs_effects_actionRequest();
        var i: c_int = 0;
        while (i < request.otherCount) : (i += 1) { // i < a u8 count
            const target: c_int = psx.at(&request.others, i).*; // others[16]: the count is not checked
            if ((c.vs_actors_actorStateFlags(target) & 2) != 0) {
                c.vs_render_transformActorColors(entry.mode, entry.duration, psx.at(&request.others, i).*, psx.conv(c_short, @as(c_int, entry.red) - 0x80), psx.conv(c_short, @as(c_int, entry.green) - 0x80), psx.conv(c_short, @as(c_int, entry.blue) - 0x80));
            }
        }
        return c.vs_effects_advanceTimelineKey(@ptrCast(cmd));
    }
    return 1;
}
