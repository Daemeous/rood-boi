//! Writes a six-byte packet record into the slot its byte 1 selects, then calls the
//! follow-up routine for that slot (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_4A0A8");
const c = @import("c_4A0A8");

/// orig: vs_event_scriptSetGimLayerTransform (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Stores a six-byte packet record in the slot chosen by its byte 1 and runs the slot's follow-up.
pub fn vs_event_scriptSetGimLayerTransform(packet: [*c]u8, _: c_short) callconv(.c) c_int {
    const head = v.g.vs_render_gimLayers().*;
    if (head == null) return 0;

    // packet[1] >> 6 is 0..3: the slot index into both tables.
    const slot: c_int = @as(c_int, packet[1]) >> 6;

    psx.at(v.g.vs_event_splashTweens(), slot).durationFrames = 0;

    const entry = psx.at(head.?, slot);
    psx.setBits(entry, "renderMode", psx.conv(u3, @as(c_int, packet[1]) & 3));
    // (signed char) packet bytes, doubled in int, then stored as short.
    entry.offsetX = psx.conv(i16, @as(c_int, psx.conv(i8, packet[2])) *% 2);
    entry.offsetY = psx.conv(i16, @as(c_int, psx.conv(i8, packet[3])) *% 2);
    entry.scaleFixed12 = psx.conv(i16, @as(c_int, packet[4]) << 7);
    psx.setBits(entry, "brightness", packet[5]);

    c.vs_render_activateGimLayer(psx.conv(c_uint, slot), entry, packet);
    return 0;
}
