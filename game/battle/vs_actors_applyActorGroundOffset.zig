//! Applies a battle actor's pending step: moves it to its next tile if the ground allows, else falls or settles its height (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c).
const psx = @import("common").psx;
const v = @import("views_38C1C");
const c = @import("c_38C1C");

/// orig: vs_actors_applyActorGroundOffset (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c)
/// Moves an actor by its pending step if the ground allows, otherwise drops it or settles its height.
pub fn vs_actors_applyActorGroundOffset(actor: ?*v.D_800F4538_t) callconv(.c) void {
    const a = actor.?;
    psx.setBits(&a.instance, "motionLocked", 0);

    var next: v.SVECTOR = undefined;
    next.vx = a.turnState.step.vx;
    next.vy = 0;
    next.vz = a.turnState.step.vz;
    next.vy = psx.conv(i16, c.vs_field_sampleActorSupportHeight(
        psx.cptr(c.SVECTOR, &a.instance.position),
        @as(c_int, next.vx),
        @as(c_int, next.vz),
        1,
    ));
    if (@as(c_int, next.vy) == -3000) return;

    next.vx = psx.conv(i16, @as(c_int, next.vx) +% @as(c_int, a.instance.position.vx));
    next.vz = psx.conv(i16, @as(c_int, next.vz) +% @as(c_int, a.instance.position.vz));
    if (c.vs_field_findCollisionCellAtPosition(psx.cptr(c.SVECTOR, &next), 0) == null) return;

    a.instance.position.vx = next.vx;
    a.instance.position.vz = next.vz;

    if ((psx.bitsAt(c_uint, &a.instance._bits_skip, 0).* & 0x70000) != 0) {
        c.vs_actors_updateActorJumpAndFall(@as(c_int, a.instance.slot), @ptrCast(a));
    } else {
        const height: i16 = next.vy;
        if (@as(c_int, height) > @as(c_int, a.instance.position.vy) and
            @as(c_int, height) -% @as(c_int, a.instance.position.vy) >= 64)
        {
            a.instance.rootMotion.vx = 0;
            a.instance.rootMotion.vy = 0;
            a.instance.rootMotion.vz = 0;
            c.vs_actors_playActorAnimation(@as(c_int, a.instance.slot), 47, 0, 4);
            a.destinationMode = 0;
            psx.setBits(&a.instance, "locomotionState", 0);
            psx.setBits(&a.instance, "movementPending", 0);
            psx.setBits(&a.instance, "movementMode", 3);
        } else {
            a.instance.position.vy = height;
        }
    }

    // Tile index: signed division by 128, as the C divides the int position.
    a.instance.currentTileX = psx.conv(u8, @divTrunc(@as(c_int, a.instance.position.vx), 128));
    a.instance.currentTileZ = psx.conv(u8, @divTrunc(@as(c_int, a.instance.position.vz), 128));
    a.instance.currentTileLayer = 0;
}
