//! Anchor and movement offset of a battle model (pc/src/game/BATTLE/BATTLE.PRG/40564.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_40564");

/// orig: vs_actors_scaleActorToOverTime (pc/src/game/BATTLE/BATTLE.PRG/40564.c)
/// Sets model `index`'s anchor to `pos` when `mode` is 0; otherwise stores its offset from the anchor, clearing the state when the offset is zero.
pub fn vs_actors_scaleActorToOverTime(index: c_int, pos: ?*v.SVECTOR, mode: c_int) callconv(.c) void {
    const model = psx.at(v.g.vs_actors_actorRecords(), index).*;
    if (model) |m| {
        if (mode == 0) {
            m.scaleFrames = 0;
            m.instance.scaleX = pos.?.vx;
            m.instance.scaleY = pos.?.vy;
            m.instance.scaleZ = pos.?.vz;
            return;
        }

        const p = pos.?;
        m.instance.scaleDelta.vx = psx.conv(i16, @as(c_int, p.vx) -% @as(c_int, m.instance.scaleX));
        m.instance.scaleDelta.vy = psx.conv(i16, @as(c_int, p.vy) -% @as(c_int, m.instance.scaleY));
        m.instance.scaleDelta.vz = psx.conv(i16, @as(c_int, p.vz) -% @as(c_int, m.instance.scaleZ));

        // The C reads vx|vy as one int and tests vz << 16: all zero means the low 16 bits of vz are zero.
        const vz16: u16 = @bitCast(m.instance.scaleDelta.vz);
        if (m.instance.scaleDelta.vx == 0 and m.instance.scaleDelta.vy == 0 and vz16 == 0) {
            m.scaleFrames = 0;
            return;
        }

        m.scaleFrames = psx.conv(u16, mode);
    }
}
