//! Weapon model transform: the weapon's bone matrices and its drawing
//! (pc/src/game/BATTLE/BATTLE.PRG/49268.c).
const psx = @import("common").psx;
const gte = @import("common").gte;
const pad = @import("common").pad;
const v = @import("views_49268");
const c = @import("c_49268");

const PhotoRejectedFlat = *const fn (c_int, *const anyopaque, *const anyopaque, *const anyopaque, c_uint) callconv(.c) void;

const PhotoPose = *const fn (*const anyopaque, *const anyopaque, *const c.pc_nm_weapon_pose, *const anyopaque) callconv(.c) void;

/// A weapon's bone matrices: an array of MATRIX at +0x20 of its record (the record's unk20..unk5F, which the C view names as words, overlay it).
fn bones(weapon: *v.vs_battle_wepModels_t) [*]align(4) v.MATRIX {
    return @ptrCast(@alignCast(@as([*]u8, @ptrCast(weapon)) + 0x20));
}

/// orig: vs_actors_buildWeaponBoneChain (pc/src/game/BATTLE/BATTLE.PRG/49268.c)
/// Steps a weapon's scale, rebuilds its bone matrices from its source matrix, and draws it on its actor's pass.
pub fn drawWeaponModel(weapon: ?*v.vs_battle_wepModels_t, source: ?*v.MATRIX) callconv(.c) void {
    const w = weapon.?;
    const scratch: *v.weaponTransformScratch = pad.xform(v.weaponTransformScratch);
    const actor = v.g.vs_actors_actorRecords()[psx.getBits(w, "actorId")];

    psx.put(&scratch.model, psx.get(w.offsets));
    scratch.matrix = source.?.*;

    if (w.scaleSteps != 0) {
        const target: c_int = w.scaleTarget;
        const current: c_int = w.scale;
        var value: c_int = target -% current;
        value = @divTrunc(value, @as(c_int, w.scaleSteps));
        w.scale = psx.conv(u8, current +% value);
        w.scaleSteps -%= 1;
        // *(int*)&weapon->clutSlotOffset: the bytes clutSlotOffset, unk11, unk12, unk13.
        const clutWord: *align(1) c_int = @ptrCast(&w.clutSlotOffset);
        if ((clutWord.* & @as(c_int, @bitCast(@as(u32, 0xFF00FF00)))) == 0) {
            psx.setBits(w, "shown", 0);
        }
    }

    if (w.scale != 64) {
        var value: c_int = w.scale;
        value <<= 6;
        scratch.scale.vx = value;
        scratch.scale.vy = value;
        scratch.scale.vz = value;
        c.vs_core_mathScaleMatrixColumns(psx.cptr(c.MATRIX, &scratch.matrix), @ptrCast(&scratch.scale));
    }

    v.g.vs_actors_skeletonPose()[0] = scratch.matrix;
    bones(w)[0] = scratch.matrix;
    scratch.translation.vx = 0;
    scratch.translation.vy = 0;

    // the pose the chain reads: the weapon's parents, lengths and turns by their names (native_model's pc_nm_weapon_pose, the one rood-studio places the weapon from)
    var pose: c.pc_nm_weapon_pose = undefined;
    var local_rotations: [4]v.MATRIX = undefined;
    const have_pose = c.pc_weapon_pose_state(w, &pose) != 0;
    var i: c_int = 1;
    while (i < pose.bones) : (i +%= 1) {
        const parentBone: c_int = pose.parent[@intCast(i)];
        psx.put(&scratch.parent, &bones(w)[@intCast(parentBone)]);

        const parent = psx.get(scratch.parent).?;
        const view = gte.viewOf(parent, gte.no_screen);

        const length: c_int = pose.parent_length[@intCast(i)];
        scratch.translation.vy = 0;
        scratch.translation.vz = 0;
        scratch.translation.vx = psx.conv(i16, -%length);
        gte.transformTo(&scratch.matrix.t, &view, &scratch.translation);

        scratch.rotation.vx = pose.turns[@intCast(i)][0];
        scratch.rotation.vy = pose.turns[@intCast(i)][1];
        scratch.rotation.vz = pose.turns[@intCast(i)][2];
        scratch.rotation.vx &= 0xFFF;
        scratch.rotation.vy &= 0xFFF;
        scratch.rotation.vz &= 0xFFF;
        scratch.rotation.pad = 0;

        c.vs_core_mathBuildEulerRotationMatrixQuadrant(@ptrCast(&scratch.rotation), psx.cptr(c.MATRIX, &scratch.matrix));
        local_rotations[@intCast(i)] = scratch.matrix;
        c.vs_core_mathPremultiplyRotationMatrix(
            psx.cptr(c.MATRIX, &v.g.vs_actors_skeletonPose()[@intCast(parentBone)]),
            psx.cptr(c.MATRIX, &scratch.matrix),
        );
        v.g.vs_actors_skeletonPose()[@intCast(i)] = scratch.matrix;
        bones(w)[@intCast(i)] = scratch.matrix;
    }

    if (have_pose) {
        if (psx.weak(PhotoPose, "pc_photo_weapon_pose")) |capture| {
            capture(&bones(w)[0], source.?, &pose, &local_rotations);
        }
    }

    const a = actor.?;
    if (psx.getBits(&a.instance, "visible") != 0) {
        if (a.instance.position.vy >= 256) {
            if (a.instance.slot == 0 or c.vs_event_eventPlaybackState() != 4) return;
        }
        const model = psx.get(w.offsets);
        const accepted = c.vs_render_projectModelVertices(
            w,
            psx.cptr(c.MATRIX, &bones(w)[0]),
            (-%v.g.vs_main_nearClip().*) << 2,
            model,
        ) != 0;
        const rejected = psx.weak(PhotoRejectedFlat, "pc_photo_actor_rejected_flat");
        if (accepted or rejected != null) {
            const tpage = psx.conv(u16, psx.at(v.g.vs_battle_wepTextures(), w.texSlot).tpage);
            const clut = psx.conv(u16, psx.at(v.g.vs_battle_wepTextures(), w.clutSlotOffset).clut0);

            const group: c_uint = psx.getBits(&a.instance, "actionAnimationState");
            var value: c_int = 0;
            if ((group -% 4) < 5) {
                value = 1;
                if (group == 6) value = 0;
            }
            if (group == 15) value = 1;

            // color.cd is uninitialised in the first branch; the port zeroes it.
            var color: v.CVECTOR = .{ .r = 0, .g = 0, .b = 0, .cd = 0 };
            if (psx.getBits(w, "brightnessOverride") != 0) {
                color.r = w.brightness;
                color.g = w.brightness;
                color.b = w.brightness;
            } else {
                const rgbc: [4]u8 = @bitCast(a.instance.baseColor);
                color = .{ .r = rgbc[0], .g = rgbc[1], .b = rgbc[2], .cd = rgbc[3] };
            }

            if (!accepted) {
                if (model) |asset| rejected.?(value, w, asset, &color, @as(c_uint, tpage) | (@as(c_uint, clut) << 16));
                return;
            }
            scratch.tpage = tpage;
            scratch.clut = clut;

            if (value != 0) {
                c.vs_render_drawModelFlatPolygonsWithOverrides(v.g.vs_actors_modelRenderContext(), w, &color, psx.get(scratch.model));
                return;
            }
            c.vs_render_drawModelFlatPolygons(v.g.vs_actors_modelRenderContext(), w, &color, psx.get(scratch.model));
        }
    }
}

