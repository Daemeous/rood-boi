//! Refreshes the action-dispatch state of each battle actor on the actor list
//! (pc/src/game/BATTLE/BATTLE.PRG/71618.c).
const common = @import("common");
const pad = @import("common").pad;
const psx = common.psx;
const v = @import("views_71618");
const c = @import("c_71618");

/// orig: vs_battle_aiUpdateActorDecisions (pc/src/game/BATTLE/BATTLE.PRG/71618.c)
/// Updates every listed actor's dispatch state: its distance to the target, or a reset of the state with its terrain.
pub fn vs_battle_aiUpdateActorDecisions() callconv(.c) void {
    const head: *v.vs_battle_actor = @ptrCast(v.g.vs_battle_actors()[0].?);
    var actor = psx.get(head.next);
    while (actor) |a| {
        // Per-actor state pointer: the scratchpad table at 0x1F80037C, indexed by actor id.
        const state: *v.vs_battle_aiState = @ptrCast(@alignCast(pad.aiState(a.id)));

        if (state.perceptionSkipped == 0 or state.partialPerception != 0) {
            const value = c.vs_core_elapsedFrameCounterTicks();
            if (v.g.vs_battle_aiFrameTickBudget().* < value) {
                c.vs_battle_aiIssueActorCommand(@ptrCast(state), 17);
            } else {
                @as(*c_int, @ptrCast(&pad.move.randomIncrement)).* = value;
                if (state.perceptionSkipped != 0 and state.partialPerception != 0) {
                    const height: c_int = blk: {
                        if (v.g.vs_battle_aiActorAiStates()[0]) |tail_raw| {
                            const tail: *v.vs_battle_aiState = @ptrCast(tail_raw);
                            const model: *v.actionDispatchModel = @ptrCast(v.g.vs_actors_actorRecords()[0].?);
                            if ((model.flags & 0x180000) != 0 and state.position.xyz[1] < model.position[1])
                                break :blk -%@as(c_int, tail.extent);
                            break :blk @as(c_int, tail.height);
                        }
                        break :blk -64;
                    };
                    state.tbl.t.distances[0] = psx.conv(u32, c.vs_core_mathSquaredDistanceWithHeightOffsets(
                        &state.position.xyz,
                        @ptrCast(&@as(*v.actionDispatchModel, @ptrCast(psx.get(head.model).?)).position),
                        @as(c_int, state.height),
                        height,
                    ));
                    _ = c.vs_battle_aiTryExecutePlannedActions(@ptrCast(state));
                } else {
                    state.movementTargetId = 16;
                    state.previous48.target48 = -1;
                    state.flagsC.word = 0;
                    state.flags0.word = 0;
                    state.flags4.word = 0;
                    state.flags8.word = 0;
            
                    // Rows of 32 cells, indexed unchecked as the C does (z * 32 + x: a tile byte past 31 reads on).
                    const cells: [*]u16 = @ptrCast(pad.nav.cells.?);
                    const terrain = psx.conv(c_int, cells[@as(usize, state.tile.b[2]) * 32 + state.tile.b[0]] & 15);
                    state.area = psx.conv(u8, terrain);
                    state.terrain132 = psx.conv(i8, terrain);
                    @as(*c_int, @ptrCast(&pad.move.cache.word)).* = 0;
                    // Merlose's own view of the navigation cells for her turn (mod/hooks.h)
                    const roomCells = pad.nav.cells;
                    if (comptime @hasDecl(c, "vs_mod_aiCells")) pad.nav.cells = @ptrCast(@alignCast(c.vs_mod_aiCells(a.id, @ptrCast(roomCells))));
                    defer pad.nav.cells = roomCells;
                    c.vs_battle_aiDispatchMovementBehavior(@ptrCast(state));
                    c.vs_battle_aiUpdateActorLocomotionMode(@ptrCast(state));
                }
            }
        }
        actor = psx.get(a.next);
    }
}
