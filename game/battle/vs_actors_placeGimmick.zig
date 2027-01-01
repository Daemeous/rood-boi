//! The weapon transform: the weapon model's matrix from the object's pose, its holder's anchors and the camera (pc/src/game/BATTLE/BATTLE.PRG/49268.c).
const objectInfo = @import("gimmick_object_info.zig").objectInfo;
const native_math = @import("c_boot_sdk");
const psx = @import("common").psx;
const sprite_item = @import("common").sprite_item;
const gte = @import("common").gte;
const pad = @import("common").pad;
const v = @import("views_49268");
const c = @import("c_49268");
const bone_in_world = @import("bone_in_world.zig");
const bones = @import("bone_view_point.zig");

const PhotoRejectedColored = *const fn (c_int, *const anyopaque, *const anyopaque, *const anyopaque, c_uint) callconv(.c) void;

// pc/src/actor_native.c: where the picture has a bone, and where it puts the gimmick drawn next (null: where its matrix says).
const BoneDrawn = *const fn (?*const anyopaque, c_int, *[3]f32, *[3]f32) callconv(.c) c_int;
const NativeAt = *const fn (?*const [3]f32) callconv(.c) void;

/// The middle of the two hands' ends as drawn this frame, false when the picture has not both.
fn handsDrawn(holder: c_int, hands: [2]c_int, out: *[3]f32) bool {
    const drawn = psx.weak(BoneDrawn, "pc_actor_bone_drawn") orelse return false;
    out.* = .{ 0, 0, 0 };
    for (hands) |hand| {
        var at: [3]f32 = undefined;
        var along: [3]f32 = undefined;
        if (hand < 0) return false;
        const bone = bones.drawnBone(holder, hand);
        if (drawn(bone.object, bone.bone, &at, &along) == 0) return false;
        for (out, at, along) |*o, a, x| o.* += (a + x * @as(f32, @floatFromInt(bone.end))) / 2;
    }
    return true;
}

const PhotoPose = *const fn (*const anyopaque, *const anyopaque, *const anyopaque, ?*const anyopaque,
    *const v.SVECTOR, *const v.VECTOR, *const v.VECTOR) callconv(.c) void;

// gte_stlvnl: the translation vector stored to three words.
fn stlvnl(t: *[3]i32, mac: *const [3]i32) void {
    t.* = mac.*;
}

