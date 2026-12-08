//! Aims the destination of a movement from a source position at an angle and distance,
//! walking inwards until the step is clear and clamping to the battle bounds
//! (pc/src/game/BATTLE/BATTLE.PRG/771A8.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const psx = common.psx;
const v = @import("views_771A8");
const c = @import("c_771A8");

/// orig: vs_battle_aiProjectClearRadialDestination (pc/src/game/BATTLE/BATTLE.PRG/771A8.c)
/// Sets the state's destination to the nearest clear cell along a heading from the source, clamped to the bounds.
pub fn vs_battle_aiProjectClearRadialDestination(state: ?*v.vs_battle_aiState, source: v.vs_battle_movementPosition, angle: c_int, distance: c_uint) callconv(.c) void {
    var dest = v.vs_battle_movementPosition{ .raw = 0 };

    const heading: c_int = (0 -% angle +% 0xC00) & 0xFFF;
    const step: c_uint = distance >> 3;
    var remaining: c_uint = distance;

    var i: c_int = 0;
    while (i < 8) : ({
        i += 1;
        remaining -%= step;
    }) {
        const x: c_int = (@as(c_int, @bitCast(remaining *% @as(c_uint, @bitCast(fixed_angle.cosineQ12(heading))))) >> 12) +% 64;
        const sx: c_int = @as(c_int, psx.getBits(&source.p, "x"));
        psx.setBits(&dest.p, "x", psx.conv(u8, ((sx *% 128) +% x) >> 7));

        const z: c_int = (@as(c_int, @bitCast(remaining *% @as(c_uint, @bitCast(fixed_angle.sineQ12(heading))))) >> 12) +% 64;
        const sz: c_int = @as(c_int, psx.getBits(&source.p, "z"));
        psx.setBits(&dest.p, "z", psx.conv(u8, ((sz *% 128) +% z) >> 7));

        if (c.vs_battle_aiDestinationOccupancy(@ptrCast(state), dest.raw) > 0) break;
    }

    const bounds = v.g.vs_battle_aiRoomAiState().*.?;
    if (@as(c_int, psx.getBits(&dest.p, "x")) < @as(c_int, bounds.minX)) {
        psx.setBits(&dest.p, "x", bounds.minX);
    } else if (@as(c_int, psx.getBits(&dest.p, "x")) > @as(c_int, bounds.maxX)) {
        psx.setBits(&dest.p, "x", bounds.maxX);
    }
    if (@as(c_int, psx.getBits(&dest.p, "z")) < @as(c_int, bounds.minZ)) {
        psx.setBits(&dest.p, "z", bounds.minZ);
    } else if (@as(c_int, psx.getBits(&dest.p, "z")) > @as(c_int, bounds.maxZ)) {
        psx.setBits(&dest.p, "z", bounds.maxZ);
    }

    state.?.destination168.movementPosition = dest;
}
