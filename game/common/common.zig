pub const psx = @import("psx.zig");
pub const fixed_angle = @import("fixed_angle.zig");
pub const gte = @import("gte.zig");
pub const Panic = @import("panic.zig").Panic;
pub const route = @import("route.zig");
pub const sprite_item = @import("sprite_item.zig");
pub const sky_item = @import("sky_item.zig");
pub const weather_item = @import("weather_item.zig");
pub const bubble_item = @import("bubble_item.zig");
pub const object = @import("object.zig");
pub const view = @import("view.zig");
pub const scratch = @import("scratch.zig");
pub const pad = @import("pad.zig");
pub const port_arena = @import("port_arena.zig");
pub const analog = @import("analog.zig");

extern fn vs_main_nextRandom15() callconv(.c) c_int;
pub const nextRandom15 = vs_main_nextRandom15;
