//! ROOD_PC: a battle actor's bone in the world, for what is placed on it: an effect, a number, a carried crate. The game takes a bone out of
//! its view by a matrix a few units off its inverse (vs_actors_resolveBoneMatrix), so what hangs on a bone stood beside it, elsewhere as the
//! camera turned. Here it is where the bone is (pc/src/actor_prepare.c bone_in_world): a place in the world with no renderer and no drawn
//! view in it, for the game keeps it. What decides the game (distances, targets, an enemy's aim) still reads the game's own.
const psx = @import("common").psx;
const v = @import("views_38C1C");
const c = @import("c_38C1C");
const weapon_records = @import("weapon_records.zig");

extern fn pc_actor_bone_in_world(slot: c_int, bone: c_int, matrix: *v.MATRIX) void;
extern fn pc_actor_bone_point(slot: c_int, bone: c_int, along: c_int, out: *[3]i16) c_int;

/// A bone's origin, end or middle (vs_actors_computeBoneEndpoint's 0, 1 and other).
pub const End = enum(c_int) { origin = 0, end = 1, middle = 2 };

/// How far out on its own x axis the end or middle of `bone` lies (bone_view_point.zig's numbers).
pub fn along(actor: c_int, bone: c_int, end: End) c_int {
    if (end == .origin) return 0;
    var number = bone;
    var model: ?*v.vs_actors_ShpModel = null;
    if (psx.at(v.g.vs_actors_actorRecords(), actor).*) |a| {
        if ((bone & 0xF0) == 0x40) {
            const weapon = weapon_records.of(v.g.vs_battle_wepModels(), actor, 0) orelse return 0;
            model = @ptrCast(weapon.offsets);
            number = bone -% 0x3F;
        } else model = psx.get(a.instance.model);
    } else if (psx.at(v.g.vs_field_gimmickInstances(), actor).*) |gimmick| {
        const record: *v.D_800F4538_t = @ptrCast(gimmick);
        model = psx.get(record.instance.model);
    }
    const length: c_int = psx.at(&(model orelse return 0).armatures, number).length;
    return if (end == .end) psx.conv(i16, -%length) else psx.conv(i16, @divTrunc(-%length, 2));
}

/// vs_actors_getBoneEndpointByIndex, where the bone is: 0, or negative when there is none.
pub fn point(actor: c_int, bone: c_int, out: *[3]i16, end: End) c_int {
    if (pc_actor_bone_point(actor, bone, along(actor, bone, end), out) != 0) return 0;
    return c.vs_actors_getBoneEndpointByIndex(actor, bone, @ptrCast(out), @intFromEnum(end));
}

/// The bone of `actor` with the tag `tag` (0xF0 and 0xF1 his hands), negative when he has none.
pub fn tagged(actor: c_int, tag: c_int) c_int {
    return c.vs_actors_findBoneIndex(actor, tag, 0);
}

/// vs_actors_readAttachmentMatrix, where the bone is: 0xFD is the root at the actor's own height, 0xFF the root's offset (no bone: the game's).
pub fn attachment(actor: c_int, code: c_int, out: *v.MATRIX) void {
    var length: c_int = undefined;
    if (code == 0xFF) {
        _ = c.vs_actors_readAttachmentMatrix(actor, code, @ptrCast(out), &length);
        return;
    }
    pc_actor_bone_in_world(actor, if (code == 0xFD) 0 else code, out);
    if (code == 0xFD) {
        const slot = psx.at(v.g.vs_actors_actorRecords(), actor).*;
        out.t[1] = if (slot) |s| s.instance.position.vy else 0;
    }
}
