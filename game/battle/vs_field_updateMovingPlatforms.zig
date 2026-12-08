//! The room's moving objects (section 12) stepped along their paths (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const MovingPlatform = @import("mpd_moving_platform.zig").MovingPlatform;
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_platformBounceOffsets (146C.c's file `static short const`, in .rodata: not compared state, PORTING.md §6.3).
/// Its 7 entries and the 0 after them: the C reads index 7 (vs_field_platformBounceFrames's counters stop at 7), past the table,
/// into the padding before the next table (0 in BATTLE.PRG and in the PC builds' rodata).
const heights = [8]i16{ 8, 14, 16, 11, 7, 3, 1, 0 };

/// orig: vs_field_updateMovingPlatforms (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// While the lights timer vs_field_platformFreezeFrames runs, counts it down (flickering the lights under 30 on odd frames, off at 0)
/// and nothing else. Otherwise each section-12 object not hidden (unk0_9) and not parked moves per tick: rising to
/// height 7, then either sliding by its leg's velocity (backed out when vs_field_checkPlatformActorObstruction reports a collision; at the
/// leg's length it snaps to its next stop) or pausing at the stop (then turning to the next leg, ping-ponging
/// between stop 0 and unk0_10). Its scene object (vs_field_findRoomGeometryGroup) follows it, or is hidden (0x100).
pub fn vs_field_updateMovingPlatforms() callconv(.c) c_int {
    var point: v.SVECTOR = undefined;
    const room = v.g.vs_battle_roomData();
    if (v.g.vs_field_areRoomUpdatesPaused().* != 0 or psx.get(room.section12) == null or @as(u8, @bitCast(v.g.vs_field_areMovingPlatformsPaused().*)) != 0) {
        return 0; // a bare `return;` in the C: its object returns 0
    }
    const ticks = v.g.vs_gametime_tickspeed().* >> 1;
    if (v.g.vs_field_platformFreezeFrames().* > 0) {
        v.g.vs_field_platformFreezeFrames().* = psx.conv(i16, @as(c_int, v.g.vs_field_platformFreezeFrames().*) -% ticks);
        if (v.g.vs_field_platformFreezeFrames().* < 30 and v.g.vs_main_frameBuf().* != 0) {
            c.vs_field_setPlatformFreezeAppearance(@intFromBool(v.g.vs_field_isPlatformFreezeTintActive().* == 0));
        }
        if (v.g.vs_field_platformFreezeFrames().* <= 0) {
            c.vs_field_setPlatformFreezeAppearance(0);
            v.g.vs_field_platformFreezeFrames().* = 0;
        }
        return 0; // a bare `return;` in the C: its object returns 0
    }
    var object: [*]MovingPlatform = @ptrCast(psx.get(room.section12).?);
    const count = psx.conv(c_int, room.header.section12Len / @sizeOf(MovingPlatform));
    const counters = v.g.vs_field_platformBounceFrames();
    var i: c_int = 0;
    while (i < count) : ({
        i += 1; // i < count
        object += 1;
    }) {
        const o = &object[0];
        if (!o.path.isHidden) {
            if (!o.path.isLooping or o.motion.controlState != 0x7F) {
                var tick: c_int = 0;
                while (tick < (v.g.vs_gametime_tickspeed().* >> 1)) : (tick += 1) { // tick < an int
                    const height: c_uint = counters[@intCast(i)];
                    if (height < 7) {
                        counters[@intCast(i)] = psx.conv(u8, height +% psx.conv(c_uint, v.g.vs_gametime_tickspeed().* >> 1));
                        if (counters[@intCast(i)] >= 8) {
                            counters[@intCast(i)] = 7;
                        }
                    }
                    // The 3-bit segment index is unchecked in the original.
                    if (!o.motion.isWaiting) {
                        const velocity = psx.at(&o.segmentVelocities, o.path.currentSegment);
                        o.positionX +%= velocity.vx;
                        o.positionY +%= velocity.vy;
                        o.positionZ +%= velocity.vz;
                        point.vy = psx.conv(i16, -%@divTrunc(o.positionY, 4096));
                        point.vx = psx.conv(i16, @divTrunc(o.positionX, 4096));
                        point.vz = psx.conv(i16, @divTrunc(o.positionZ, 4096));
                        if (c.vs_field_checkPlatformActorObstruction(i +% 2, @ptrCast(&point)) != 0) {
                            const back = psx.at(&o.segmentVelocities, o.path.currentSegment);
                            o.positionX -%= back.vx;
                            o.positionY -%= back.vy;
                            o.positionZ -%= back.vz;
                        } else {
                            o.motion.motionTicks = o.motion.motionTicks +% 1;
                            if (@as(c_int, o.motion.motionTicks) >= psx.at(&o.segmentVelocities, o.path.currentSegment).pad) {
                                o.motion.motionTicks = 0;
                                o.motion.isWaiting = true;
                                o.positionX = o.waypoints[o.path.currentWaypoint].vx;
                                o.positionY = o.waypoints[o.path.currentWaypoint].vy;
                                o.positionZ = o.waypoints[o.path.currentWaypoint].vz;
                                if (o.path.currentWaypoint == o.motion.terminalWaypoint) {
                                    @as(*u32, @ptrCast(&o.tileCell)).* |= 0x4000;
                                }
                            }
                        }
                    } else {
                        o.motion.motionTicks = o.motion.motionTicks +% 1;
                        if (@as(c_int, o.motion.motionTicks) >= o.waypoints[o.path.currentWaypoint].pad) {
                            o.motion.motionTicks = 0;
                            o.motion.isWaiting = false;
                            o.path.startWaypoint = o.path.currentWaypoint;
                            o.path.currentSegment = o.path.currentSegment +% 1;
                            @as(*u32, @ptrCast(&o.tileCell)).* &= ~@as(u32, 0x4000);
                            if (o.path.startWaypoint == 0) {
                                o.path.isMovingForward = true;
                                o.path.currentSegment = 0;
                            } else if (o.path.startWaypoint == o.path.endWaypoint) {
                                o.path.isMovingForward = false;
                            }
                            if (o.path.isMovingForward) {
                                o.path.currentWaypoint = o.path.currentWaypoint +% 1;
                            } else {
                                o.path.currentWaypoint = o.path.currentWaypoint -% 1;
                            }
                        }
                    }
                }
            }
            const scene = c.vs_field_findRoomGeometryGroup(o.path.sceneObjectId);
            if (scene != null) {
                scene[1] = @divTrunc(o.positionX, 4096);
                const y = @divTrunc(o.positionY, 4096);
                // vs_field_platformBounceFrames's counters are 0..7: larger would read further past the table (the port traps).
                const lifted = psx.conv(c_uint, @as(c_int, heights[counters[@intCast(i)]]) -% y);
                scene[2] = @bitCast(lifted);
                scene[3] = @divTrunc(o.positionZ, 4096);
                scene[0] &= ~@as(c_int, 0x100);
            }
        } else {
            const scene = c.vs_field_findRoomGeometryGroup(o.path.sceneObjectId);
            if (scene != null) {
                scene[0] |= 0x100;
            }
        }
    }
    return 0; // the C falls off its end: its object returns 0
}
