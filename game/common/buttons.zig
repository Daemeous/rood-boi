//! The pad's 16 buttons, a bit each (the vs_main_buttons* words): pc/src/pad_input.h PAD_*, the one table, whose bit values are
//! frozen (battle_exec.zig checks each name here against it).
pub const l2 = 1 << 0;
pub const r2 = 1 << 1;
pub const l1 = 1 << 2;
pub const r1 = 1 << 3;
pub const triangle = 1 << 4;
pub const circle = 1 << 5;
pub const cross = 1 << 6;
pub const square = 1 << 7;
pub const select = 1 << 8;
pub const l3 = 1 << 9;
pub const r3 = 1 << 10;
pub const start = 1 << 11;
pub const up = 1 << 12;
pub const right = 1 << 13;
pub const down = 1 << 14;
pub const left = 1 << 15;