/// orig: vs_actors_placeGimmick (pc/src/game/BATTLE/BATTLE.PRG/49268.c)
/// Builds the weapon model's transform from the object's pose and camera, and stores it in the object's matrix block.
pub fn vs_actors_placeGimmick(object: ?*v.D_800F45E0_t, camera: ?*v.MATRIX) callconv(.c) void {
    const obj = object.?;
    const cam = camera.?;
    const scratch: *v.weaponTransformScratch = pad.xform(v.weaponTransformScratch);
    var holderRotation: v.MATRIX = undefined;
    var photo_rotation: v.MATRIX = undefined;
    var photo_post: ?*const v.MATRIX = null;
    var photo_scale: v.VECTOR = .{ .vx = 4096, .vy = 4096, .vz = 4096, .pad = 0 };
    var anchors: [2]v.SVECTOR = undefined;
    var held_at: ?[3]f32 = null;

    psx.put(&scratch.model, psx.get(obj.model));
    const view = gte.viewOf(cam, gte.no_screen);
    // The registers' MAC1-3, what gte_stlvnl stores: the last transform's.
    var mac: [3]i32 = undefined;
    scratch.translation.vx = scratch.position.vx;
    scratch.translation.vy = psx.conv(i16, @as(c_int, scratch.position.vy) +% 16);
    scratch.translation.vz = scratch.position.vz;
    gte.transformTo(&mac, &view, &scratch.translation);
    const attachment: c_uint = @as(c_uint, objectInfo(obj).flags.objectId);

    composed: {
        if (attachment >= 4 and obj.parent != 0xFF) {
            const holder = psx.at(v.g.vs_actors_actorRecords(), obj.parent).*;
            // ROOD_PC: the hands where they are, not vs_actors_anchorPoint's (bone_in_world.zig), and the picture's own to the fraction.
            const hands = [2]c_int{ bone_in_world.tagged(obj.parent, 0xF0), bone_in_world.tagged(obj.parent, 0xF1) };
            for (hands, &anchors) |hand, *anchor| {
                if (hand >= 0) _ = bone_in_world.point(obj.parent, hand, @ptrCast(anchor), .end);
            }
            var between: [3]f32 = undefined;
            if (handsDrawn(obj.parent, hands, &between)) held_at = between;
            scratch.translation.vx = psx.conv(i16, @divTrunc(@as(c_int, anchors[0].vx) +% anchors[1].vx, 2));
            scratch.translation.vy = psx.conv(i16, @divTrunc(@as(c_int, anchors[0].vy) +% anchors[1].vy, 2));
            scratch.translation.vz = psx.conv(i16, @divTrunc(@as(c_int, anchors[0].vz) +% anchors[1].vz, 2));
            gte.transformTo(&mac, &view, &scratch.translation);
            const pose: *v.SVECTOR = @ptrCast(&obj.modelData.transform.localRotation);
            scratch.rotation.vx = psx.conv(i16, @as(c_int, pose.vx) +% obj.rotationX);
            scratch.rotation.vy = psx.conv(i16, @as(c_int, pose.vy) +% obj.rotationY);
            scratch.rotation.vz = psx.conv(i16, @as(c_int, pose.vz) +% psx.conv(i16, obj.rotationZWord));
            stlvnl(&scratch.matrix.t, &mac);
            c.vs_core_mathBuildEulerRotationMatrixQuadrant(psx.cptr(c.SVECTOR, &scratch.rotation), psx.cptr(c.MATRIX, &scratch.matrix));
            scratch.rotation.vx = holder.?.instance.pitch;
            scratch.rotation.vy = holder.?.instance.facing;
            scratch.rotation.vz = holder.?.instance.roll;
            c.vs_core_mathBuildEulerRotationMatrixQuadrant(psx.cptr(c.SVECTOR, &scratch.rotation), psx.cptr(c.MATRIX, &holderRotation));
            c.vs_core_mathPremultiplyRotationMatrix(psx.cptr(c.MATRIX, &holderRotation), psx.cptr(c.MATRIX, &scratch.matrix));
        } else if (attachment < 2) {
            if (obj.mode != 0) {
                scratch.rotation.vx = obj.rotationX;
                scratch.rotation.vy = obj.rotationY;
                scratch.rotation.vz = psx.conv(i16, obj.rotationZWord);
                stlvnl(&scratch.matrix.t, &mac);
                _ = native_math.vs_core_mathRotationYXZ(@ptrCast(&scratch.rotation), @ptrCast(&scratch.matrix));
                photo_rotation = scratch.matrix;
                const post: *v.MATRIX = @ptrCast(&obj.modelData.transform.bones[4]);
                photo_post = post;
                c.vs_core_mathPremultiplyRotationMatrix(psx.cptr(c.MATRIX, cam), psx.cptr(c.MATRIX, &scratch.matrix));
                _ = native_math.vs_core_mathMultiplyRotationIntoLeft(
                    psx.cptr(native_math.MATRIX, &scratch.matrix),
                    psx.cptr(native_math.MATRIX, post),
                );
                break :composed;
            }
            scratch.matrix = @as(*v.MATRIX, @ptrCast(&obj.modelData.transform.bones[4])).*;
            stlvnl(&scratch.matrix.t, &mac);
        } else {
            const pose: *v.SVECTOR = @ptrCast(&obj.modelData.transform.localRotation);
            scratch.rotation.vx = pose.vx;
            scratch.rotation.vy = pose.vy;
            scratch.rotation.vz = pose.vz;
            stlvnl(&scratch.matrix.t, &mac);
            scratch.rotation.vx = psx.conv(i16, @as(c_int, scratch.rotation.vx) +% obj.rotationX);
            scratch.rotation.vy = psx.conv(i16, @as(c_int, scratch.rotation.vy) +% obj.rotationY);
            scratch.rotation.vz = psx.conv(i16, @as(c_int, scratch.rotation.vz) +% psx.conv(i16, obj.rotationZWord));
            @as(*align(1) c_int, @ptrCast(&scratch.rotation)).* &= 0x0FFF0FFF;
            @as(*align(1) c_int, @ptrCast(&scratch.rotation.vz)).* &= 0xFFF;
            c.vs_core_mathBuildEulerRotationMatrixQuadrant(psx.cptr(c.SVECTOR, &scratch.rotation), psx.cptr(c.MATRIX, &scratch.matrix));
        }
        photo_rotation = scratch.matrix;
        c.vs_core_mathPremultiplyRotationMatrix(psx.cptr(c.MATRIX, cam), psx.cptr(c.MATRIX, &scratch.matrix));
    }

    const view_scale: *v.VECTOR = @ptrCast(&v.g.vs_actors_skeletonPose()[63]);
    const placed_matrix: *v.MATRIX = @ptrCast(&obj.modelData.transform.bones[0]);
    c.vs_core_mathScaleMatrixColumns(
        psx.cptr(c.MATRIX, &scratch.matrix),
        psx.cptr(c.VECTOR, view_scale),
    );
    v.g.vs_actors_skeletonPose()[0] = scratch.matrix;
    placed_matrix.* = scratch.matrix;
    if (obj.scaleX != 0x40 or obj.scaleY != 0x40 or obj.scaleZ != 64) {
        scratch.scale.vx = obj.scaleX;
        scratch.scale.vy = obj.scaleY;
        scratch.scale.vz = obj.scaleZ;
        scratch.scale.vx <<= 6;
        scratch.scale.vy <<= 6;
        scratch.scale.vz <<= 6;
        photo_scale = scratch.scale;
        c.vs_core_mathScaleMatrixColumns(psx.cptr(c.MATRIX, &scratch.matrix), psx.cptr(c.VECTOR, &scratch.scale));
        v.g.vs_actors_skeletonPose()[0] = scratch.matrix;
        placed_matrix.* = scratch.matrix;
    }
    v.g.vs_actors_skeletonRootMatrix().* = scratch.matrix;
    @as(*v.MATRIX, @ptrCast(&obj.modelData.transform.bones[1])).* = scratch.matrix;
    if ((psx.bitsAt(c_int, &obj._bits_unk8_0, 0).* & 2) != 0) {
        if (psx.weak(PhotoPose, "pc_photo_gimmick_pose")) |capture| {
            capture(placed_matrix, cam, &photo_rotation, photo_post, &scratch.translation, view_scale, &photo_scale);
        }
        const model = psx.get(obj.model);
        const accepted = c.vs_render_projectModelVertices(
            obj,
            psx.cptr(c.MATRIX, placed_matrix),
            (-%v.g.vs_main_nearClip().*) << 2,
            model,
        ) != 0;
        const rejected = psx.weak(PhotoRejectedColored, "pc_photo_actor_rejected_colored");
        // ROOD_PC: a gimmick's model draws through the actors' builder with no actor, its texels at page 0x11 in no image yet: named as
        // such for the draw (actor_native.c pc_object_native_gimmick), the one builder take without an owner.
        const gimmick = psx.weak(*const fn (c_int) callconv(.c) void, "pc_object_native_gimmick");
        if (gimmick) |named| named(1);
        defer if (gimmick) |named| named(0);
        const place = psx.weak(NativeAt, "pc_object_native_at");
        if (place) |put| put(if (held_at) |*at| at else null);
        defer if (place) |put| put(null);
        if (accepted or rejected != null) {
            const tpage: u16 = @intCast(sprite_item.texturePageKey(0, 0, 0x40, 0x100));
            const palette_x = (@as(c_int, obj.slot) << 4) +% 0x300;
            const clut = if (obj.palettePulse.pulse.kind != 0 or ((psx.bitsAt(c_uint, &obj._bits_unk8_0, 0).* >> 8) & 0xF) >= 6)
                sprite_item.paletteKey(palette_x, 0xFF)
            else
                sprite_item.paletteKey(palette_x, 0xED);
            const flags: c_uint = psx.bitsAt(c_uint, &obj._bits_unk8_0, 0).*;
            var value = false;
            if ((((flags >> 8) & 0xF) -% 4) < 5) {
                if ((flags & 0xF00) != 0x600) value = true;
            }
            if (((flags >> 8) & 0xF) >= 12) value = true;
            if (!accepted) {
                if (model) |asset| rejected.?(@intFromBool(value), obj, asset, &obj.baseColor, @as(c_uint, tpage) | (@as(c_uint, clut) << 16));
                return;
            }
            scratch.tpage = tpage;
            scratch.clut = clut;
            if (value) {
                c.vs_render_drawModelGouraudPolygonsWithOverrides(v.g.vs_actors_modelRenderContext(), obj, &obj.baseColor, psx.get(scratch.model));
                return;
            }
            c.vs_render_drawModelGouraudPolygons(v.g.vs_actors_modelRenderContext(), obj, &obj.baseColor, psx.get(scratch.model));
        }
    }
}
