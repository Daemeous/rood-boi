//! Projects a battle slot's position to screen space, or looks up an entry
//! for any other code (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const common = @import("common");
const psx = common.psx;
const gte = common.gte;
const v = @import("views_30DB0");
const c = @import("c_30DB0");

/// orig: vs_actors_targetPoint (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Code 0xFB: writes the slot's screen position into `out`; other codes: looks up `arg1` for slot `arg0` and passes it on.
pub fn vs_actors_targetPoint(arg0: c_int, arg1: c_int, arg2: ?*v.SVECTOR, arg3: c_int) callconv(.c) c_int {
    if (arg1 == 0xFB) {
        var sp10: c_int = undefined;
        var sp14: c_int = undefined;
        var sp18: c_int = undefined;

        const actor = psx.at(v.g.vs_actors_actorRecords(), arg0).*;
        if (actor) |a| {
            if (psx.getBits(&a.instance, "reactionState") != 0) return -1;
            arg2.?.vx = a.instance.position.vx;
            arg2.?.vz = a.instance.position.vz;
            arg2.?.vy = psx.conv(i16, @as(c_int, a.instance.position.vy) -% @as(c_int, a.targetPointHeight));
        } else {
            const slot = psx.at(v.g.vs_field_gimmickInstances(), arg0).* orelse return -1;
            arg2.?.vx = slot.positionX;
            arg2.?.vz = slot.positionZ;
            arg2.?.vy = psx.conv(i16, @as(c_int, slot.positionY) -% 0xC0);
        }

        const rot: *v.MATRIX = common.view.at(v.MATRIX, common.view.matrix_offset);
        const view = gte.viewOf(rot, gte.screenCurrent());

        // PC_GTE_UNNARROWED: the projection runs with the widescreen anchor raised.
        v.g.pc_gte_anchored().* +%= 1;
        const projected = gte.project(&view, arg2.?);
        sp10 = projected.sxy;
        sp14 = projected.ir0;
        sp18 = @bitCast(projected.flag);
        arg2.?.vz = psx.conv(i16, @as(c_int, @intCast(projected.otz)));
        v.g.pc_gte_anchored().* -%= 1;

        arg2.?.vx = psx.conv(i16, sp10);
        arg2.?.vy = @as([2]i16, @bitCast(sp10))[1];

        return 0;
    }

    const var_v0 = c.vs_actors_findBoneIndex(arg0, arg1, 0);
    if (var_v0 < 0) {
        return var_v0;
    }

    const v1 = c.vs_actors_getBoneScreenPosition(arg0, var_v0, arg2, arg3);
    if (v1 < 0) {
        return v1;
    }
    return 0;
}
