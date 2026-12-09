//! An action request aimed at a target, resolved by vs_battle_resolveActionTargets (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const fixed_angle = @import("common").fixed_angle;
const std = @import("std");
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_previewActionAgainstActor (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Builds a request for action `action` by actor `user` on `target`: for area kinds (2, 4, 6, 8: the action's
/// area at `to`; 11, 12: its range aimed from `from` to `to`) every limb of the target inside the area, for kinds
/// 5 and 7 limb `limb`, for 1..4 the target's own limb (defaultTargetLimb); resolves it into `result` (vs_battle_resolveActionTargets). Returns
/// the top byte of the action's cost for the user.
pub fn vs_battle_previewActionAgainstActor(action: c_int, user: c_int, target: c_int, limb: c_int, from: ?*v.SVECTOR, to: ?*v.SVECTOR, result: ?*v.vs_battle_ActionRequest) callconv(.c) c_int {
    // ROOD_PC: the request is cleared first (its unwritten parts were stack residue, pc/docs/Oracle.md).
    var request = std.mem.zeroes(v.vs_battle_ActionRequest);
    // The C declares `u_short sp870[2]` directly below `func_800C1564_t sp860` (the host compiler's layout, 0x2C and
    // 0x30 from the stack pointer), but vs_actors_getBoneEndpointByLimb writes three halfwords: the third overwrites the area's first two
    // bytes (shape and unk1) before vs_battle_isPointInTargetVolume reads both. The PS1 frame has 8 bytes there, so it does not; this keeps
    // the host C's behaviour (the enemies' casts the corpus recipes witness depend on it).
    var frame: extern struct { point: [2]u16, area: v.func_800C1564_t } = undefined;
    const area = &frame.area;
    const point = &frame.point;
    request.actionIndex = psx.conv(u16, action);
    request.primaryTarget.unk40 = 0;
    request.primaryTarget.target.targetActor = psx.conv(u8, user);
    request.targetCount = 0;
    // vs_main_actions has 256 entries in the views; the action index is not bounded by the C: psx.at.
    const spec = psx.at(v.g.actions(), action);
    switch (psx.getBits(spec, "category")) {
        11, 12 => {
            area.kind = psx.getBits(spec, "shape");
            area.rangeKind = 1;
            area.scale.values[0] = spec.rangeX;
            area.scale.values[1] = spec.rangeY;
            area.scale.values[2] = spec.rangeZ;
            const dx = @as(c_int, to.?.vx) - from.?.vx;
            const dz = @as(c_int, to.?.vz) - from.?.vz;
            area.angle = psx.conv(i16, fixed_angle.atan2Angle(dx, dz));
            const dy = @as(c_int, to.?.vy) - from.?.vy;
            const distance = c.vs_gte_rsqrt(dx *% dx +% dz *% dz);
            area.scale.values[3] = psx.conv(u8, @divTrunc(fixed_angle.atan2Angle(dy, distance), 16) +% 0x40);
            area.position = from.?.*;
        },
        2, 4, 6, 8 => {
            area.kind = spec.aoe_24 & 7;
            area.rangeKind = 1;
            area.scale.values[0] = spec.aoe_0;
            area.scale.values[1] = spec.aoe_8;
            area.scale.values[2] = spec.aoe_16;
            area.angle = 0;
            area.scale.values[3] = spec.aoe_24 & 0xF8;
            area.position = to.?.*;
        },
        else => {},
    }
    switch (psx.getBits(spec, "category")) {
        6, 8, 11, 12 => {
            var count: c_int = 0;
            var i: c_int = 0;
            while (i < 6) : (i += 1) { // i < 6
                if (c.vs_actors_getBoneEndpointByLimb(target, i, point, 2) >= 0 and c.vs_battle_isPointInTargetVolume(@ptrCast(area), point) != 0) {
                    // unk4C has 30 entries: at most 6 here
                    request.targets[@intCast(count)].unk40 = 0;
                    request.targets[@intCast(count)].target.targetActor = psx.conv(u8, target);
                    request.targets[@intCast(count)].target.targetLimb = psx.conv(i8, i);
                    count += 1;
                }
            }
            request.targetCount = psx.conv(u16, count);
        },
        5, 7 => {
            request.targets[0].unk40 = 0;
            request.targets[0].target.targetActor = psx.conv(u8, target);
            request.targets[0].target.targetLimb = psx.conv(i8, limb);
            request.targetCount = 1;
        },
        1, 2, 3, 4 => {
            request.targets[0].unk40 = 0;
            request.targets[0].target.targetActor = psx.conv(u8, target);
            request.targets[0].target.targetLimb = psx.conv(i8, psx.getBits(psx.get(psx.at(v.g.vs_battle_actors(), target).*.?.stats).?, "defaultTargetLimb"));
            request.targetCount = 1;
        },
        else => {},
    }
    c.vs_battle_resolveActionTargets(action, @ptrCast(result), @ptrCast(&request), 0);
    return c._getActionCost(psx.conv(c_uint, action), @ptrCast(psx.get(psx.at(v.g.vs_battle_actors(), user).*.?.stats)), 0) & @as(c_int, @bitCast(@as(c_uint, 0xFF000000)));
}
