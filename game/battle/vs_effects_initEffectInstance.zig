//! Resets a scene record and copies its links and fields from the source block
//! (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");

/// orig: vs_effects_initEffectInstance (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Clears a scene record's sixteen entries and copies the source block's links and fields into it.
pub fn vs_effects_initEffectInstance(src_block: ?*v.vs_effects_EffectSpawnRequest, dst_block: ?*v.vs_effects_EffectInstance) callconv(.c) void {
    const src = src_block.?;
    const dst = dst_block.?;

    psx.put(&dst.previous, psx.get(src.parent));
    dst.particleCount = 0;
    dst.priority = psx.conv(u8, src.priority);
    dst.cursor = psx.conv(u16, src.scriptOffset);
    dst.script = src.script;
    @as(*align(1) i32, @ptrCast(&dst.registers)).* = 0;
    psx.setBits(dst, "token", src.token);
    psx.put(&dst.particles, null);
    psx.setBits(dst, "childCount", 0);
    psx.setBits(dst, "frame", 0);

    for (&dst.transforms) |*entry| {
        const transform: *align(1) v.effectTransformState = @ptrCast(entry);
        transform.flags = 0;
        transform.rotation[2] = 0;
        entry.rotationXY = 0;
        entry.reservedAndFrame = 0;
        entry.reserved8 = 0;
        entry.reserved18 = 0;
        entry.reserved14 = 0;
        entry.reserved10 = 0;
        entry.reserved30 = 0;
        entry.reserved2C = 0;
        entry.positionPad = 0;
        @as(*align(1) i32, @ptrCast(&entry.actor)).* = 0;
    }

    dst.context.source = psx.get(src.source).?.source;
    dst.context.emitFrom = psx.get(src.emitFrom).?.source;
    dst.context.target = psx.get(src.target).?.source;
    dst.context.emitTo = psx.get(src.emitTo).?.source;

    psx.put(&dst.context.timeline, null);
    psx.put(&dst.context.renderer, null);
    dst.context.parameter = 0;
}
