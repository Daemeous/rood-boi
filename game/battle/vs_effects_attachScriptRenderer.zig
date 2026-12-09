//! Runs the effect executor selected by the first call's byte, with a 32-bit argument built from two halfwords or the override at unkD1C.unk3C (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_attachScriptRenderer (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Runs the effect executor picked from vs_effects_scriptBehaviors by the byte vs_effects_readScriptByte returns, with the argument built from two halfwords (or the override in unkD1C.unk3C).
pub fn vs_effects_attachScriptRenderer(arg0: ?*v.vs_effects_EffectInstance) callconv(.c) c_int {
    const temp_s2: c_int = @as(c_int, c.vs_effects_readScriptByte(@ptrCast(arg0)));
    var temp_s0: c_int = @as(c_int, c.vs_effects_readScriptHalfword(@ptrCast(arg0)));
    const hi: c_uint = @as(c_uint, c.vs_effects_readScriptHalfword(@ptrCast(arg0))) << 16;
    temp_s0 = temp_s0 +% @as(c_int, @bitCast(hi));

    if (arg0.?.context.parameter != 0) {
        temp_s0 = arg0.?.context.parameter;
    }

    // The executor table holds one entry. A script whose cursor is not on a command (data read as one, see vs_effects_runScript) names any
    // byte; the original called whatever lay past the table (a crash), here the table refuses the index and the script ends.
    if (c.pc_table_index_ok("effect executors", temp_s2, 1, "attach script renderer", @intCast(arg0.?.cursor), 0) == 0) {
        return 2;
    }
    const effects = psx.GlobalMany(c.effectExec, "vs_effects_scriptBehaviors").ptr();
    _ = c.vs_effects_attachEffectRenderer(@ptrCast(arg0), effects[@intCast(temp_s2)], temp_s0);
    return 1;
}
