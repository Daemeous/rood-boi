//! A flying or climbing actor's step toward its destination tile: hovers
//! onto ledges, settles on the destination, and arcs over obstacles
//! (pc/src/game/BATTLE/BATTLE.PRG/771A8.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const pad = @import("common").pad;
const psx = common.psx;
const v = @import("views_771A8");
const c = @import("c_771A8");

fn abs(x: c_int) c_int {
    return if (x >= 0) x else -%x;
}

/// The collision grid's tile (scratchpad 0x1F8003C0, rows of 32).
fn gridTile(z: c_int, x: c_int) u16 {
    const rows: [*][32]u16 = pad.nav.cells.?;
    return psx.at(psx.at(rows, z), x).*;
}

fn stepActor(id: u8) *v.movementStepActor {
    return @ptrCast(v.g.vs_actors_actorRecords()[id].?);
}

/// The C's `fall:` tail.
fn fall(s: *v.vs_battle_aiState, mode: c_int) void {
    s.moveY = -4096;
    s.moveZ = 0;
    s.moveX = 0;
    c.vs_battle_aiIssueActorCommand(@ptrCast(s), mode);
}

/// The C's `recover:` tail.
fn recover(s: *v.vs_battle_aiState) void {
    c.vs_battle_aiRecoverMovement(@ptrCast(s));
}

