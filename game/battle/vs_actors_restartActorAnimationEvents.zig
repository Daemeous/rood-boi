//! An actor's animation reset: catches up the root motion of its current
//! animation's opening frame (pc/src/game/BATTLE/BATTLE.PRG/44F14.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_44F14");
const c = @import("c_44F14");
const AnimationTable = @import("views_40564").func_800AD494_t;

const EventHeader = extern struct {
    poseHeader: [2]u16,
    eventOffset: u16,
};

/// vs_actors_findActorAnimationHeader: the animation's sequence word and its header (no prototype
/// in the unit that takes the actor view).
const LoadAnimFn = *const fn (*v.D_800F4538_t, c_int, *?*align(1) const EventHeader) callconv(.c) ?*align(1) AnimationTable;
/// (A function, not a module-level pointer constant: that would be a relocated data slot in the engine library.)
inline fn loadAnimation() LoadAnimFn {
    return @extern(LoadAnimFn, .{ .name = "vs_actors_findActorAnimationHeader" });
}

/// The C calls vs_actors_runAnimationEvents through `(void (*)())` with a fourth argument
/// the decoder ignores (it reads state->eventScript itself).
const DecodeFn = *const fn (*v.D_800F4538_t, *v.D_800F4538_unkC54, c_int, *u8) callconv(.c) void;
/// (A function, not a module-level pointer constant: that would be a relocated data slot in the engine library.)
inline fn decode() DecodeFn {
    return @extern(DecodeFn, .{ .name = "vs_actors_runAnimationEvents" });
}

/// orig: vs_actors_restartActorAnimationEvents (pc/src/game/BATTLE/BATTLE.PRG/44F14.c)
/// Points the actor's decoder (unk704) at the first op of its animation's
/// sequence (an 0xFF escape takes a second count byte) and runs it once in
/// mode 2. With no sequence loaded (PC guard) it logs that once and returns.
pub fn vs_actors_restartActorAnimationEvents(arg0: ?*v.D_800F4538_t) callconv(.c) void {
    const actor = arg0.?;
    var header: ?*align(1) const EventHeader = undefined;
    const table = loadAnimation()(actor, @as(c_int, actor.animationId), &header);
    if (table == null or header == null) {
        // The C's block-scope `static int reported` (globalised by the build).
        const reported = v.g.func_800AE47C__reported();
        const before = reported.*;
        reported.* = before +% 1;
        if (before == 0) {
            var line: [96]u8 = undefined;
            _ = c.sprintf(&line, "[actor] slot %d: animation %d has no sequence loaded",
                @as(c_int, actor.instance.slot), @as(c_int, actor.animationId));
            c.pc_log(&line);
        }
        return;
    }
    const bytes: [*]u8 = @ptrCast(table.?);
    const sequence = bytes + table.?.dataOffset;
    const op = sequence + header.?.eventOffset;

    var count: c_int = op[0];
    var next = op + 1;
    if (count == 0xFF) {
        next = op + 2;
        count = @as(c_int, op[1]) + 0xFF;
    }

    actor.blendPose.nextEventFrame = psx.conv(u16, count);
    psx.put(&actor.blendPose.eventScript, next);

    decode()(actor, &actor.blendPose, 2, &next[0]);
}
