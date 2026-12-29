//! Terrain movement: steers a movement state toward its destination tile (pc/src/game/BATTLE/BATTLE.PRG/771A8.c).
const fixed_angle = @import("common").fixed_angle;
const nav_grid = @import("nav_grid.zig");
const pad = @import("common").pad;
const v = @import("views_771A8");
const c = @import("c_771A8");

/// Navigation area encoded in the low nibble of a tile.
fn terrainTile(z: u8, x: u8) c_int {
    return @as(c_int, nav_grid.flagsAt(pad.nav.cells.?, x, z)) & 15;
}

/// orig: vs_battle_aiUpdateNavigationAreaMovement (pc/src/game/BATTLE/BATTLE.PRG/771A8.c)
/// Steps a terrain movement toward its destination, rerouting when the terrain class changes ahead.
pub fn vs_battle_aiUpdateNavigationAreaMovement(state: ?*v.vs_battle_aiState) callconv(.c) void {
    const st = state.?;
    const active: u8 = 1;
    st.flags4.b[0] = 0;
    st.flags4.b[1] = active;
    if (st.f1A != 0) {
        c.vs_battle_aiMoveWithHeightFilteredDirections(@ptrCast(st));
        return;
    }
    const current = terrainTile(st.tile.terrain.p.z, st.tile.terrain.p.x);
    const next = terrainTile(st.destination168.terrainMovementPoint.p.z, st.destination168.terrainMovementPoint.p.x);
    var at_move = false;
    if (current != next) {
        if (st.f29 != 0) {
            const mode = c.vs_battle_aiResolveNavigationAreaRoute(@ptrCast(st), current, next);
            if (mode == 6) {
                st.moveX = (@as(c_int, st.destination168.terrainMovementPoint.p.x) << 7) +% 64;
                st.moveZ = (@as(c_int, st.destination168.terrainMovementPoint.p.z) << 7) +% 64;
                if (terrainTile(st.destination168.terrainMovementPoint.p.z, st.destination168.terrainMovementPoint.p.x) == terrainTile(st.tile.terrain.p.z, st.tile.terrain.p.x)) {
                    at_move = true;
                }
            } else {
                c.vs_battle_aiRebuildMovementFlags(@ptrCast(st));
                if (mode == 5) {
                    c.vs_battle_aiBeginAiGroundMovement(@ptrCast(st), @as(c_int, st.heading) << 9);
                } else {
                    c.vs_battle_aiIssueActorCommand(@ptrCast(st), mode);
                }
                return;
            }
        }
        if (!at_move) {
            st.flags0.b[2] = active;
            pad.move.cache.bits.flyTested = 0;
        }
    }
    // move:
    const heading = fixed_angle.atan2Angle(
        @as(c_int, st.position.xyz[0]) -% st.moveX,
        @as(c_int, st.position.xyz[2]) -% st.moveZ,
    ) & 0xFFF;
    c.vs_battle_aiResolveDirectionalMovement(@ptrCast(st), heading, 0);
}
