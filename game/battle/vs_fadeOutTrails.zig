//! Calls the trail renderers of every effect with 3 (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_fadeOutTrails (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// For every script on vs_effects_secondaryInstances's list, every effect whose renderer is vs_effects_updateBoneTrail (the trail) is called with 3.
/// orig: vs_effects_fadeWeaponTrails (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// vs_effects_fadeWeaponTrails is the same code: the original's wrapper of it (the same body once inlined).
pub fn vs_fadeOutTrails(arg0: c_int, arg1: c_int) callconv(.c) void {
    const Renderer = *const fn (*align(4) v.func_800D4910_t, c_uint, c_int) callconv(.c) c_int; // effectExec
    _ = arg0;
    _ = arg1;
    var script = v.g.vs_effects_secondaryInstances().*;
    while (script) |s| {
        var node = psx.get(s.context.renderer);
        while (node) |n| {
            const address: usize = if (n.renderer) |r| @intFromPtr(r) else 0;
            if (address == @intFromPtr(&c.vs_effects_updateBoneTrail)) {
                const renderer: ?Renderer = @ptrCast(n.renderer);
                _ = renderer.?(n, 3, 0);
            }
            node = n.next;
        }
        script = psx.get(s.next);
    }
}