/// ROOD_PC: what drawing a weapon writes: its record (the size's step, its bones), the pose scratch and the projected vertices. Kept and
/// put back round a weapon the game leaves out and only the view the host draws shows, so the game goes on as if it had not been drawn.
const Kept = struct {
    weapon: v.vs_battle_wepModels_t,
    scratch: v.weaponTransformScratch,
    pose: [c.PC_NM_WEAPON_BONES]v.MATRIX,
    projected: [0x1FE0]u8,

    pub fn putBack(kept: *const Kept, weapon: *v.vs_battle_wepModels_t) void {
        weapon.* = kept.weapon;
        pad.xform(v.weaponTransformScratch).* = kept.scratch;
        v.g.vs_actors_skeletonPose()[0..c.PC_NM_WEAPON_BONES].* = kept.pose;
        projected().* = kept.projected;
    }
};
fn projected() *[0x1FE0]u8 {
    return @ptrCast(v.g.vs_actors_modelRenderContext());
}
pub fn keep(weapon: *const v.vs_battle_wepModels_t) ?Kept {
    return .{
        .weapon = weapon.*,
        .scratch = pad.xform(v.weaponTransformScratch).*,
        .pose = v.g.vs_actors_skeletonPose()[0..c.PC_NM_WEAPON_BONES].*,
        .projected = projected().*,
    };
}
