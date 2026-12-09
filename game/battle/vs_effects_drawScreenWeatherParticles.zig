//! The sparkle particles: they drift on the view and are drawn as one or two tiles each (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const nextRandom15 = @import("common").nextRandom15;
const fixed_angle = @import("common").fixed_angle;
const psx = @import("common").psx;
const gte = @import("common").gte;
const v = @import("views_146C");
const c = @import("c_146C");
const weather_item = @import("common").weather_item;

// Particle coordinates are phases across the viewport. Keep their period
// stable when the window changes so the simulation and trails stay continuous.
const horizontalPeriod: c_int = 320;
const verticalPeriod: c_int = 240;

const WeatherParticle = extern struct {
    position: v.SVECTOR,
    screenX: i16,
    screenY: i16,
    opaqueC: u8,
    swayPhase: u8,
    fallShift: u8,
    speed: u8,

    comptime {
        const shared = v.D_800F1DD4_t;
        if (@sizeOf(WeatherParticle) != @sizeOf(shared) or
            @offsetOf(WeatherParticle, "screenX") != 8 or
            @offsetOf(WeatherParticle, "swayPhase") != 13 or
            @offsetOf(WeatherParticle, "speed") != 15)
            @compileError("WeatherParticle must match the shared weather record");
    }
};

/// orig: vs_effects_drawScreenWeatherParticles (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Moves each particle on the view and draws it as one or two tiles into the ordering table.
pub fn vs_effects_drawScreenWeatherParticles() callconv(.c) void {
    const scratch = v.g.vs_scratch();
    const screenWeatherFade = v.g.vs_field_screenWeatherFade();
    const backgroundReference = v.g.vs_field_backgroundReferenceVectors();
    const weatherParameters = v.g.vs_field_weatherParameters();

    const view = gte.viewOf(&v.g.vs_view().viewMatrix, gte.no_screen);

    var origin: v.VECTOR = undefined;
    var velocity: v.VECTOR = undefined;
    var flags: c.psx_long = undefined;
    gte.transformTo(&origin, &view, backgroundReference);
    gte.transformTo(&velocity, &view, weatherParameters);

    // The slot 4 entries past the table's base.
    const orderingTable: [*c]u32 = @ptrCast(@alignCast(scratch.depthOt));
    const weatherSlot: ?*anyopaque = @ptrCast(orderingTable + 4);
    origin.vx = (velocity.vx -% origin.vx) >> 3;
    origin.vy = (velocity.vy -% origin.vy) >> 3;
    origin.vz = (velocity.vz -% origin.vz) >> 3;

    if (v.g.vs_field_areRoomUpdatesPaused().* == 0) {
        if (screenWeatherFade.* != 0) {
            screenWeatherFade.* -%= 8;
        }
    } else if (screenWeatherFade.* < 96) {
        screenWeatherFade.* +%= 8;
    }

    const particles: ?[*]align(1) WeatherParticle = @ptrCast(v.g.vs_field_weatherParticles().*);
    flags = 0;
    while (flags < v.g.vs_field_weatherParticleCount().*) : (flags +%= 1) {
        const particle = &particles.?[@intCast(flags)];
        if (v.g.vs_field_areRoomUpdatesPaused().* == 0) {
            var j: c_int = 0;
            while (j < (v.g.vs_gametime_tickspeed().* >> 1)) : (j +%= 1) {
                particle.speed = psx.conv(u8, @as(c_int, particle.speed) +% ((nextRandom15() & 15) -% 7));
                particle.speed &= 127;
                if (particle.swayPhase != 0) {
                    particle.position.vx = psx.conv(i16, @as(c_int, particle.position.vx) +%
                        (origin.vx +% (fixed_angle.sineQ12(@as(c_int, particle.speed) << 5) >> 9)));
                    particle.position.vz = psx.conv(i16, @as(c_int, particle.position.vz) +%
                        (origin.vz -% (fixed_angle.cosineQ12(@as(c_int, particle.speed) << 5) >> 9)));
                    particle.position.vy = psx.conv(i16, @as(c_int, particle.position.vy) -%
                        (fixed_angle.sineQ12(@as(c_int, particle.swayPhase) << 6) >> 9));
                    particle.swayPhase +%= 1;
                    if (particle.swayPhase > 32) {
                        particle.swayPhase = 0;
                    }
                } else {
                    particle.position.vx = psx.conv(i16, @as(c_int, particle.position.vx) +%
                        (origin.vx +% (fixed_angle.sineQ12(@as(c_int, particle.speed) << 5) >> 10)));
                    particle.position.vz = psx.conv(i16, @as(c_int, particle.position.vz) +%
                        (origin.vz -% (fixed_angle.cosineQ12(@as(c_int, particle.speed) << 5) >> 10)));
                    if ((nextRandom15() & 127) == 0) {
                        particle.swayPhase = 1;
                    }
                }
                particle.position.vy = psx.conv(i16, @as(c_int, particle.position.vy) +% origin.vy);
                particle.position.vz &= 255;
                if (particle.position.vx < 0) {
                    particle.position.vx = psx.conv(i16, @as(c_int, particle.position.vx) +% horizontalPeriod);
                }
                if (particle.position.vx > horizontalPeriod) {
                    particle.position.vx = psx.conv(i16, @as(c_int, particle.position.vx) -% horizontalPeriod);
                }
                if (particle.position.vy < 0) {
                    particle.position.vy = psx.conv(i16, @as(c_int, particle.position.vy) +% verticalPeriod);
                }
                if (particle.position.vy > verticalPeriod) {
                    particle.position.vy = psx.conv(i16, @as(c_int, particle.position.vy) -% verticalPeriod);
                }
            }
        }

        const x: c_int = @divTrunc((@as(c_int, particle.position.vx) -% (horizontalPeriod / 2)) << 12,
            (@as(c_int, particle.position.vz) << 2) +% 3072) +% (horizontalPeriod / 2);
        const y: c_int = @divTrunc((@as(c_int, particle.position.vy) -% (verticalPeriod / 2)) << 12,
            (@as(c_int, particle.position.vz) << 2) +% 3072) +% (verticalPeriod / 2);
        // The renderer makes the tiles (weather_native.inc): this says where the sparkle is and where it was.
        weather_item.sparkle(x, y, particle.position.vz, @as(c_int, particle.screenX), @as(c_int, particle.screenY), (flags & 1) != 0);

        if (v.g.vs_field_areRoomUpdatesPaused().* == 0) {
            particle.screenX = psx.conv(i16, x);
            particle.screenY = psx.conv(i16, y);
        }
    }

    weather_item.sparklesEnd(weatherSlot, @as(c_int, screenWeatherFade.*));
    c.pc_insert_tpage(4, 0x31);
}
