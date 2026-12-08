//! The foreground ordering slots immediately before the draw base in vs_scratch.
const ForegroundSlots = extern struct {
    textBoxes: u32,
    actorValueLabels: u32,
    actionText: u32,
    statusGauges: u32,
    reserved: u32,
    cursorAndStatus: u32,
};

/// The battle loop sets the scratch draw base at ordering-table word 18.
/// The last six words before that base are the foreground slots.
pub inline fn before(base: ?*anyopaque) *ForegroundSlots {
    const words: [*c]u32 = @ptrCast(@alignCast(base));
    return @ptrCast(words - @sizeOf(ForegroundSlots) / @sizeOf(u32));
}
