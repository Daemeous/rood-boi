//! The target cursor's step (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const fixed_angle = @import("common").fixed_angle;
const native_math = @import("c_boot_sdk");
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_battle_updateSphereTargetPosition (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Moves the targeting cursor (vs_battle_targetSphere) by the right stick or the d-pad: its height while picking a height
/// (or holding R2), else along the ground relative to the camera, kept on the collision map; cross toggles the
/// height pick, triangle cancels (1). Writes the cursor's point into `point`; returns 1 to confirm or cancel.
pub fn vs_battle_updateSphereTargetPosition(point_arg: ?*v.SVECTOR) callconv(.c) c_int {
    const point = point_arg.?;
    const state = v.g.vs_battle_targetSphere().*.?;
    var offset: v.func_800C4794_t = undefined;
    var scale: c_int = 0; // uninitialised in the original on the height path when the mode has no case below
    var stick_x: c_int = state.cursorOffset.words[0];
    var stick_y: c_int = state.cursorOffset.words[1];
    const flags: v.func_800C1564_flags = state.volumes[0].scale.flags;
    offset.words[0] = stick_x;
    offset.words[1] = stick_y;
    point.pad = 0;
    var result: c_int = 0;
    if (state.wireShape != 0) {
        point.vx = state.volumes[0].position.vx;
        point.vy = state.volumes[0].position.vy;
        point.vz = state.volumes[0].position.vz;
        c.vs_battle_cacheSphereTerrainRow(@ptrCast(&state.volumes[0].position), @as(c_int, state.wireShape) - 1);
        return 0;
    }
    _ = c.vs_battle_buildSphereCameraBasis();
    var lock_pitch: c_int = 0;
    stick_x = c.vs_battle_mapStickDeadZone(v.g.vs_main_stickPosBuf().rStickX);
    stick_y = c.vs_battle_mapStickDeadZone(v.g.vs_main_stickPosBuf().rStickY);
    point.pad = 0;
    const held = v.g.vs_main_buttonsState().*;
    if (offset.vec.pad == 0 or (held & btn.square) != 0) {
        lock_pitch = 1;
    }
    const height_unit: c_int = @as(c_int, psx.getBits(&flags, "unk1")) * 32;
    if (lock_pitch != 0) {
        stick_x = stick_y >> 3;
        if (stick_x == 0) {
            if ((held & btn.up) != 0) {
                stick_x = -8;
            }
            if ((held & btn.down) != 0) {
                stick_x += 8;
            }
        }
        stick_x +%= offset.vec.vy;
        stick_y = v.g.vs_battle_targetSphere().*.?.volumes[0].kind & 0x7F;
        if (psx.conv(c_uint, stick_y - 1) < 2) {
            stick_y = height_unit;
        } else {
            stick_y = 0;
        }
        if (stick_x < -height_unit) {
            stick_x = -height_unit;
        }
        if (stick_y < stick_x) {
            stick_x = stick_y;
        }
        v.g.vs_battle_targetSphere().*.?.cursorOffset.vec.vy = psx.conv(i16, stick_x);
    } else {
        const old_x: c_int = offset.vec.vx;
        const old_z: c_int = offset.vec.vz;
        const cur = v.g.vs_battle_targetSphere().*.?;
        const angle: c_int = -@as(c_int, cur.volumes[0].angle) - cur.cameraYaw;
        if (stick_x == 0 and stick_y == 0) {
            if ((held & btn.up) != 0) {
                stick_y = -0x40;
            }
            if ((held & btn.down) != 0) {
                stick_y = 0x40;
            }
            if ((held & btn.left) != 0) {
                stick_x = -0x40;
            }
            if ((held & btn.right) != 0) {
                stick_x = 0x40;
            }
        }
        // Object order: rcos then rsin, then rsin then rcos.
        const cos0 = fixed_angle.cosineQ12(angle);
        const sin0 = fixed_angle.sineQ12(angle);
        offset.vec.vx = psx.conv(i16, @as(c_int, offset.vec.vx) +% ((-%stick_x *% cos0 -% stick_y *% sin0 +% 0x200) >> 10));
        const sin1 = fixed_angle.sineQ12(angle);
        const cos1 = fixed_angle.cosineQ12(angle);
        offset.vec.vz = psx.conv(i16, @as(c_int, offset.vec.vz) +% ((-%stick_x *% sin1 +% stick_y *% cos1 +% 0x200) >> 10));
        scale = c.vs_gte_rsqrt(@as(c_int, offset.vec.vx) * offset.vec.vx + @as(c_int, offset.vec.vz) * offset.vec.vz); // two i16 squares: no overflow
        if (scale > 0x1000) {
            stick_x = @as(c_int, offset.vec.vx) - old_x;
            stick_y = @as(c_int, offset.vec.vz) - old_z;
            offset.vec.vx = psx.conv(i16, @divTrunc(@as(c_int, offset.vec.vx) << 12, scale));
            offset.vec.vz = psx.conv(i16, @divTrunc(@as(c_int, offset.vec.vz) << 12, scale));
            const heading = fixed_angle.atan2Angle(offset.vec.vx, offset.vec.vz);
            scale = (heading -% fixed_angle.atan2Angle(stick_x, stick_y)) & 0xFFF;
            if (psx.conv(c_uint, scale - 8) >= 0xFF0) {
                offset.vec.vx = psx.conv(i16, old_x);
                offset.vec.vz = psx.conv(i16, old_z);
            }
        }
        v.g.vs_battle_targetSphere().*.?.cursorOffset.vec.vx = offset.vec.vx;
        v.g.vs_battle_targetSphere().*.?.cursorOffset.vec.vz = offset.vec.vz;
    }
    if (offset.vec.pad != 0) {
        const cur = v.g.vs_battle_targetSphere().*.?;
        c.vs_battle_updateSphereTargetHighlights(@ptrCast(cur.targetList1), cur.areaTargetCount);
    }
    const pressed: c_uint = v.g.vs_main_buttonsPressed().all;
    if (offset.vec.pad == 0) {
        if ((pressed & btn.cross) != 0) {
            c.vs_battle_playMenuLeaveSfx();
            point.pad = 1;
            return 1;
        }
        if ((pressed & btn.circle) != 0) {
            c.vs_battle_playMenuSelectSfx();
            const cur = v.g.vs_battle_targetSphere().*.?;
            cur.cursorOffset.vec.pad = 1;
            cur.volumes[0].kind |= 0x80;
            cur.volumes[1].kind &= 0x7F;
        }
    } else if ((pressed & btn.cross) != 0) {
        c.vs_battle_playMenuLeaveSfx();
        const cur = v.g.vs_battle_targetSphere().*.?;
        cur.volumes[0].kind &= 0x7F;
        cur.volumes[1].kind |= 0x80;
        cur.cursorOffset.vec.pad = 0;
        var i: c_int = 0;
        while (i < v.g.vs_battle_targetSphere().*.?.areaTargetCount) : (i += 1) { // i < a u8 count
            const trigger = psx.at(@as([*]v.func_800C5798_t, @ptrCast(v.g.vs_battle_targetSphere().*.?.targetList1.?)), i);
            if ((trigger.actorId >> 4) == 0) {
                _ = c.vs_actors_disableModelPalettePulse(trigger.actorId, @as(i8, @bitCast(trigger.limb)));
            }
        }
    } else if ((pressed & btn.circle) != 0) {
        c.vs_battle_playMenuSelectSfx();
        result = 1;
    }
    const m: *v.MATRIX = @ptrCast(@alignCast(c.vs_battle_buildSphereVolumeTransform(@ptrCast(&v.g.vs_battle_targetSphere().*.?.volumes[0].scale.flags), v.g.vs_battle_targetSphere().*.?.volumes[0].angle)));
    c.vs_render_loadFrameViewMatrix();
    const unit: c_int = psx.getBits(&flags, "unk1");
    while (true) {
        const cur = v.g.vs_battle_targetSphere().*.?;
        switch (cur.volumes[0].kind & 0x7F) {
            1 => {
                scale = @divTrunc(@as(c_int, cur.cursorOffset.vec.vy) * 2, unit);
                scale = native_math.vs_core_mathSqrtQ12(0x1000 -% scale *% scale);
            },
            2, 3 => scale = 0x1000,
            4 => scale = @divTrunc((unit * 32 + cur.cursorOffset.vec.vy) << 7, unit),
            5 => scale = @divTrunc(-@as(c_int, cur.cursorOffset.vec.vy) << 7, unit),
            else => {},
        }
        point.vx = cur.volumes[0].position.vx;
        point.vy = psx.conv(i16, @as(c_int, cur.volumes[0].position.vy) + cur.cursorOffset.vec.vy);
        point.vz = cur.volumes[0].position.vz;
        if (point.vy < -1) {
            break;
        }
        cur.cursorOffset.vec.vy = psx.conv(i16, -@as(c_int, cur.volumes[0].position.vy) - 2);
    }
    c.vs_battle_drawSphereTerrainIntersection(@ptrCast(point), @ptrCast(m), scale);
    var cur = v.g.vs_battle_targetSphere().*.?;
    stick_x = (@as(c_int, cur.cursorOffset.vec.vx) *% scale +% 0x800) >> 12;
    stick_y = (@as(c_int, cur.cursorOffset.vec.vz) *% scale +% 0x800) >> 12;
    point.vx = psx.conv(i16, @as(c_int, point.vx) +% ((stick_x *% m.m[0][0] +% stick_y *% m.m[2][0] +% 0x800) >> 12));
    point.vz = psx.conv(i16, @as(c_int, point.vz) +% ((stick_x *% m.m[0][2] +% stick_y *% m.m[2][2] +% 0x800) >> 12));
    var value = c._getCollisionMapDimensions(0);
    const width: c_int = (value & 0xFFFF) * 8;
    const depth: c_int = (value >> 16) *% 8;
    if (psx.conv(c_uint, @as(c_int, point.vx)) >= psx.conv(c_uint, width) or psx.conv(c_uint, @as(c_int, point.vz)) >= psx.conv(c_uint, depth)) {
        if (point.vx < 0) {
            point.vx = 0;
        }
        if (point.vx >= width) {
            point.vx = psx.conv(i16, width - 1);
        }
        if (point.vz < 0) {
            point.vz = 0;
        }
        if (point.vz >= depth) {
            point.vz = psx.conv(i16, depth -% 1);
        }
        cur = v.g.vs_battle_targetSphere().*.?;
        stick_x = @as(c_int, point.vx) - cur.volumes[0].position.vx;
        stick_y = @as(c_int, point.vz) - cur.volumes[0].position.vz;
        value = @divTrunc(@as(c_int, m.m[0][0]) * m.m[2][2] - @as(c_int, m.m[0][2]) * m.m[2][0] + 0xFFF, 4096); // i16 products: no overflow
        if (scale != 0 and value != 0) {
            cur.cursorOffset.vec.vx = psx.conv(i16, @divTrunc(@divTrunc(stick_x *% m.m[2][2] -% stick_y *% m.m[2][0], value) << 12, scale));
            cur.cursorOffset.vec.vz = psx.conv(i16, @divTrunc(@divTrunc(-%stick_x *% m.m[0][2] +% stick_y *% m.m[0][0], value) << 12, scale));
        }
        stick_x = (@as(c_int, cur.cursorOffset.vec.vx) *% scale +% 0x800) >> 12;
        stick_y = (@as(c_int, cur.cursorOffset.vec.vz) *% scale +% 0x800) >> 12;
        point.vx = psx.conv(i16, @as(c_int, cur.volumes[0].position.vx) +% ((stick_x *% m.m[0][0] +% stick_y *% m.m[2][0] +% 0x800) >> 12));
        point.vz = psx.conv(i16, @as(c_int, cur.volumes[0].position.vz) +% ((stick_x *% m.m[0][2] +% stick_y *% m.m[2][2] +% 0x800) >> 12));
    }
    c.vs_battle_drawSpherePositionCursor(@ptrCast(point), lock_pitch);
    cur = v.g.vs_battle_targetSphere().*.?;
    if ((cur.volumes[1].kind & 0x80) == 0) {
        cur.volumes[1].rangeKind = 0;
        const words: *align(2) const [2]c_int = @ptrCast(point);
        stick_x = words[0];
        stick_y = words[1];
        const target: *align(2) [2]c_int = @ptrCast(&cur.volumes[1].position);
        target[0] = stick_x;
        target[1] = stick_y;
    }
    if (result != 0) {
        c.vs_battle_updateSphereTargetHighlights(@ptrCast(cur.targetList1), cur.areaTargetCount);
    }
    return result;
}

const btn = common.buttons;
