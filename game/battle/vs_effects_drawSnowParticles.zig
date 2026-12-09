//! The snow: drifting flakes drawn as one or two tiles, landed flakes fading (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const nextRandom15 = @import("common").nextRandom15;
const fixed_angle = @import("common").fixed_angle;
const psx = @import("common").psx;
const gte = @import("common").gte;
const v = @import("views_146C");
const c = @import("c_146C");
const weather_item = @import("common").weather_item;

/// `ot + depth` with the C's 4-byte u_long entries.
fn ordering(scratch: *v.vs_scratch_t, depth: c_int) ?*anyopaque {
    return @ptrCast(psx.at(@as([*]u32, @ptrCast(@alignCast(psx.get(scratch.depthOt).?))), depth));
}

/// Projects a flake (anchored for the widescreen hook); its screen place as x low, y high in `sxy`.
fn project(view: *const gte.View, drop: *v.D_800F1DD4_t, sxy: *c_int, projection: *c_int, flags: *c_int) c_int {
    v.g.pc_gte_anchored().* +%= 1;
    const projected = gte.project(view, drop);
    v.g.pc_gte_anchored().* -%= 1;
    sxy.* = projected.sxy;
    projection.* = projected.ir0;
    flags.* = @bitCast(projected.flag);
    return @intCast(projected.otz);
}

/// orig: vs_effects_drawSnowParticles (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// For each of the vs_field_weatherParticleCount flakes: a falling flake (scaled by fallShift) drops with the wind, an unscaled one
/// drifts in a random walk (unkF) and sometimes flutters up (unkD, 32 ticks); on screen it is drawn as a white
/// tile and a second one offset by its slot's angle (sizes 2 and 1 alternating), off screen recycled
/// (vs_effects_initializeFallingWeatherParticle). A drawn flake above the floor on an odd slot lands at the floor height (vs_field_floorHeightAt). A landed
/// flake fades out over 8 frames as a grey tile.
pub fn vs_effects_drawSnowParticles() callconv(.c) void {
    var projection: c_int = undefined;
    var flags: c_int = undefined;
    const scratch = v.g.vs_scratch();
    const view = gte.viewOf(&v.g.vs_view().viewMatrix, gte.screenCurrent());
    const edges = psx.worldViewSpan();
    const wind = v.g.vs_field_weatherParameters();
    weather_item.view(&view);
    const ticks: c_int = if (v.g.vs_field_areRoomUpdatesPaused().* == 0) (v.g.vs_gametime_tickspeed().* >> 1) else 0;
    weather_item.pool(ordering(scratch, 1536), 2, v.g.vs_field_weatherParticleCount().*, .{ wind[0] >> 3, wind[1] >> 3, wind[2] >> 3 }, ticks);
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
                    if (drop.fallShift != 0) {
                        // x86 shifts by the amount & 31 (fallShift is 2 here).
                        drop.positionY = psx.conv(i16, @as(c_int, drop.positionY) +% (@as(c_int, wind[1]) << @truncate(drop.fallShift)));
                    } else {
                        drop.speed = psx.conv(u8, @as(c_int, drop.speed) +% ((nextRandom15() & 15) - 7));
                        drop.speed &= 127;
                        if (drop.swayPhase != 0) {
                            drop.positionX = psx.conv(i16, @as(c_int, drop.positionX) +% ((wind[0] >> 3) +% (fixed_angle.sineQ12(@as(c_int, drop.speed) << 5) >> 9)));
                            drop.positionZ = psx.conv(i16, @as(c_int, drop.positionZ) +% ((wind[2] >> 3) -% (fixed_angle.cosineQ12(@as(c_int, drop.speed) << 5) >> 9)));
                            drop.positionY = psx.conv(i16, @as(c_int, drop.positionY) -% (fixed_angle.sineQ12(@as(c_int, drop.swayPhase) << 6) >> 9));
                            drop.swayPhase +%= 1;
                            if (drop.swayPhase > 32) {
                                drop.swayPhase = 0;
                            }
                        } else {
                            drop.positionX = psx.conv(i16, @as(c_int, drop.positionX) +% ((wind[0] >> 3) +% (fixed_angle.sineQ12(@as(c_int, drop.speed) << 5) >> 10)));
                            drop.positionZ = psx.conv(i16, @as(c_int, drop.positionZ) +% ((wind[2] >> 3) -% (fixed_angle.cosineQ12(@as(c_int, drop.speed) << 5) >> 10)));
                            if ((nextRandom15() & 127) == 0) {
                                drop.swayPhase = 1;
                            }
                        }
                        drop.positionY = psx.conv(i16, @as(c_int, drop.positionY) +% (wind[1] >> 3));
                    }
                }
            }
            drop.fallShift = 2;
            var sxy: c_int = 0;
            const depth = project(&view, drop, &sxy, &projection, &flags);
            if (psx.conv(u16, @as(c_int, psx.conv(i16, sxy)) +% 639) < 1599 and depth < 2048) {
                if (depth > 4) {
                    const x: c_int = psx.conv(i16, sxy);
                    const y: c_int = psx.conv(i16, sxy >> 16);
                    // The renderer projects the flake and makes its tiles (weather_native.inc): this decides which are on the view.
                    var tiles: c_int = 0;
                    if (psx.conv(c_uint, @as(c_int, psx.conv(u16, y)) - 1) < 239 and x > edges[0] and x < edges[1]) {
                        tiles |= 1 | (if (i & 1 != 0) @as(c_int, 4) else 0);
                        drop.fallShift = 0;
                    }
                    const dx = fixed_angle.sineQ12(i << 5) >> 6;
                    const dy = -%(fixed_angle.cosineQ12(i << 5) >> 6);
                    projection = x +% dx;
                    flags = y +% dy;
                    if (psx.conv(c_uint, flags -% 1) < 239 and projection > edges[0] and projection < edges[1] and depth > 4) {
                        tiles |= 2 | (if ((i & 1) == 0) @as(c_int, 8) else 0);
                        drop.fallShift = 0;
                    }
                    if (tiles != 0) {
                        weather_item.flake(ordering(scratch, depth), drop, dx, dy, tiles, 255);
                    }
                    if (drop.fallShift == 0) {
                        c.pc_insert_tpage(depth, 0x71);
                    }
                }
            } else {
                c.vs_effects_initializeFallingWeatherParticle(@ptrCast(drop));
            }
            if (drop.positionY > 0) {
                if (drop.fallShift == 0 and (i & 1) != 0) {
                    drop.hasLanded = 1;
                    drop.swayPhase = 0;
                    projection = (@as(c_int, c.vs_field_floorHeightAt(drop.positionX, drop.positionZ)) << 17) >> 17;
                    drop.positionY = psx.conv(i16, projection);
                } else {
                    c.vs_effects_initializeFallingWeatherParticle(@ptrCast(drop));
                }
            }
        } else {
            var sxy: c_int = 0;
            const depth = project(&view, drop, &sxy, &projection, &flags);
            if (psx.conv(c_uint, @as(c_int, psx.conv(u16, sxy >> 16)) - 1) < 239 and psx.conv(i16, sxy) > edges[0] and
                psx.conv(i16, sxy) < edges[1] and depth > 4)
            {
                weather_item.flake(ordering(scratch, depth), drop, 0, 0, 1 | 4, @as(c_int, psx.conv(u8, 128 -% (@as(c_int, drop.swayPhase) << 4))));
                c.pc_insert_tpage(depth, 96);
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
