//! Frames by id: what the game draws into and samples (pc/src/frames.h, A3). Coordinates are the frame's own logical units; where a
//! frame lies is the renderer's.

pub const frame_0: c_int = 0; // the game's buffer 0 (vs_main_frameBuf 0 draws into it)
pub const frame_1: c_int = 1; // buffer 1
pub const effect: c_int = 2; // the screen effect's copy of the display
pub const title_copyright: c_int = 3; // the title's copyright line

extern fn pc_frames_place(frame: c_int, local: *const [4]c_int, out: *[4]c_int) c_int;

extern fn pc_frames_page(frame: c_int, x: c_int, y: c_int, abr: c_int) c_uint;
extern fn pc_frames_capture(frame: c_int, x: c_int, y: c_int, w: c_int, h: c_int, pixels: ?*anyopaque) c_int;
extern fn pc_frames_xy(frame: c_int, x: c_int, y: c_int) c_int;
extern fn pc_frames_size(frame: c_int, w: ?*c_int, h: ?*c_int) void;

/// Buffer `index` (0 or 1, as vs_main_frameBuf counts them).
pub fn buffer(index: c_int) c_int {
    return if ((index & 1) != 0) frame_1 else frame_0;
}

/// The texture page word (direct colour, semi-transparency `abr`) that samples `frame` from its logical column `x` (a multiple of 64)
/// and row `y` on.
pub fn page(frame: c_int, x: c_int, y: c_int, abr: c_int) c_int {
    return @bitCast(pc_frames_page(frame, x, y, abr));
}

/// The frame's pixels of the logical rectangle, 15-bit, row by row.
pub fn capture(frame: c_int, x: c_int, y: c_int, w: c_int, h: c_int, pixels: ?*anyopaque) bool {
    return pc_frames_capture(frame, x, y, w, h, pixels) != 0;
}

/// The packed position (x | y << 16) of the frame's logical point, for an image drawn into it.
pub fn xy(frame: c_int, x: c_int, y: c_int) c_int {
    return pc_frames_xy(frame, x, y);
}

/// Where the frame's logical rectangle lies (x, y, w, h): for what still names places (draw items' areas, until they name frames).
pub fn place(frame: c_int, x: c_int, y: c_int, w: c_int, h: c_int) [4]c_int {
    var out: [4]c_int = .{ 0, 0, 0, 0 };
    _ = pc_frames_place(frame, &.{ x, y, w, h }, &out);
    return out;
}

/// The frame's logical size.
pub fn size(frame: c_int) [2]c_int {
    var w: c_int = 0;
    var h: c_int = 0;
    pc_frames_size(frame, &w, &h);
    return .{ w, h };
}
