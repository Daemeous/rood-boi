//! Points an actor's move offset at a target tile and steps it, or sets its step count (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const psx = @import("common").psx;
const v = @import("views_40564");
const c = @import("c_40564");

/// Adds the move offset to the actor's position (the C's addVector, inlined there).
fn addVector(position: *v.SVECTOR, offset: *const v.SVECTOR) void {
    position.vx = psx.conv(i16, @as(c_int, position.vx) +% @as(c_int, offset.vx));
    position.vy = psx.conv(i16, @as(c_int, position.vy) +% @as(c_int, offset.vy));
    position.vz = psx.conv(i16, @as(c_int, position.vz) +% @as(c_int, offset.vz));
}

/// orig: vs_actors_setActorTileTranslation (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Sets actor arg0's move offset toward tile (arg1) and steps it: all at once (arg2 0), by arg3 per unit of distance (arg2 -1), or by arg2 steps.
pub fn vs_actors_setActorTileTranslation(arg0: c_int, arg1: ?*v.func_8006EBF8_t_fields, arg2: c_int, arg3: c_int) callconv(.c) void {
    const actor = psx.at(v.g.vs_actors_actorRecords(), arg0).* orelse return;
    const field = arg1.?;

    // target.vy is uninitialised in the original; it is zeroed here.
    var target: v.SVECTOR = .{ .vx = 0, .vy = 0, .vz = 0, .pad = 0 };
    target.vx = psx.conv(i16, @as(c_int, psx.getBits(field, "unk0_0")) *% 128 +% 64);
    target.vz = psx.conv(i16, @as(c_int, psx.getBits(field, "unk0_16")) *% 128 +% 64);
    actor.instance.rootMotion.vx = psx.conv(i16, @as(c_int, target.vx) -% @as(c_int, actor.instance.position.vx));
    actor.instance.rootMotion.vz = psx.conv(i16, @as(c_int, target.vz) -% @as(c_int, actor.instance.position.vz));
    actor.instance.rootMotion.vy = psx.conv(i16, c.vs_field_sampleActorSupportHeight(psx.cptr(c.SVECTOR, &target), 0, 0, 4) -% @as(c_int, actor.instance.position.vy));

    if (actor.instance.rootMotion.vx == 0 and actor.instance.rootMotion.vz == 0 and actor.instance.rootMotion.vy == 0) {
        return;
    }

    if (arg2 == 0) {
        actor.instance.translationFrames = 0;
        addVector(&actor.instance.position, &actor.instance.rootMotion);
        return;
    }

    if (arg2 == -1) {
        var temp: c_int = @as(c_int, actor.instance.rootMotion.vx);
        temp *%= temp;
        if (temp < 0) temp = -%temp;
        var dist: c_int = temp;
        temp = @as(c_int, actor.instance.rootMotion.vz);
        temp *%= temp;
        if (temp < 0) temp = -%temp;
        dist +%= temp;
        temp = @as(c_int, actor.instance.rootMotion.vy);
        temp *%= temp;
        if (temp < 0) temp = -%temp;
        dist = c.vs_gte_rsqrt(dist +% temp) *% arg3;
        temp = @divTrunc(dist, 128);
        actor.instance.translationFrames = psx.conv(u16, temp);
        if ((dist & 0x7F) != 0) {
            actor.instance.translationFrames = psx.conv(u16, temp +% 1);
        }
        if (actor.instance.translationFrames == 0) {
            addVector(&actor.instance.position, &actor.instance.rootMotion);
        }
        return;
    }

    actor.instance.translationFrames = psx.conv(u16, arg2);
}
