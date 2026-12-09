//! Per-frame actor navigation update (D2: 7C7E0.s; oracle pc/src/actor_update.c).
const fixed_angle = @import("common").fixed_angle;
const ai = @import("views_71618");
const actor_words = @import("../actor_words.zig");
const nav_grid = @import("../nav_grid.zig");
const RoomTiles = nav_grid.RoomTiles;
const c = @import("c_actor_update");
const v = @import("views_actor_update");
const psx = @import("common").psx;
const pad = @import("common").pad;

/// orig: route_target (pc/src/actor_update.c)
/// Aims an actor state at its target (word 0x160): the state of an actor
/// with byte 0x19B set continues in pc_route_continuation; otherwise the
/// target tile and its 128-unit tile are stored and the actor turns towards
/// it (vs_battle_aiUpdateNavigationAreaMovement).
fn routeTarget(state: *ai.vs_battle_aiState) void {
    if (state.gate != 0) {
        c.pc_route_continuation(state, @truncate(@intFromPtr(state)));
        return;
    }
    const target = state.scriptedTargetXZ;
    const x = target & 65535;
    const z = target >> 16;
    state.moveX = @bitCast(x);
    state.moveZ = @bitCast(z);
    state.destination168.destination = (x >> 7) | ((z >> 7) << 16);
    const angle = fixed_angle.atan2Angle(@as(c_int, @bitCast(x)) -% state.position.xyz[0], @as(c_int, @bitCast(z)) -% state.position.xyz[2]);
    c.vs_battle_aiUpdateNavigationAreaMovement(state, angle);
}

/// orig: vs_battle_aiUpdateActorNavigationOverrides (pc/src/actor_update.c)
/// Updates every linked actor that is not flagged 0xC0: refreshes the
/// movement frame, then for each actor with an AI state (found through the
/// navigation table) counts down its timers, copies the actor
/// model's tile and position into the state, and either aims it at its
/// target (idle and far), retargets a moving one that left its tile, or
/// updates it and releases its route.
pub fn updateActorNavigation() callconv(.c) void {
    c.vs_battle_aiCacheActorAiWorkingState();
    var actor: ?*ai.vs_battle_actor = @ptrCast(@alignCast(v.g.vs_battle_actors()[0]));
    var visited: c_uint = 0;
    while (actor) |a| : (actor = @ptrCast(a.next)) {
        visited +%= 1;
        if (visited > 17) c.pc_unimplemented("actor navigation list cycle");
        if (a.commandState & 0xc0 != 0) continue;
        const id: c_uint = @bitCast(a.id);
        if (id >= 17) c.pc_unimplemented("actor navigation index");
        const base: ?*align(4) ai.vs_battle_aiState = @ptrCast(@alignCast(pad.aiState(id)));
        const route = if (base) |state| state.route else null;
        pad.move.randomIncrement = @bitCast(c.vs_core_elapsedFrameCounterTicks());
        const state = route orelse continue;
        state.waitTimer = 0;
        const countdown = &state.timer156;
        if (countdown.* != 0) countdown.* -%= 1;
        const flags = state.movementFlags.raw;
        var steps = (flags >> 5) & 127;
        if (steps != 0) steps -%= 1;
        state.flags4.b[2] = 1;
        state.flags0.b[1] = 0;
        state.movementTargetId = 16;
        state.flags0.b[2] = 0;
        state.flags0.b[3] = 0;
        state.movementFlags.raw = (flags & ~@as(c_uint, 0xfe0)) | (steps << 5);
        const model = v.g.vs_actors_actorRecords()[id];
        if (model == null) c.pc_unimplemented("actor navigation model missing");
        const body = actor_words.body(model.?);
        const tile = actor_words.tileWord(body);
        var x = actor_words.positionWord(body);
        var z = actor_words.depthWord(body);
        state.tile.raw = tile;
        state.position.step.raw = x;
        state.position.word[1] = @bitCast(z);
        const tile_x: u8 = body.currentTileX;
        const tile_z: u8 = body.currentTileZ;
        if (@as(c_uint, tile_z) * 32 + tile_x >= 1024) c.pc_unimplemented("actor navigation tile outside grid");
        const ground: c_uint = nav_grid.cell(RoomTiles.flags().*.?, tile_x, tile_z).* & 15;
        x &= 65535;
        z &= 65535;
        state.finePositionXZ = (x >> 6) | ((z >> 6) << 16);
        state.area = @truncate(ground);
        state.terrain132 = @bitCast(@as(u8, @truncate(ground)));
        pad.move.cache.word = 0;
        const target = state.scriptedTargetXZ;
        if (state.locomotionMode == 0) {
            if (c.vs_core_mathSquaredVectorLength(@bitCast((target & 65535) -% x), 0, @bitCast((target >> 16) -% z)) >= 1024) {
                routeTarget(state);
                continue;
            }
        } else if ((state.destination168.destination & 0xff00ff) != (tile & 0xff00ff)) {
            state.destination168.destination = ((target & 65535) >> 7) | ((target >> 23) << 16);
            c.vs_battle_aiDispatchAiLocomotionMode(state, 0, 0);
            continue;
        }
        c.vs_battle_aiIssueActorCommand(state, 0);
        c.vs_battle_aiFreeActorNavigationOverride(state.id);
    }
    c.vs_battle_aiSaveMovementRandomState();
}
