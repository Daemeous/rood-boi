//! Falling particle quads: projects each live particle, builds its quad from two projected points and links it into the ordering table (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const gte = @import("common").gte;
const v = @import("views_146C");
const c = @import("c_146C");
const weather_item = @import("common").weather_item;

/// `ot + depth` with the C's 4-byte u_long entries.
fn ordering(scratch: *v.vs_scratch_t, depth: c_int) ?*anyopaque {
    return @ptrCast(psx.at(@as([*]u32, @ptrCast(@alignCast(psx.get(scratch.depthOt).?))), depth));
}

/// orig: vs_effects_drawRisingEmberParticles (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Projects every live particle, builds its quad from two projected points and links it into the ordering table.
pub fn vs_effects_drawRisingEmberParticles() callconv(.c) void {
    const scratch = v.g.vs_scratch();
    const view = gte.viewOf(&v.g.vs_view().viewMatrix, gte.screenCurrent());
    weather_item.view(&view);
    const edges = psx.worldViewSpan();
    const ticks: c_int = if (v.g.vs_field_areRoomUpdatesPaused().* == 0) 1 else 0;
    weather_item.pool(ordering(scratch, 1536), 4, v.g.vs_field_weatherParticleCount().*, .{ 0, -64 *% v.g.vs_gametime_tickspeed().*, 0 }, ticks);
    const base: ?*v.D_800F1DD4_t = v.g.vs_field_weatherParticles().*;
    var i: c_int = 0;
    while (i < @as(c_int, v.g.vs_field_weatherParticleCount().*)) : (i +%= 1) {
        const particle: *v.D_800F1DD4_t = psx.at(base.?, i);
        if (particle.hasLanded != 0) continue;
        if (v.g.vs_field_areRoomUpdatesPaused().* == 0) {
            particle.positionY = psx.conv(i16, @as(c_int, particle.positionY) -% (@as(c_int, particle.speed) *% v.g.vs_gametime_tickspeed().*));
            if (@as(c_int, particle.positionY) < -1024) c.vs_effects_resetRisingEmberParticle(psx.cptr(c.D_800F1DD4_t, particle));
        }
        var sxy1: c_int = 0;
        v.g.pc_gte_anchored().* +%= 1;
        const first = gte.project(&view, particle);
        v.g.pc_gte_anchored().* -%= 1;
        sxy1 = first.sxy;
        var depth: c_int = @intCast(first.otz);
        const x1: c_int = psx.conv(i16, sxy1);
        const y1: c_int = psx.conv(i16, sxy1 >> 16);

        const y1m: c_uint = psx.conv(c_uint, @as(c_int, psx.conv(u16, y1)) -% 1);
        if (y1m >= 239 or x1 <= edges[0] or x1 >= edges[1] or depth <= 64 or depth >= 2048) continue;

        particle.positionY = psx.conv(i16, @as(c_int, particle.positionY) +% 192);
        v.g.pc_gte_anchored().* +%= 1;
        const second = gte.project(&view, particle);
        v.g.pc_gte_anchored().* -%= 1;
        depth = @intCast(second.otz);
        particle.positionY = psx.conv(i16, @as(c_int, particle.positionY) -% 192);

        // The streak, a semi-transparent shaded quad from the first point to the second, is made by the renderer (weather_native.inc).
        const ot = ordering(scratch, depth);
        weather_item.streak(ot, particle);
        _ = c.pc_insert_tpage(depth, 32);
    }
}
