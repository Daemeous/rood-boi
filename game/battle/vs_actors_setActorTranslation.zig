//! Moves battle actor `slot` by a step vector, or sets its move counter (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");
const c = @import("c_40564");

/// PC (analog_move.c): where an eased move began, what it covers and how many ticks it takes, so that the actor can be drawn where a
/// uniform move would have it (the game's own position is truncated to whole units at every tick). 0 frames: no eased move.
const EaseFn = *const fn (c_int, *const [3]c_int, *const [3]c_int, c_int) callconv(.c) void;
fn easeStarted(slot: c_int, actor: *v.D_800F4538_t, s: *const v.SVECTOR, frames: c_int) void {
    const f = psx.weak(EaseFn, "pc_actor_ease_started") orelse return;
    const position = [3]c_int{ @as(c_int, actor.instance.position.vx), @as(c_int, actor.instance.position.vy), @as(c_int, actor.instance.position.vz) };
    const delta = [3]c_int{ @as(c_int, s.vx), @as(c_int, s.vy), @as(c_int, s.vz) };
    f(slot, &position, &delta, frames);
}

/// orig: vs_actors_setActorTranslation (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Adds `step` to actor `slot`'s position (mode 0), or sets its move count (mode -1 derives it from the velocity's length).
pub fn vs_actors_setActorTranslation(slot: c_int, step: ?*v.SVECTOR, mode: c_int) callconv(.c) void {
    const actor: *v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), slot).* orelse return;
    const s = step.?;
    actor.instance.rootMotion.vx = s.vx;
    actor.instance.rootMotion.vy = s.vy;
    actor.instance.rootMotion.vz = s.vz;

    if (mode == 0) {
        actor.instance.translationFrames = 0;
        easeStarted(slot, actor, s, 0);
        applyMove(actor, s);
        return;
    }

    if (mode == -1) {
        var temp: c_int = @as(c_int, actor.instance.rootMotion.vx);
        temp = temp *% temp;
        if (temp < 0) temp = -%temp;
        var dist: c_int = temp;

        temp = @as(c_int, actor.instance.rootMotion.vz);
        temp = temp *% temp;
        if (temp < 0) temp = -%temp;
        dist = dist +% temp;

        temp = @as(c_int, actor.instance.rootMotion.vy);
        temp = temp *% temp;
        if (temp < 0) temp = -%temp;

        dist = psx.conv(c_int, c.vs_gte_rsqrt(dist +% temp)) *% @as(c_int, actor.moveRate);
        actor.instance.translationFrames = psx.conv(u16, @divTrunc(dist, 128));
        if ((dist & 0x7F) != 0) {
            actor.instance.translationFrames = psx.conv(u16, @divTrunc(dist, 128) +% 1);
        }
        easeStarted(slot, actor, s, @as(c_int, actor.instance.translationFrames));
        if (actor.instance.translationFrames == 0) {
            applyMove(actor, s);
        }
        return;
    }

    actor.instance.translationFrames = psx.conv(u16, mode);
    easeStarted(slot, actor, s, @as(c_int, actor.instance.translationFrames));
}

/// The move tail of vs_actors_setActorTranslation (its `move:` label): adds the step to the position and updates the tile.
fn applyMove(actor: *v.D_800F4538_t, s: *const v.SVECTOR) void {
    const pos = &actor.instance.position;
    pos.vx = psx.conv(i16, @as(c_int, pos.vx) +% @as(c_int, s.vx));
    pos.vy = psx.conv(i16, @as(c_int, pos.vy) +% @as(c_int, s.vy));
    pos.vz = psx.conv(i16, @as(c_int, pos.vz) +% @as(c_int, s.vz));
    actor.instance.currentTileX = psx.conv(u8, @divTrunc(@as(c_int, pos.vx), 128));
    actor.instance.currentTileZ = psx.conv(u8, @divTrunc(@as(c_int, pos.vz), 128));
}
