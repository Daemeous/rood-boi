//! Clears each battle actor's evaluation state, runs the choice passes and acts on the results (pc/src/game/BATTLE/BATTLE.PRG/74088.c).
const psx = @import("common").psx;
const v = @import("views_74088");
const c = @import("c_74088");

const PlanningWorkspace = extern struct {
    simulation: v.func_800DEEA4_t,
    simulationEntries: [0x9cc - @sizeOf(v.func_800DEEA4_t)]u8,
    passCandidates: [3][16]v.actionCandidateEntry,
    candidateExclusions: [16][256]u8,
    fallbackCandidates: [16]v.actionCandidateEntry,
};

comptime {
    const std = @import("std");
    std.debug.assert(@offsetOf(PlanningWorkspace, "passCandidates") == 0x9cc);
    std.debug.assert(@offsetOf(PlanningWorkspace, "candidateExclusions") == 0xd8c);
    std.debug.assert(@offsetOf(PlanningWorkspace, "fallbackCandidates") == 0x1d8c);
    std.debug.assert(@sizeOf(PlanningWorkspace) == 0x1ecc);
}

const VoidPtrFn = *const fn (?*anyopaque) callconv(.c) void;
/// (A function, not a module-level pointer constant: that would be a relocated data slot in the engine library.)
inline fn planStateFn() VoidPtrFn {
    return @extern(VoidPtrFn, .{ .name = "vs_battle_aiBuildActorActionPlan" });
}
/// (A function, not a module-level pointer constant: that would be a relocated data slot in the engine library.)
inline fn actionEvaluatedFn() VoidPtrFn {
    return @extern(VoidPtrFn, .{ .name = "vs_battle_aiResetActorAwarenessIndicator" });
}
/// (A function, not a module-level pointer constant: that would be a relocated data slot in the engine library.)
inline fn choiceStateFn() VoidPtrFn {
    return @extern(VoidPtrFn, .{ .name = "vs_battle_aiSelectFallbackAction" });
}

/// orig: vs_battle_aiRebuildActorActionPlans (pc/src/game/BATTLE/BATTLE.PRG/74088.c)
/// Runs one action evaluation pass over the battle actors, with the context's actor as the chooser.
pub fn vs_battle_aiRebuildActorActionPlans(arg0: ?*anyopaque) callconv(.c) c_int {
    const context: ?*align(1) v.actorEvaluationContext = @ptrCast(arg0);

    v.g.vs_battle_aiRoomAiState().*.?.readinessLevel = 0;
    const heap: ?*PlanningWorkspace = @ptrCast(@alignCast(@import("common").heap.newR(c, PlanningWorkspace)));
    v.g.vs_battle_aiPlanningWorkspace().* = @ptrCast(heap);
    // The interior bindings retain their offsets on allocation failure.
    const workspace: *allowzero PlanningWorkspace = @ptrCast(heap);
    psx.Global(?*anyopaque, "vs_battle_aiPlanningPassCandidates").ptr().* = @ptrCast(&workspace.passCandidates);
    psx.Global(?[*][256]u8, "vs_battle_aiCandidateExclusions").ptr().* = &workspace.candidateExclusions;
    psx.Global(?*v.actionCandidateEntry, "vs_battle_aiFallbackCandidates").ptr().* = @ptrCast(&workspace.fallbackCandidates);

    if (v.g.vs_battle_aiPlanningWorkspace().* != null) {
        c.vs_battle_aiReconcileCompletedActionPlan(@ptrCast(@alignCast(arg0)));

        var actor: ?*v.vs_battle_actor = @ptrCast(v.g.vs_battle_actors()[0]);
        while (actor) |a| : (actor = psx.get(a.next)) {
            const state: *v.vs_battle_aiState = @ptrCast(psx.at(v.g.vs_battle_aiActorAiStates(), a.id).*.?);
            state.bE8 = 0;
            state.bE7 = 0;
            state.waitTimer = 0;
            const stats = psx.get(a.stats).?;
            c.vs_battle_aiSetActorVerticalMovementSteps(@as(c_int, state.id), @as(c_int, stats.walkSpeed), @as(c_int, stats.runSpeed));
            choiceStateFn()(@ptrCast(state));
            if (context) |ctx| {
                if (ctx.f44 == 0 and ctx.id == state.id) state.timer = 0;
            }
        }

        c.vs_battle_aiApplyActionRelationshipChanges(@ptrCast(@alignCast(arg0)));

        actor = @ptrCast(v.g.vs_battle_actors()[0]);
        while (actor) |a| : (actor = psx.get(a.next)) {
            const state: *v.vs_battle_aiState = @ptrCast(psx.at(v.g.vs_battle_aiActorAiStates(), a.id).*.?);
            state.dead = @as(u8, @intFromBool(psx.get(a.stats).?.currentHP == 0));
        }

        actor = @ptrCast(v.g.vs_battle_actors()[0]);
        while (actor) |a| : (actor = psx.get(a.next)) {
            const state: *v.vs_battle_aiState = @ptrCast(psx.at(v.g.vs_battle_aiActorAiStates(), a.id).*.?);
            planStateFn()(@ptrCast(state));
            if (state.flag13 != 0) {
                if ((a.commandState & 32) != 0) {
                    actionEvaluatedFn()(@ptrCast(state));
                } else {
                    c.vs_battle_aiSetActorAwarenessIndicator(@as(c_int, state.id), 128);
                }
            }
        }

        v.g.vs_battle_aiRoomAiState().*.?.readinessLevel = 0;
        if (v.g.vs_battle_aiPlanningWorkspace().*) |block| c.vs_main_freeHeapR(block);
    }
    return 0;
}
