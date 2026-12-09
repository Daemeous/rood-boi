//! The rain: falling drops as lines, landed drops as splashes (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const gte = @import("common").gte;
const v = @import("views_146C");
const c = @import("c_146C");
const weather_item = @import("common").weather_item;

/// `ot + depth` with the C's 4-byte u_long entries.
fn ordering(scratch: *v.vs_scratch_t, depth: c_int) ?*anyopaque {
    return @ptrCast(psx.at(@as([*]u32, @ptrCast(@alignCast(psx.get(scratch.depthOt).?))), depth));
}

/// orig: vs_effects_drawRainParticles (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// For each of the vs_field_weatherParticleCount drops: a falling drop moves by the wind vs_field_weatherParameters per tick (its fall scaled by its
/// fallShift) and, when it projects on screen, is drawn as a semi-transparent line back along the wind; off screen (or
/// too near or far) it is recycled (vs_effects_initializeFallingWeatherParticle). A drop above the floor that was drawn on an odd slot lands
/// where its cell (vs_field_collisionCellAt) is not a hole, at the floor height (vs_field_floorHeightAt). A landed drop is drawn as a
/// growing splash quad (frame unkD / 2) and recycled after 8 frames or off screen.
pub fn vs_effects_drawRainParticles() callconv(.c) void {
    var vertices: [10]v.SVECTOR = undefined;
    var projection: c_int = undefined;
    const scratch = v.g.vs_scratch();
    const view = gte.viewOf(&v.g.vs_view().viewMatrix, gte.screenCurrent());
    const wind = v.g.vs_field_weatherParameters();
    weather_item.view(&view);
    const ticks: c_int = if (v.g.vs_field_areRoomUpdatesPaused().* == 0) (v.g.vs_gametime_tickspeed().* >> 1) else 0;
    weather_item.pool(ordering(scratch, 1536), 1, v.g.vs_field_weatherParticleCount().*, .{ wind[0], wind[1], wind[2] }, ticks);
    var particle: [*]v.D_800F1DD4_t = @ptrCast(v.g.vs_field_weatherParticles().*.?);
    var i: c_int = 0;
    while (i < v.g.vs_field_weatherParticleCount().*) : ({
        i += 1; // i < a short
        particle += 1;
    }) {
        const drop = &particle[0];
        if (drop.hasLanded == 0) {
            if (v.g.vs_field_areRoomUpdatesPaused().* == 0) {
                var j: c_int = 0;
                while (j < (v.g.vs_gametime_tickspeed().* >> 1)) : (j += 1) { // j < an int
                    // x86 shifts by the amount & 31 (fallShift is 0 or 2 here).
                    drop.positionY = psx.conv(i16, @as(c_int, drop.positionY) +% (@as(c_int, wind[1]) << @truncate(drop.fallShift)));
                    if (drop.fallShift == 0) {
                        drop.positionX = psx.conv(i16, @as(c_int, drop.positionX) +% wind[0]);
                        drop.positionZ = psx.conv(i16, @as(c_int, drop.positionZ) +% wind[2]);
                    }
                }
            }
            drop.fallShift = 2;
            var sxy0: c_int = 0;
            const dropProjected = gte.project(&view, drop);
            sxy0 = dropProjected.sxy;
            const depth: c_int = @intCast(dropProjected.otz);
            if (psx.conv(u16, @as(c_int, psx.conv(i16, sxy0)) +% 639) < 1599 and depth < 2048) {
                if (psx.conv(c_uint, (sxy0 >> 16 & 0xFFFF) - 1) < 239 and psx.conv(i16, sxy0) > 0 and
                    psx.conv(i16, sxy0) < 320 and depth > 4)
                {
                    // The drop: a semi-transparent shaded line back along the wind, made by the renderer (weather_native.inc), which projects
                    // both ends; left out of the hardware picture where room geometry hides it (environment.cpp), as it always was.
                    const place = [3]c_int{ drop.positionX, drop.positionY, drop.positionZ };
                    const hidden = c.pc_weather_drop_hidden(place[0], place[1], place[2]) != 0;
                    weather_item.drop(ordering(scratch, depth), place, .{
                        @as(c_int, psx.conv(i16, place[0] -% wind[0])),
                        @as(c_int, psx.conv(i16, place[1] -% wind[1])),
                        @as(c_int, psx.conv(i16, place[2] -% wind[2])),
                    }, hidden);
                    c.pc_insert_tpage(depth, 96);
                    drop.fallShift = 0;
                }
            } else {
                c.vs_effects_initializeFallingWeatherParticle(@ptrCast(drop));
            }
            if (drop.positionY > 0) {
                if (drop.fallShift == 0 and (i & 1) != 0) {
                    const cell = c.vs_field_collisionCellAt(psx.conv(c_uint, @divTrunc(@as(c_int, drop.positionX), 128)), psx.conv(c_uint, @divTrunc(@as(c_int, drop.positionZ), 128)), 0);
                    if (cell != null and (@as(*u32, @ptrCast(@alignCast(cell))).* & 31) != 31) {
                        drop.hasLanded = 1;
                        projection = (@as(c_int, c.vs_field_floorHeightAt(drop.positionX, drop.positionZ)) << 17) >> 17;
                        drop.positionY = psx.conv(i16, projection);
                    } else {
                        c.vs_effects_initializeFallingWeatherParticle(@ptrCast(drop));
                    }
                } else {
                    c.vs_effects_initializeFallingWeatherParticle(@ptrCast(drop));
                }
            }
        } else {
            const corners = [4][2]c_int{ .{ -24, -24 }, .{ 24, -24 }, .{ -24, 24 }, .{ 24, 24 } };
            for (corners, 0..) |corner, k| {
                vertices[k].vx = psx.conv(i16, @as(c_int, drop.positionX) +% corner[0]);
                vertices[k].vy = drop.positionY;
                vertices[k].vz = psx.conv(i16, @as(c_int, drop.positionZ) +% corner[1]);
            }
            // The slot is the fourth corner's depth (RotTransPers4); the renderer projects the corners itself.
            var depth: c_int = 0;
            for (vertices[0..4]) |*vertex| {
                depth = @intCast(gte.project(&view, vertex).otz);
            }
            depth -%= 64;
            if (psx.conv(c_uint, depth -% 1) < 2047) {
                // A semi-transparent splash quad: frame unkD / 2 of the strip, made by the renderer.
                const place = [3]c_int{ drop.positionX, drop.positionY, drop.positionZ };
                const hidden = c.pc_weather_drop_hidden(place[0], place[1], place[2]) != 0;
                weather_item.splash(ordering(scratch, depth), place, @as(c_int, drop.swayPhase >> 1), hidden);
                if (v.g.vs_field_areRoomUpdatesPaused().* == 0) {
                    drop.swayPhase = psx.conv(u8, @as(c_int, drop.swayPhase) +% (v.g.vs_gametime_tickspeed().* >> 1));
                }
                if (drop.swayPhase >= 8) {
                    c.vs_effects_initializeFallingWeatherParticle(@ptrCast(drop));
                }
            } else {
                c.vs_effects_initializeFallingWeatherParticle(@ptrCast(drop));
            }
        }
    }
}
