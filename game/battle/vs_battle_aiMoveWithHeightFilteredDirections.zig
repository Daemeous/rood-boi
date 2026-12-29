//! Marks a terrain tile while the movement state's facing is computed, then
//! restores it (pc/src/game/BATTLE/BATTLE.PRG/771A8.c).
const fixed_angle = @import("common").fixed_angle;
const actor_command = @import("actor_command.zig");
const psx = @import("common").psx;
const pad = @import("common").pad;
const v = @import("views_771A8");
const c = @import("c_771A8");

/// orig: vs_battle_aiMoveWithHeightFilteredDirections (pc/src/game/BATTLE/BATTLE.PRG/771A8.c)
/// Faces the actor of a terrain movement toward its target and sets its mode and angle.
pub fn vs_battle_aiMoveWithHeightFilteredDirections(state: ?*v.vs_battle_aiState) callconv(.c) void {
    const s = state.?;

    const width: usize = pad.move.width;
    const inside = s.tile.terrain.p.x < width and s.tile.terrain.p.z < pad.move.depth;
    // (outside the map there is no tile whose directions the heights could close: all are blocked)
    const tile: ?*u8 = if (inside) &pad.nav.bitmap.?[@as(usize, s.tile.terrain.p.z) * width + s.tile.terrain.p.x] else null;
    const old: c_int = if (tile) |t| t.* else 0;
    const actor = psx.get(s.actor);

    if (tile) |t| t.* = c.vs_battle_aiFilterDirectionsByGroundHeight(psx.conv(u8, old), s.tile.terrain.raw, @as(c_int, s.position.xyz[1]));
    c.vs_battle_aiResolveDirectionalMovement(@ptrCast(s),
        fixed_angle.atan2Angle(
            @as(c_int, s.position.xyz[0]) -% s.moveX,
            @as(c_int, s.position.xyz[2]) -% s.moveZ,
        ) & 0xFFF,
        0);
    if (tile) |t| t.* = psx.conv(u8, old);

    const mode: c_int = pad.move.command;
    // x86 masks a variable shift count to 5 bits; the C relies on that.
    const shift: u5 = @truncate(@as(u32, @bitCast(mode)));
    if (((@as(c_int, 0xA0) >> shift) & 1) != 0) {
        const cmd = actor_command.of(actor.?);
        cmd.opcode = 9;
        const heading = if (mode == 5) @as(c_int, s.heading) << 9 else @as(c_int, s.heading);
        cmd.arg0.halves[0] = psx.conv(u16, heading);
    }
}
