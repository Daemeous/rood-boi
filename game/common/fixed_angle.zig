/// Angles are in 4096 units per turn. Sine and cosine return Q12 values.
extern fn vs_core_mathSineQ12(c_int) callconv(.c) c_int;
extern fn vs_core_mathCosineQ12(c_int) callconv(.c) c_int;
extern fn vs_core_mathAtan2Angle(c_int, c_int) callconv(.c) c_int;

pub const sineQ12 = vs_core_mathSineQ12;
pub const cosineQ12 = vs_core_mathCosineQ12;
pub const atan2Angle = vs_core_mathAtan2Angle;
