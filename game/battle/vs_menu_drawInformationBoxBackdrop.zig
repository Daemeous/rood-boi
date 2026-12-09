//! Hands a text box's fading edge and header to the renderer's box layout (pc/src/battle_helpers.c pc_info_box_emit).
const common = @import("common");
const psx = common.psx;
const v = @import("views_5BF94");

const ItemCount = *const fn () callconv(.c) c_int;
const DialogueBand = *const fn (c_int, c_int, c_int, c_int, c_int, c_int, c_int, c_int) callconv(.c) void;
const InfoEdge = *const fn (c_int) callconv(.c) c_int;
const MenuOpen = *const fn () callconv(.c) c_int;
const Emit = *const fn (?*anyopaque, c_int, c_int, c_int, c_int, c_int, c_int, c_int) callconv(.c) void;

/// orig: vs_menu_drawInformationBoxBackdrop (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// The box's band across the screen (a top box's from the top, a bottom one's from the bottom), its edge fading over 4..16 lines, and a
/// bottom box at its last state also its header (CAUTION, INFORMATION, CHECK). The game says which box, how far it has grown, its lines and its
/// header; the layout (viewport coverage, feather, the header's place) is the renderer's, from the look's numbers.
pub fn vs_menu_drawInformationBoxBackdrop(id: c_int) callconv(.c) void {
    const box = psx.at(v.g.textBoxes(), id);
    const ot: ?*anyopaque = @ptrCast(psx.at(v.g.vs_menu_activeTextBoxOrderingTable().*.?, id *% 4 +% 1));
    const top = box.y == 0;
    const header_index: c_uint = @bitCast(@as(c_int, psx.getBits(&box.flags.information, "headerIcon")) - 1);
    // The header: only a bottom box that has settled shows it.
    const header = !top and box.state == @as(c_int, box.animationDuration) + 1 and header_index < 3;
    var wh: c_int = 0;
    var uv_clut: c_int = 0;
    var left: c_int = 0;
    if (header) {
        wh = @bitCast(psx.conv(c_uint, v.g.vs_menu_informationHeaderSpriteSizes()[header_index]));
        uv_clut = @bitCast(psx.conv(c_uint, v.g.vs_menu_informationHeaderSpriteWords()[header_index]));
        // menu_edges: a menu's information box (box 7) holds the screen's left edge with its header (pc_menu_info_edge, 5BF94.c); the
        // rest of a menu's boxes stay where they are; the field's message box takes its header to the view's edge with its band.
        const in_menu = if (psx.weak(MenuOpen, "pc_battle_field_menu_open")) |open| open() != 0 else false;
        const info_edge: c_int = if (psx.weak(InfoEdge, "pc_menu_info_edge")) |e| e(id) else 0;
        left = @intFromBool(info_edge != 0 or !in_menu);
    }
    const first = if (psx.weak(ItemCount, "pc_frame_count")) |count| count() else 0;
    const edge = box.frameHeight;
    psx.weak(Emit, "pc_info_box_emit").?(ot, @intFromBool(top), edge, box.lineCount, @intFromBool(header), wh, uv_clut, left);
    if (psx.weak(DialogueBand, "pc_dialogue_band")) |publish| {
        publish(id, @intFromBool(top), edge, box.lineCount, wh, uv_clut, left, first);
    }
}
