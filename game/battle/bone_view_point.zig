//! A point on a battle actor's bone, relative to the camera, through the GTE (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c).
const psx = @import("common").psx;
const gte = @import("common").gte;
const v = @import("views_38C1C");
const weapon_records = @import("weapon_records.zig");
const c = @import("c_38C1C");

/// Where the picture finds a bone (pc/src/actor_native.c pc_actor_bone_drawn): what was drawn, the bone's number in it and its end along the bone's own x.
pub const DrawnBone = struct { object: ?*const anyopaque, bone: c_int, end: c_int };
pub fn drawnBone(actorId: c_int, bone: c_int) DrawnBone {
    if ((bone & 0xF0) == 0x40) {
        const weapon = weapon_records.of(v.g.vs_battle_wepModels(), actorId, 0) orelse return .{ .object = null, .bone = 0, .end = 0 };
        const model: ?*v.vs_actors_ShpModel = @ptrCast(weapon.offsets);
        return .{ .object = @ptrCast(weapon), .bone = bone -% 0x3F, .end = if (model) |m| endOf(m, bone -% 0x3F) else 0 };
    }
    const actor = psx.at(v.g.vs_actors_actorRecords(), actorId).* orelse return .{ .object = null, .bone = 0, .end = 0 };
    const model = psx.get(actor.instance.model) orelse return .{ .object = null, .bone = 0, .end = 0 };
    return .{ .object = @ptrCast(actor), .bone = bone, .end = endOf(model, bone) };
}
fn endOf(model: *v.vs_actors_ShpModel, bone: c_int) c_int {
    return -%@as(c_int, psx.at(&model.armatures, bone).length);
}

/// orig: vs_actors_computeBoneEndpoint (pc/src/game/BATTLE/BATTLE.PRG/38C1C.c)
/// Writes the bone's origin (endpoint 0), end (1) or middle (other) in camera space to `result`; -1 when the slot or the weapon model is missing.
pub fn boneViewPoint(actorId: c_int, bone_in: c_int, result: [*c]c_ushort, endpoint: c_int) callconv(.c) c_int {
    var bone = bone_in;
    var model: ?*v.vs_actors_ShpModel = null;
    const actor: ?*v.D_800F4538_t = psx.at(v.g.vs_actors_actorRecords(), actorId).*;
    if (actor) |a| model = psx.get(a.instance.model);
    if (actor == null) {
        const other = psx.at(v.g.vs_field_gimmickInstances(), actorId).* orelse return -1;
        const alt: *v.D_800F4538_t = @ptrCast(other);
        model = psx.get(alt.instance.model);
    }

    // ROOD_PC: NULL for a weapon bone without a weapon model (the original read the origin through it).
    const matrix: *v.MATRIX = @ptrCast(c.vs_actors_resolveBoneMatrix(actorId, bone, psx.cptr(c.MATRIX, v.g.vs_actors_boneMatrixScratch())) orelse return -1);
    if (endpoint == 0) {
        result[0] = psx.conv(c_ushort, matrix.t[0]);
        result[1] = psx.conv(c_ushort, matrix.t[1]);
        result[2] = psx.conv(c_ushort, matrix.t[2]);
        return 0;
    }

    // pad is uninitialised in the original; it only reaches the upper half of GTE register 1.
    var local: v.SVECTOR = .{ .vx = 0, .vy = 0, .vz = 0, .pad = 0 };
    var transformed: v.VECTOR = .{ .vx = 0, .vy = 0, .vz = 0, .pad = 0 };
    local.vy = 0;
    local.vz = 0;
    if ((bone & 0xF0) == 0x40) {
        const weaponPtr = weapon_records.of(v.g.vs_battle_wepModels(), actorId, 0);
        bone = bone -% 0x3F;
        const weapon = weaponPtr orelse return -1;
        model = @ptrCast(weapon.offsets); // the weapon's header (null: none)
    }

    const arm = psx.at(&model.?.armatures, bone);
    if (endpoint == 1) {
        const u: c_ushort = psx.conv(c_ushort, arm.length);
        local.vx = psx.conv(i16, -%@as(c_int, u));
    } else {
        local.vx = psx.conv(i16, @divTrunc(-%arm.length, 2));
    }

    // gte_SetRotMatrix, gte_SetTransMatrix, gte_ldv0, gte_rtv0tr2, gte_stlvnl as a value.
    const view = gte.viewOf(matrix, gte.no_screen);
    gte.transformTo(&transformed, &view, &local);

    result[0] = psx.conv(c_ushort, transformed.vx);
    result[1] = psx.conv(c_ushort, transformed.vy);
    result[2] = psx.conv(c_ushort, transformed.vz);
    return 0;
}
