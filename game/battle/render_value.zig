//! Renders a value as BCD digits, one `_renderDigit` per nibble, moving left
//! (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const foreground = @import("battle_foreground_slots.zig");
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_battle_renderValue (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Draws `value` as BCD digits right to left from `xy`, returning the x position after the last digit.
pub fn renderValue(font: c_int, xy: c_int, value: c_int, before: [*c]c_uint) callconv(.c) c_int {
    var x: c_int = xy;
    var val: c_int = value;
    var b: [*c]c_uint = before;

    if (b == null) {
        b = &foreground.before(psx.get(v.g.vs_scratch().depthOt).?).actionText;
    }

    // (its digits are one string: draw_items.h pc_frame_text_begin)
    const Scope = *const fn () callconv(.c) void;
    if (psx.weak(Scope, "pc_frame_text_begin")) |begin| begin();
    defer if (psx.weak(Scope, "pc_frame_text_end")) |end| end();
    while (true) {
        val = c.vs_battle_toBCD(val);

        c._renderDigit(font, x, val & 0xF, b);

        const new_var: c_int = x -% 5;
        x = new_var -% font;
        val >>= 4;
        if (val == 0) break;
    }

    return x;
}
