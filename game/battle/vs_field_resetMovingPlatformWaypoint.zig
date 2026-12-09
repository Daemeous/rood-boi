//! Room section 12 path entries: restarts one entry at a step (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_resetMovingPlatformWaypoint (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Restarts room section 12 entry arg0 at step arg1 (-1: its stored step) and sets its position from that step.
pub fn vs_field_resetMovingPlatformWaypoint(arg0: c_int, arg1: c_int) callconv(.c) void {
    const sections = psx.get(v.g.vs_battle_roomData().section12);
    if (sections == null) return;

    const s0 = psx.at(sections.?, arg0);
    var target: c_int = arg1;
    if (target == -1) target = @as(c_int, psx.getBits(s0, "terminalWaypoint"));
    if (target < 0) return;

    psx.setBits(s0, "isHidden", 0);
    psx.setBits(s0, "unk4_1", 0);
    psx.setBits(s0, "currentWaypoint", psx.conv(u2, target));
    psx.setBits(s0, "startWaypoint", psx.conv(u2, target));
    psx.setBits(s0, "currentSegment", psx.conv(u3, target));
    psx.setBits(s0, "motionTicks", 0);
    psx.setBits(s0, "isWaiting", 0);

    s0.positionX = s0.waypoints[psx.getBits(s0, "currentWaypoint")].vx;
    s0.positionY = s0.waypoints[psx.getBits(s0, "currentWaypoint")].vy;
    s0.positionZ = s0.waypoints[psx.getBits(s0, "currentWaypoint")].vz;

    if (psx.getBits(s0, "startWaypoint") == psx.getBits(s0, "endWaypoint")) {
        psx.setBits(s0, "isMovingForward", 0);
        psx.setBits(s0, "currentWaypoint", psx.conv(u2, @as(c_int, psx.getBits(s0, "currentWaypoint")) -% 1));
    } else {
        psx.setBits(s0, "isMovingForward", 1);
        psx.setBits(s0, "currentWaypoint", psx.conv(u2, @as(c_int, psx.getBits(s0, "currentWaypoint")) +% 1));
    }

    const temp = c.vs_field_findRoomGeometryGroup(@as(c_int, psx.getBits(s0, "sceneObjectId")));
    if (temp != null) {
        temp[1] = @divTrunc(s0.positionX, 4096);
        temp[2] = -%@divTrunc(s0.positionY, 4096);
        temp[3] = @divTrunc(s0.positionZ, 4096);
    }
}
