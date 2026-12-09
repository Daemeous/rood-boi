//! Unlinks a node from the list headed at owner.context.renderer and frees it
//! (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: vs_effects_detachEffectRenderer (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Frees the node's unk8 block, unlinks the node from the list and frees the node.
pub fn vs_effects_detachEffectRenderer(arg0: ?*v.vs_effects_EffectInstance, arg1: ?*v.func_800D4910_t) callconv(.c) void {
    const owner = arg0.?;
    const node = arg1.?;

    if (node.state != null) {
        c.vs_main_freeHeapR(node.state);
    }

    if (psx.get(owner.context.renderer) == arg1) {
        psx.put(&owner.context.renderer, node.next);
    } else {
        var prev: ?*align(4) v.func_800D4910_t = psx.get(owner.context.renderer);
        while (prev.?.next != arg1) {
            prev = prev.?.next;
        }
        prev.?.next = node.next;
    }

    c.vs_main_freeHeapR(arg1);
}