/// orig: vs_battle_aiUpdateFlightMovement (pc/src/game/BATTLE/BATTLE.PRG/771A8.c)
/// One movement step of a flying `state` taking `action`: onto a ledge, onto the destination, along a wall (5) or over an obstacle (7).
pub fn vs_battle_aiUpdateFlightMovement(state: ?*v.vs_battle_aiState, action: c_int) callconv(.c) void {
    const s = state.?;
    var step: c_int = undefined;
    var mode: c_int = undefined;

    if (c.vs_battle_aiUpdateFlightGroundTransition(@ptrCast(s), action, 1) != 0) {
        return;
    }
    if (psx.get(s.object.movementCheckObject).?.flags & 0x200000 == 0) {
        c.vs_battle_aiBeginAlternateTerrainMovement(@ptrCast(s));
        return;
    }
    s.flags4.b[3] = 1;
    if (c.vs_battle_aiPickArmedReaction(@ptrCast(s), &step, &mode) == 0) {
        return recover(s);
    }
    var x: c_int = @as(c_int, s.destination168.directionalCachePoint.p.x) * 128 + 64;
    var z: c_int = @as(c_int, s.destination168.directionalCachePoint.p.z) * 128 + 64;
    var angle: c_int = fixed_angle.atan2Angle(@as(c_int, s.position.step.p.x) -% x, @as(c_int, s.position.v.vz) -% z);
    angle &= 0xFFF;
    if (s.flags0.b[0] != 0 and c.vs_core_mathSquaredTileDistance(s.tile.cache.raw, s.destination168.directionalCachePoint.raw) < 2 and
        gridTile(s.destination168.directionalCachePoint.p.z, s.destination168.directionalCachePoint.p.x) & 0x40 != 0)
    {
        const actorY: c_int = stepActor(s.actorId).y;
        var rise: c_int = c.vs_field_groundHeightAtPackedTile(s.tile.cache.raw);
        var selectedHeight: c_int = undefined;
        if (actorY >= rise) {
            selectedHeight = rise +% s.heightBE;
        } else if (v.g.vs_battle_aiRoomAiState().*.?.flightCeiling != 0 and v.g.vs_battle_aiRoomAiState().*.?.flightCeiling >= actorY) {
            selectedHeight = v.g.vs_battle_aiRoomAiState().*.?.flightCeiling;
        } else {
            selectedHeight = psx.conv(i16, actorY);
        }
        rise = selectedHeight -% s.position.step.p.y;
        if (abs(rise) < step) {
            angle = @as(c_int, s.tile.cache.p.x) * 128 + 64;
            const centerZ: c_int = @as(c_int, s.tile.cache.p.z) * 128 + 64;
            const centerAngle = fixed_angle.atan2Angle(@as(c_int, s.position.step.p.x) -% angle, @as(c_int, s.position.v.vz) -% centerZ);
            s.moveY = selectedHeight << 12;
            const heading: c_int = (-%centerAngle +% 4096 * 3 / 4) & 0xFFF;
            const offsetX: c_int = @as(c_int, s.position.step.p.x) -% angle;
            if (abs(offsetX) < step) {
                s.moveX = angle << 12;
            } else {
                s.moveX = (@as(c_int, s.position.step.p.x) << 12) +% step *% fixed_angle.cosineQ12(heading);
            }
            const offsetZ: c_int = @as(c_int, s.position.v.vz) -% centerZ;
            s.moveZ = if (abs(offsetZ) < step) centerZ << 12 else (@as(c_int, s.position.v.vz) << 12) +% step *% fixed_angle.sineQ12(heading);
            c.vs_battle_aiIssueActorCommand(@ptrCast(s), 8);
            return;
        }
        s.moveY = rise;
        s.moveZ = 0;
        s.moveX = 0;
        if (s.moveY > 0 and c.vs_battle_aiFlightDirectionObstruction(@ptrCast(s), 0, 0) != 0) {
            s.moveY = 0;
        }
        c.vs_battle_aiIssueActorCommand(@ptrCast(s), mode);
        return;
    }
    if ((s.tile.cache.raw & 0xFF00FF) == (s.destination168.directionalCachePoint.raw & 0xFF00FF)) {
        if (s.flags0.b[0] == 0 or c.vs_battle_aiFlightDirectionObstruction(@ptrCast(s), 0, 0) != 0) {
            return recover(s);
        }
        var floorY: c_int = s.heightBE;
        const actor = stepActor(s.actorId);
        if (gridTile(s.destination168.directionalCachePoint.p.z, s.destination168.directionalCachePoint.p.x) & 0x20 == 0) {
            floorY +%= c.vs_field_groundHeightAtPackedTile(s.destination168.directionalCachePoint.raw);
        }
        const tileX: c_int = @as(c_int, s.destination168.directionalCachePoint.p.x) * 128;
        const deltaX: c_int = @as(c_int, s.position.step.p.x) - 64;
        s.moveX = tileX -% deltaX;
        const tileZ: c_int = @as(c_int, s.destination168.directionalCachePoint.p.z) * 128;
        const deltaZ: c_int = @as(c_int, s.position.v.vz) - 64;
        s.moveZ = tileZ -% deltaZ;
        s.moveY = floorY -% s.position.step.p.y;
        if ((s.destination168.directionalCachePoint.raw & 0xFF00FF) == (actor.tile.raw & 0xFF00FF)) {
            s.moveY = @as(c_int, actor.y) - (@as(c_int, actor.height) >> 1) - s.position.step.p.y;
        }
        if (s.moveY > 0 and floorY < @as(c_int, s.position.step.p.y) +% step) {
            s.moveY = 0;
        }
        if (abs(s.moveX) < step) {
            s.moveX = 0;
        }
        if (abs(s.moveZ) < step) {
            s.moveZ = 0;
        }
        c.vs_battle_aiIssueActorCommand(@ptrCast(s), mode);
        return;
    }
    c.vs_battle_aiResolveDirectionalMovement(@ptrCast(s), angle, 2);
    switch (pad.move.command) {
        5 => {
            angle = @as(c_int, s.heading) *% (4096 / 8);
            if (c.vs_battle_aiLowestReachableGroundHeight(@ptrCast(s), @bitCast(angle)) +% s.heightBE < s.position.step.p.y) {
                return fall(s, mode);
            }
            angle = -%angle;
            angle +%= 4096 * 3 / 4;
            angle &= 0xFFF;
            s.moveY = 0;
            s.moveX = fixed_angle.cosineQ12(angle);
            s.moveZ = fixed_angle.sineQ12(angle);
            c.vs_battle_aiIssueActorCommand(@ptrCast(s), mode);
            return;
        },
        7 => {
            var height: c_int = c.vs_field_groundHeightAtPackedTile(s.destination168.directionalCachePoint.raw) +% s.heightBE;
            const px: c_int = @intCast(s.position.step.raw & 0xFFFF);
            const py: c_int = @as(c_int, @bitCast(s.position.step.raw)) >> 16;
            const pz: c_int = s.position.v.vz;
            var ground: c_int = c.vs_battle_aiMinimumAiGroundHeightAlongSegment(px, pz, x, z) +% s.clearance;
            if (v.g.vs_battle_aiRoomAiState().*.?.flightCeiling != 0) {
                ground = if (ground < v.g.vs_battle_aiRoomAiState().*.?.flightCeiling) v.g.vs_battle_aiRoomAiState().*.?.flightCeiling else ground;
            }
            const top: c_int = c.vs_battle_aiLowestReachableGroundHeight(@ptrCast(s), @bitCast(angle)) +% s.heightBE;
            ground = if (top > ground) ground else top;
            const distance: c_uint = @bitCast(c.vs_gte_rsqrt(@bitCast(c.vs_core_mathSquaredVectorLength(x -% px, 0, z -% pz))));
            var value: c_int = height +% ground;
            // value 0 divides by zero in the C too (SIGFPE).
            const denom: c_uint = @as(c_uint, @bitCast(c.vs_gte_rsqrt(@divTrunc(value << 12, value) << 12))) +% 4096;
            if (denom == 0) {
                c.vs_battle_aiUpdateFlightDirectionalMovement(@ptrCast(s), angle);
                return;
            }
            value = @bitCast((distance << 12) / denom);
            const square: c_uint = @as(c_uint, @bitCast(value)) *% @as(c_uint, @bitCast(value));
            const diff: c_int = py -% ground;
            const offset: c_int = abs(diff);
            if (py +% step < ground) {
                if (step < height -% py) {
                    s.moveY = height -% py;
                } else {
                    s.moveY = 0;
                }
                s.moveX = x -% px;
                s.moveZ = z -% pz;
                c.vs_battle_aiIssueActorCommand(@ptrCast(s), mode);
                s.counter = 0;
                return;
            }
            if (@as(c_uint, @bitCast(step)) >= distance) {
                c.vs_battle_aiUpdateFlightDirectionalMovement(@ptrCast(s), angle);
                return;
            }
            height = @bitCast(@as(c_uint, @bitCast(offset *% (step -% value) *% (step -% value))) / square +% @as(c_uint, @bitCast(ground)));
            angle = -%angle;
            angle +%= 4096 * 3 / 4;
            angle &= 0xFFF;
            x = (px << 12) +% step *% fixed_angle.cosineQ12(angle);
            z = (pz << 12) +% step *% fixed_angle.sineQ12(angle);
            if (height < ground) {
                height = ground;
            } else if (top < height) {
                if (ground < py) {
                    return fall(s, mode);
                }
                height = top;
            }
            const dy: c_int = height -% py;
            s.counter = 0;
            if (step < abs(dy)) {
                s.moveX = (x >> 12) -% px;
                s.moveZ = (z >> 12) -% pz;
                s.moveY = dy;
                c.vs_battle_aiIssueActorCommand(@ptrCast(s), mode);
            } else {
                s.moveX = x;
                s.moveY = height << 12;
                s.moveZ = z;
                c.vs_battle_aiIssueActorCommand(@ptrCast(s), 8);
            }
            return;
        },
        else => {},
    }
}
