//! Runs the pending entries (indices 1..15) of the table vs_battle_actorMarkers through vs_battle_drawActorMarker while vs_battle_actorMarkersHidden is clear (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_2842C");
const c = @import("c_2842C");

const SiteFn = *const fn (c_int, ?*anyopaque, c_int, c_int, ?*anyopaque, ?*anyopaque) callconv(.c) void;

/// classic_hook.h PC_CLASSIC_SITE_EMOTE (a macro: not in `c`).
const site_emote: c_int = 15;

/// The packet cursor.
fn scratchPtr() ?*anyopaque {
    return common.scratch.get().nextPrim;
}

/// orig: vs_battle_drawActorMarkers (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Calls vs_battle_drawActorMarker for each nonzero entry 1..15 of vs_battle_actorMarkers, unless vs_battle_actorMarkersHidden is set.
pub fn vs_battle_drawActorMarkers() callconv(.c) void {
    if (v.g.vs_battle_actorMarkersHidden().* == 0) {
        var i: c_int = 1;
        while (i < 16) : (i +%= 1) {
            const table = v.g.vs_battle_actorMarkers();
            if (table[@intCast(i)] != 0) {
                // PC_CLASSIC (classic_hook.h): the emote vs_battle_drawActorMarker decides, recorded as it decides it.
                const record = v.g.pc_emote_record();
                record.draw = 0;
                const first = scratchPtr();
                c.vs_battle_drawActorMarker(i, table[@intCast(i)]);
                if (psx.weak(SiteFn, "pc_classic_site")) |site| site(site_emote, record, i, 0, first, scratchPtr());
            }
        }
    }
}
