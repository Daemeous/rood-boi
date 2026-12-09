//! Points the battle's pending effect request at a target actor and queues the effect (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const std = @import("std");
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_triggerActorTrap (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Fills the battle request for the target actor's limb and queues effect `arg0.unk6 + 6` from `arg1`'s position.
pub fn vs_field_triggerActorTrap(arg0: ?*v._mpdRoomSectionA, arg1: ?*v.func_8006EBF8_t, targetActor: c_int) callconv(.c) void {
    var sp10: v.func_800CF0E8_t = std.mem.zeroes(v.func_800CF0E8_t);

    v.g.vs_battle_actionState().*.?.selection.primaryTarget.unk40 = 3;
    v.g.vs_battle_actionState().*.?.selection.targetCount = 1;
    v.g.vs_battle_actionState().*.?.selection.targets[0].unk40 = 0;
    v.g.vs_battle_actionState().*.?.selection.targets[0].target.targetActor = psx.conv(u8, targetActor);
    const actor = psx.get(psx.at(v.g.vs_battle_actors(), targetActor).*.?.stats).?;
    v.g.vs_battle_actionState().*.?.selection.targets[0].target.targetLimb = psx.conv(i8, psx.getBits(actor, "defaultTargetLimb"));
    v.g.vs_battle_actionState().*.?.chainStep = 1;
    v.g.vs_battle_actionState().*.?.queueIndex = 0;
    v.g.vs_battle_actionState().*.?.rangeOrigin.vx = arg1.?.location.position.vx;
    v.g.vs_battle_actionState().*.?.rangeOrigin.vy = arg1.?.location.position.vy;
    v.g.vs_battle_actionState().*.?.rangeOrigin.vz = arg1.?.location.position.vz;
    c.vs_battle_resolveActionTargets(
        @as(c_int, arg0.?.trigger.kind) +% 6,
        @ptrCast(&v.g.vs_battle_actionState().*.?.queue[0]),
        @ptrCast(&v.g.vs_battle_actionState().*.?.selection),
        1,
    );
    sp10.effectId = psx.conv(u16, @as(c_int, arg0.?.trigger.kind) +% 6);
    sp10.sourceType = 5;
    sp10.firstTargetType = 4;
    sp10.count = 1;
    sp10.otherCount = 0;
    sp10.firstTargetValueLow.u8[0] = psx.conv(u8, targetActor);
    sp10.firstTargetValueHigh.u8[0] = 0xFD;
    _ = c.vs_effects_beginSecondaryEffects(psx.cptr(c.func_800CF0E8_t, &sp10), 0);
}
