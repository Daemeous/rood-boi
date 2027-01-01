/* Native equivalents of hand-written game assembly, added only when verified. */
/* pc/src/game/BATTLE/BATTLE.PRG/7E05C.s: vs_battle_aiInitializeActorAiExtensionHook returns immediately.
 * Its delay slot only writes caller-saved $t0 (the following function's lui). */
#include "psx_types.h"
#include "tex_window.h"
#include "game/BATTLE/BATTLE.PRG/ai_state.h"
#include "draw_items.h"
#include "scratch.h"
#include "view.h"
extern void pc_unimplemented(const char*);
void vs_core_memoryClearAlignedWords(void* destination, unsigned bytes);


/* 7E028.s: merge the two actor flags and derive their priority state.
 * Explicit offsets preserve the assembly ABI until this structure is shared. */
void vs_battle_aiMergeActorMovementFlags(void* actor);


extern unsigned char* vs_battle_aiActorAiStates[];
extern unsigned char vs_battle_aiInitialRelationCategories[];
/* 7E05C.s: store an actor's two stat bytes and their maximum; empty actor
 * slots are ignored. The original's return value is not meaningful. */
void vs_battle_aiSetActorVerticalMovementSteps(int id, int first, int second);

/* 7E05C.s: propagate reciprocal actor relations through the linked actor list.
 * The reciprocal field is read before writing the outgoing field, including
 * the self-relation case; preserving that order preserves recursion behavior. */
void vs_battle_aiInitializeActorAiRelations(void* actor);


extern void vs_battle_aiTryBeginAshleyAlliance(void*, int);
void vs_battle_aiApplySavedActorAiRelations(void);


int vs_field_sampleCollisionHeightCode(unsigned x, unsigned z, unsigned layer);


/* The sprite entry points of 573B8.c are items (game/spriteItem.h). */
/* The packet cursor, and the table's default slot, as the items' markers use them. */
static unsigned* cursor_get(void) { return vs_scratch_menu()->primitiveCursor; }
static void cursor_set(unsigned* cursor) { vs_scratch_menu()->primitiveCursor = cursor; }
/* The free packet space the items' markers are made at (effect_native.c's fallback reads where its items left it). */
unsigned* vs_battle_itemCursor(void) { return cursor_get(); }

/* The sprite as an item (game/spriteItem.h): the packet's fields, the marker where it linked. */
int vs_battle_spriteItem(unsigned* ot, int brightness, int xy, int wh, int mode, int uv_clut)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    unsigned grey = (unsigned)brightness & 255;
    pc_frame_sprite(0, (short)xy, (short)(xy >> 16), (short)wh, (short)(wh >> 16), uv_clut & 255, uv_clut >> 8 & 255,
        (int)(grey * 0x010101u), uv_clut >> 16 & 0xffff, mode ? mode & 0x3fff : PC_ITEM_INHERIT,
        (brightness >> 7) & 2 ? PC_ITEM_SEMI : 0);
    cursor_set(pc_frame_place(first, pc_frame_count() - first, ot ? ot : vs_scratch_menu()->overlayOrderingTable, cursor));
    return first;
}
/* vs_battle_addTile as an item: a flat tile (code 0x60, 0x62: wh its size) or a flat line (0x40, 0x42: wh its end), placed
 * where the packet linked; 0 when the words are anything else (a draw mode and window pair: they stay the packet). */
int vs_battle_tileItem(unsigned* ot, unsigned rgb0, unsigned xy, unsigned wh)
{
    unsigned code = rgb0 >> 24;
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    if ((code & 0xfc) == 0x60)
        pc_frame_tile(0, (short)xy, (short)(xy >> 16), (short)wh, (short)(wh >> 16), (int)(rgb0 & 0xffffff), PC_ITEM_INHERIT,
            code & 2 ? PC_ITEM_SEMI : 0);
    else if (code == 0x40 || code == 0x42) {
        pc_item* it = pc_frame_add(PC_ITEM_LINE, 0);
        if (it) {
            it->mode = PC_ITEM_INHERIT, it->flags = code & 2 ? PC_ITEM_SEMI : 0;
            it->x[0] = (short)xy, it->y[0] = (short)(xy >> 16), it->x[1] = (short)wh, it->y[1] = (short)(wh >> 16);
            it->rgb[0][0] = (unsigned char)rgb0, it->rgb[0][1] = (unsigned char)(rgb0 >> 8), it->rgb[0][2] = (unsigned char)(rgb0 >> 16);
        }
    } else
        return 0;
    cursor_set(pc_frame_place(first, pc_frame_count() - first, ot, cursor));
    return 1;
}
/* A flat tile (`wh` its size, the colour 0xBBGGRR) or a flat line (`wh` its end), semi-transparent when `semi`, placed at `ot`. */
void vs_battle_tileFlatItem(unsigned* ot, int semi, int rgb, int xy, int wh)
{
    vs_battle_tileItem(ot, ((unsigned)rgb & 0xffffff) | (semi ? 0x62000000u : 0x60000000u), (unsigned)xy, (unsigned)wh);
}
void vs_battle_lineFlatItem(unsigned* ot, int semi, int rgb, int xy0, int xy1)
{
    vs_battle_tileItem(ot, ((unsigned)rgb & 0xffffff) | (semi ? 0x42000000u : 0x40000000u), (unsigned)xy0, (unsigned)xy1);
}
const void* vs_battle_spriteCommand(int item) { return pc_frame_item_key(item); }
/* The sprite's colour (0xBBGGRR, each channel cut to a byte) and whether it is semi-transparent. */
int vs_battle_spriteColor(int item, int rgb, int semi)
{
    pc_item* it = pc_frame_item(item);
    if (it)
        it->rgb[0][0] = (unsigned char)rgb, it->rgb[0][1] = (unsigned char)(rgb >> 8), it->rgb[0][2] = (unsigned char)(rgb >> 16),
        it->flags = (unsigned short)(semi ? it->flags | PC_ITEM_SEMI : it->flags & ~PC_ITEM_SEMI);
    return item;
}

/* vs_battle_insertTpage's E1 word as an item: the draw mode for what draws after it, placed where its packet linked. */
void vs_battle_modeItem(unsigned* ot, int e1)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    pc_item* it = pc_frame_add(PC_ITEM_MODE_SET, 0);
    if (it)
        it->mode = (unsigned short)(e1 & 0x3fff);
    cursor_set(pc_frame_place(first, pc_frame_count() - first, ot, cursor));
}

/* The items the battle drawing needs where it linked a primitive at the table entry `ot` (one marker each). */
static int place(unsigned* ot, unsigned* cursor, int first)
{
    cursor_set(pc_frame_place(first, pc_frame_count() - first, ot, cursor));
    return first;
}

/* Submitted after a plate so its slot draws the matte beneath the plate. */
void pc_battle_view_matte(unsigned* ot)
{
    if (!pc_view_n())
        return;
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    pc_item* it = pc_frame_add(PC_ITEM_BACKGROUND, 0);
    if (it) {
        it->verts = PC_VIEW_BACKGROUND_SIDE_MATTE;
        place(ot, cursor, first);
    }
}
/* A flat triangle or quad (`verts`), `rgb` 0xBBGGRR, corners as x low, y high words. */
void vs_battle_flatItem(unsigned* ot, int verts, int semi, int rgb, const int* xy)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    pc_item* it = pc_frame_add(PC_ITEM_POLY, 0);
    if (it) {
        it->verts = (unsigned char)verts, it->flags = semi ? PC_ITEM_SEMI : 0, it->mode = PC_ITEM_INHERIT;
        it->rgb[0][0] = (unsigned char)rgb, it->rgb[0][1] = (unsigned char)(rgb >> 8), it->rgb[0][2] = (unsigned char)(rgb >> 16);
        for (int i = 0; i < verts; i++)
            it->x[i] = (short)xy[i], it->y[i] = (short)(xy[i] >> 16);
    }
    place(ot, cursor, first);
}
/* A screen quad (a fade, a tint, a flash over the whole view): a flat quad the renderer composes after lighting in display values, with the draw mode that
 * follows it saying how it blends (semi: the mode's blend; else it replaces). */
void vs_battle_screenItem(unsigned* ot, int semi, int rgb, const int* xy)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    pc_item* it = pc_frame_add(PC_ITEM_SCREEN, 0);
    if (it) {
        it->verts = 4, it->flags = semi ? PC_ITEM_SEMI : 0, it->mode = PC_ITEM_INHERIT;
        it->rgb[0][0] = (unsigned char)rgb, it->rgb[0][1] = (unsigned char)(rgb >> 8), it->rgb[0][2] = (unsigned char)(rgb >> 16);
        for (int i = 0; i < 4; i++)
            it->x[i] = (short)xy[i], it->y[i] = (short)(xy[i] >> 16);
    }
    place(ot, cursor, first);
}
/* A shaded triangle or quad: a colour per corner. */
void vs_battle_shadedItem(unsigned* ot, int verts, int semi, const int* rgb, const int* xy)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    pc_item* it = pc_frame_add(PC_ITEM_POLY, 0);
    if (it) {
        it->verts = (unsigned char)verts, it->flags = PC_ITEM_SHADED | (semi ? PC_ITEM_SEMI : 0), it->mode = PC_ITEM_INHERIT;
        for (int i = 0; i < verts; i++) {
            it->x[i] = (short)xy[i], it->y[i] = (short)(xy[i] >> 16);
            it->rgb[i][0] = (unsigned char)rgb[i], it->rgb[i][1] = (unsigned char)(rgb[i] >> 8), it->rgb[i][2] = (unsigned char)(rgb[i] >> 16);
        }
    }
    place(ot, cursor, first);
}
/* A textured quad (FT4): the page word and CLUT it names, `rgb` the colour its texels are scaled by (a raw one is drawn as the texels
 * are), corners as x low, y high words and texels as u low, v high. */
int vs_battle_ft4Item(unsigned* ot, int raw, int semi, int tpage, int clut, int rgb, const int* xy, const int* uv)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    pc_item* it = pc_frame_add(PC_ITEM_POLY, 0);
    if (it) {
        it->verts = 4, it->flags = (unsigned short)(PC_ITEM_TEXTURED | (raw ? PC_ITEM_RAW : 0) | (semi ? PC_ITEM_SEMI : 0));
        it->mode = (unsigned short)tpage, it->clut = (unsigned short)clut;
        it->rgb[0][0] = (unsigned char)rgb, it->rgb[0][1] = (unsigned char)(rgb >> 8), it->rgb[0][2] = (unsigned char)(rgb >> 16);
        for (int i = 0; i < 4; i++) {
            it->x[i] = (short)xy[i], it->y[i] = (short)(xy[i] >> 16);
            it->u[i] = (unsigned char)uv[i], it->v[i] = (unsigned char)(uv[i] >> 8);
        }
    }
    return place(ot, cursor, first);
}
/* ---- The text boxes' band and header (INFORMATION, CAUTION, CHECK, the scene messages) ----
 * One record, one layout: the band, its fading edge and the header are made here from it, by the viewport and the look's numbers
 * (project_settings.cpp info_box_*), not by 320 game pixels of a screen copy. vs_menu_drawInformationBoxBackdrop (the game's tick) and the classic Lua's
 * band (hud_bridge.c band_packets, its edge at a fraction of a game pixel) both come to pc_info_box_emit.
 *
 * The band is black over the picture: solid from the box's far edge to the screen's, and past the feather (a ramp of opacity from
 * the near stop at the feather's start to the far stop at its end, each vertex's own line by the renderer, so the ramp is smooth in the
 * pixels it is drawn in and its edge a fraction of a line where the edge is). It covers the view whatever its shape:
 * `cover` game pixels past the screen's sides. The header is a sprite at the viewport's left edge + `inset`, its top
 * `header_dy` from the feather's far end. */
extern float pc_info_box_feather_min, pc_info_box_feather_max, pc_info_box_alpha_near, pc_info_box_alpha_far, pc_info_box_cover,
    pc_info_box_inset, pc_info_box_body_indent, pc_info_box_header_dy, pc_info_box_body_dy;
extern float pc_info_box_pixel_ratio(void);
static float info_box_fraction;
static int info_floor(float v) { int i = (int)v; return (float)i > v ? i - 1 : i; }
static int info_round(float v) { return info_floor(v + 0.5f); }
/* The fraction of a game pixel the edge the next pc_info_box_emit is given (its whole pixels) lies past (0 for the game's own tick). */
void pc_info_box_set_fraction(float fraction) { info_box_fraction = fraction < 0.0f ? 0.0f : fraction > 0.999f ? 0.999f : fraction; }
/* The text's left origin of a menu's information box (the game's xIndent, `was`), from the layout: the header's inset and the body's indent. */
int pc_info_box_body_x(int was)
{
    (void)was;
    return info_round((pc_info_box_inset + pc_info_box_body_indent) / pc_info_box_pixel_ratio());
}
/* The box's settled top (game pixels: the text's `lines` and the frame's margin up from the screen's bottom): the layout's one origin. */
static float info_box_top(int lines) { return 240.0f - ((float)lines * 13.0f + 4.0f); }
/* The first line of a bottom box's text (the game's yIndent, `was`), from the layout: the settled top and the body's offset. */
int pc_info_box_body_y(int was, int lines, int top)
{
    return top ? was : info_round(info_box_top(lines) + pc_info_box_body_dy);
}
/* A black quad over the screen's width from line `top` to `bottom` (game pixels, fractions kept), solid or with its opacity running
 * from `a0` (0..1) at `y0` to `a1` at `y1`. */
static void info_box_quad(unsigned* ot, float top, float bottom, int ramp, float y0, float a0, float y1, float a1)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    float x0 = -pc_info_box_cover, x1 = 320.0f + pc_info_box_cover;
    if (bottom - top < 0.001f)
        return; /* (nothing to draw: no item, no marker) */
    pc_item* it = pc_frame_add(PC_ITEM_POLY, 0);
    if (it) {
        int y_top = info_floor(top), y_bottom = info_floor(bottom);
        it->verts = 4, it->flags = 0, it->mode = PC_ITEM_INHERIT;
        it->x[0] = it->x[2] = (short)info_round(x0), it->x[1] = it->x[3] = (short)info_round(x1);
        it->y[0] = it->y[1] = (short)y_top, it->y[2] = it->y[3] = (short)y_bottom;
        it->has_sub = 1, it->sub[0] = 0.0f, it->sub[1] = top - (float)y_top, it->sub[2] = bottom - (float)y_bottom;
    }
    place(ot, cursor, first);
    if (ramp)
        pc_frame_fade(first, pc_frame_count(), y0, info_round(a0 * 255.0f), y1, info_round(a1 * 255.0f));
    pc_frame_view_layer(first, PC_LAYER_VIEW_PIXELS);
}
/* The band of a box at `ot`: `top` (it grows from the screen's top), `edge` (the rows it has grown, a whole number and the fraction set by
 * pc_info_box_set_fraction), `lines` (the text's); with `header` the settled box's header sprite (`header_wh`, `header_uv` its size and
 * texels and CLUT words), held to the viewport's left edge when `header_left`. */
void pc_info_box_emit(unsigned* ot, int top, int edge, int lines, int header, int header_wh, int header_uv, int header_left)
{
    float grown = (float)edge + info_box_fraction, screen = 240.0f;
    float feather = (float)lines * 13.0f + 4.0f - grown, big = pc_info_box_cover;
    float boundary, far_end;
    info_box_fraction = 0.0f; /* (given for this call alone) */
    feather = feather < pc_info_box_feather_min ? pc_info_box_feather_min : feather > pc_info_box_feather_max ? pc_info_box_feather_max : feather;
    if (grown < 0.0f)
        grown = 0.0f;
    if (top) { /* the near edge is the box's: the feather runs up from it, solid past it to the screen's top */
        boundary = grown + 1.0f, far_end = boundary - feather;
        info_box_quad(ot, far_end, boundary, 1, boundary, pc_info_box_alpha_near, far_end, pc_info_box_alpha_far);
        info_box_quad(ot, -big, far_end, 0, 0, 0, 0, 0);
    } else {
        boundary = screen - grown, far_end = boundary + feather;
        info_box_quad(ot, boundary, far_end, 1, boundary, pc_info_box_alpha_near, far_end, pc_info_box_alpha_far);
        info_box_quad(ot, far_end, screen + big, 0, 0, 0, 0, 0);
        if (header) {
            int first = pc_frame_count(), y = info_round(info_box_top(lines) + pc_info_box_header_dy);
            float x = pc_info_box_inset / pc_info_box_pixel_ratio(); /* (the same in output pixels in every aspect mode: the fraction rides the item) */
            int whole = info_floor(x);
            vs_battle_spriteItem(NULL, 0x80, (y << 16) | (whole & 0xffff), header_wh, (int)0xE100000C, header_uv);
            for (int i = first; i < pc_frame_count(); i++) {
                pc_item* it = pc_frame_item(i);
                if (it)
                    it->has_sub = 1, it->sub[0] = x - (float)whole, it->sub[1] = it->sub[2] = 0.0f;
            }
            if (header_left)
                pc_frame_view_layer(first, PC_LAYER_MENU_LEFT);
        }
    }
}

/* The room's sky (draw_items.h pc_sky_*): one item, placed where the sky's packets were linked: the ordering table's far slot. */
static unsigned* sky_slot(void) { return (unsigned*)((char*)vs_scratch_menu()->orderingTable + 0x1FFC); }
/* The weather's sparkles (draw_items.h pc_weather_*): staged one at a time, then one item placed at `ot`. */
void vs_battle_weatherSparkle(int x, int y, int z, int prev_x, int prev_y, int odd) { pc_weather_sparkle(x, y, z, prev_x, prev_y, odd); }
int vs_battle_weatherSparklesItem(unsigned* ot, int fade)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    if (pc_weather_sparkles_end(fade))
        cursor_set(pc_frame_place(first, 1, ot, cursor));
    return first;
}
int vs_battle_weatherFlakeItem(unsigned* ot, const short* pos, int dx, int dy, int flags, int grey)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    if (pc_weather_flake(pos, dx, dy, flags, grey))
        cursor_set(pc_frame_place(first, 1, ot, cursor));
    return first;
}
int vs_battle_weatherStreakItem(unsigned* ot, const short* pos)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    if (pc_weather_streak(pos))
        cursor_set(pc_frame_place(first, 1, ot, cursor));
    return first;
}
int vs_battle_weatherPoolItem(unsigned* ot, int kind, int count, int vx, int vy, int vz, int ticks)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    const int vel[3] = { vx, vy, vz };
    if (pc_weather_pool(kind, count, vel, ticks))
        cursor_set(pc_frame_place(first, 1, ot, cursor));
    return first;
}
void vs_battle_weatherView(const void* view) { pc_weather_view(view); }
int vs_battle_weatherDropItem(unsigned* ot, int x, int y, int z, int back_x, int back_y, int back_z, int hidden)
{
    const short pos[3] = { (short)x, (short)y, (short)z }, back[3] = { (short)back_x, (short)back_y, (short)back_z };
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    if (pc_weather_drop(pos, back, hidden))
        cursor_set(pc_frame_place(first, 1, ot, cursor));
    return first;
}
int vs_battle_weatherSplashItem(unsigned* ot, int x, int y, int z, int frame, int hidden)
{
    const short pos[3] = { (short)x, (short)y, (short)z };
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    if (pc_weather_splash(pos, frame, hidden))
        cursor_set(pc_frame_place(first, 1, ot, cursor));
    return first;
}
int vs_battle_skySphereItem(const int* colours, const void* view)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    if (pc_sky_sphere(colours, view))
        cursor_set(pc_frame_place(first, 1, sky_slot(), cursor));
    return first;
}
int vs_battle_skyFlatItem(int rgb, int page, int clut, int u, int v)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    if (pc_sky_flat(rgb, page, clut, u, v))
        cursor_set(pc_frame_place(first, 1, sky_slot(), cursor));
    return first;
}
int vs_battle_skyPanoramaItem(const void* layout, int page, int clut, int scroll_x, int scroll_y, int roll_cos, int roll_sin)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    if (pc_sky_panorama(layout, page, clut, scroll_x, scroll_y, roll_cos, roll_sin))
        cursor_set(pc_frame_place(first, 1, sky_slot(), cursor));
    return first;
}
/* A textured Gouraud quad (GT4), opaque or semi-transparent: the page word and CLUT it names, `rgb`, `xy` and `uv` per corner (colours
 * 0xBBGGRR, places x low and y high, texels u low and v high). */
int vs_battle_gt4PlainItem(unsigned* ot, int semi, int tpage, int clut, const int* rgb, const int* xy, const int* uv)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    pc_item* it = pc_frame_add(PC_ITEM_POLY, 0);
    if (it) {
        it->verts = 4, it->flags = (unsigned short)(PC_ITEM_TEXTURED | PC_ITEM_SHADED | (semi ? PC_ITEM_SEMI : 0));
        it->mode = (unsigned short)tpage, it->clut = (unsigned short)clut;
        for (int i = 0; i < 4; i++) {
            it->x[i] = (short)xy[i], it->y[i] = (short)(xy[i] >> 16);
            it->u[i] = (unsigned char)uv[i], it->v[i] = (unsigned char)(uv[i] >> 8);
            it->rgb[i][0] = (unsigned char)rgb[i], it->rgb[i][1] = (unsigned char)(rgb[i] >> 8), it->rgb[i][2] = (unsigned char)(rgb[i] >> 16);
        }
    }
    return place(ot, cursor, first);
}
/* A shaded quad (POLY_G4) drawn in the E1 word `mode`, the E1 word `after` left as the draw mode (colours 0xBBGGRR, corners x low, y high). */
void vs_battle_g4AfterItem(unsigned* ot, int mode, int after, const int* rgb, const int* xy)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    pc_item* it = pc_frame_add(PC_ITEM_POLY, 0);
    if (it) {
        it->verts = 4, it->flags = PC_ITEM_SHADED | PC_ITEM_AFTER;
        it->mode = (unsigned short)(mode & 0x3fff), it->after = (unsigned short)(after & 0x3fff);
        for (int i = 0; i < 4; i++) {
            it->x[i] = (short)xy[i], it->y[i] = (short)(xy[i] >> 16);
            it->rgb[i][0] = (unsigned char)rgb[i], it->rgb[i][1] = (unsigned char)(rgb[i] >> 8), it->rgb[i][2] = (unsigned char)(rgb[i] >> 16);
        }
    }
    place(ot, cursor, first);
}
/* A flat line drawn in the E1 word `mode` (its draw mode set before it, as the packet that held both did). */
int vs_battle_lineModeItem(unsigned* ot, int semi, int rgb, int xy0, int xy1, int mode)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    pc_item* it = pc_frame_add(PC_ITEM_LINE, 0);
    if (it) {
        it->flags = semi ? PC_ITEM_SEMI : 0, it->mode = (unsigned short)(mode & 0x3fff);
        pc_frame_wire_take(it);
        it->x[0] = (short)xy0, it->y[0] = (short)(xy0 >> 16), it->x[1] = (short)xy1, it->y[1] = (short)(xy1 >> 16);
        it->rgb[0][0] = (unsigned char)rgb, it->rgb[0][1] = (unsigned char)(rgb >> 8), it->rgb[0][2] = (unsigned char)(rgb >> 16);
    }
    return place(ot, cursor, first);
}
/* A shaded line (LINE_G2) between two points, semi-transparent when `semi`; returns the item. */
int vs_battle_lineItem(unsigned* ot, int semi, int rgb0, int xy0, int rgb1, int xy1)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    pc_item* it = pc_frame_add(PC_ITEM_LINE, 0);
    if (it) {
        it->flags = PC_ITEM_SHADED | (semi ? PC_ITEM_SEMI : 0), it->mode = PC_ITEM_INHERIT;
        it->x[0] = (short)xy0, it->y[0] = (short)(xy0 >> 16), it->x[1] = (short)xy1, it->y[1] = (short)(xy1 >> 16);
        it->rgb[0][0] = (unsigned char)rgb0, it->rgb[0][1] = (unsigned char)(rgb0 >> 8), it->rgb[0][2] = (unsigned char)(rgb0 >> 16);
        it->rgb[1][0] = (unsigned char)rgb1, it->rgb[1][1] = (unsigned char)(rgb1 >> 8), it->rgb[1][2] = (unsigned char)(rgb1 >> 16);
    }
    return place(ot, cursor, first);
}
/* An effect trail's segment: a textured Gouraud quad (GT4) at slot `depth` of the table scratch.unk4, bracketed by the default draw
 * mode as the effect plugins' packets were (effectItem.h), semi-transparent when `semi`. `rgb`, `xy` and `uv` per corner as the
 * others (rgb 0xBBGGRR; xy x low, y high; uv u low, v high), `tpage` its page word and `clut` its CLUT. */
void vs_battle_gt4Item(int depth, int semi, int tpage, int clut, const int* rgb, const int* xy, const int* uv)
{
    unsigned* cursor = cursor_get();
    pc_item* it = pc_frame_poly_at(depth, PC_ITEM_POLY, 4, PC_ITEM_TEXTURED | PC_ITEM_SHADED | PC_ITEM_BRACKET | (semi ? PC_ITEM_SEMI : 0),
        vs_scratch_menu()->orderingTable, &cursor);
    cursor_set(cursor);
    if (!it)
        return;
    it->mode = (unsigned short)tpage, it->clut = (unsigned short)clut;
    for (int i = 0; i < 4; i++) {
        it->x[i] = (short)xy[i], it->y[i] = (short)(xy[i] >> 16);
        it->u[i] = (unsigned char)uv[i], it->v[i] = (unsigned char)(uv[i] >> 8);
        it->rgb[i][0] = (unsigned char)rgb[i], it->rgb[i][1] = (unsigned char)(rgb[i] >> 8), it->rgb[i][2] = (unsigned char)(rgb[i] >> 16);
    }
}
/* The staged polygons (pc_prim_stage_polygon) as one item of `owner`'s at their slots of the same table. */
void vs_battle_commitPrims(const void* owner)
{
    unsigned* cursor = cursor_get();
    pc_prim_commit_owned(owner, vs_scratch_menu()->orderingTable, &cursor);
    cursor_set(cursor);
}
/* The item (from vs_battle_lineItem, vs_battle_ft4Item) left out of the hardware picture, still in the game's own. */
void vs_battle_itemHardwareHidden(int item)
{
    pc_item* it = pc_frame_item(item);
    if (it)
        it->flags |= PC_ITEM_HW_HIDDEN;
}
/* The item bracketed as the effects' packets were: the default draw mode set before it, the dithering one after (PC_ITEM_BRACKET). */
void vs_battle_itemBracket(int item)
{
    pc_item* it = pc_frame_item(item);
    if (it)
        it->flags |= PC_ITEM_BRACKET;
}
/* The textured polygon item drawn after the draw mode `e1` (GP0 E1): the packet that began with that word (PC_ITEM_BEFORE). */
void vs_battle_itemBefore(int item, int e1)
{
    pc_item* it = pc_frame_item(item);
    if (it)
        it->flags |= PC_ITEM_BEFORE, it->before = (unsigned short)(e1 & 0x3fff);
}
/* The item left with the draw mode `e1` (GP0 E1) set after it (PC_ITEM_AFTER). */
void vs_battle_itemAfter(int item, int e1)
{
    pc_item* it = pc_frame_item(item);
    if (it)
        it->flags |= PC_ITEM_AFTER, it->after = (unsigned short)(e1 & 0x3fff);
}
/* SetDrawMode's DR_MODE: the draw mode (E1 bits; -1: none) and the texture window, the box (x, y, w, h) of the page its texels wrap in
 * (tex_window.h; the whole page: none). */
void vs_battle_drawModeItem(unsigned* ot, int e1, int window_x, int window_y, int window_w, int window_h)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    pc_item* it = pc_frame_add(PC_ITEM_MODE_SET, 0);
    if (it) {
        it->mode = e1 == -1 ? PC_ITEM_INHERIT : (unsigned short)(e1 & 0x3fff); /* (-1: the texture window alone, no draw mode word) */
        pc_item_set_window(it, pc_tex_window_box(window_x, window_y, window_w, window_h));
    }
    place(ot, cursor, first);
}
/* The drawing area (x, y, w, h) and, when `offset`, the draw offset (ox, oy): GP0 E3, E4 and E5. */
void vs_battle_areaItem(unsigned* ot, int x, int y, int w, int h, int offset, int ox, int oy)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    pc_item* it = pc_frame_add(PC_ITEM_AREA, 0);
    if (it) {
        it->x[0] = (short)x, it->y[0] = (short)y, it->w = (short)w, it->h = (short)h;
        if (offset)
            it->flags |= PC_ITEM_OFFSET, it->x[1] = (short)ox, it->y[1] = (short)oy;
    }
    place(ot, cursor, first);
}
/* DR_STP: the mask bit set when drawing (E6). */
void vs_battle_maskItem(unsigned* ot, int on)
{
    unsigned* cursor = cursor_get();
    int first = pc_frame_count();
    pc_item* it = pc_frame_add(PC_ITEM_MASK, 0);
    if (it)
        it->x[0] = (short)(on != 0);
    place(ot, cursor, first);
}

/* A talk bubble's face cell (vs_menu_drawTextBoxFrame): a triangle or quad, its corners as x low, y high words. */
void vs_battle_bubbleCell(int verts, const int* xy) { pc_bubble_cell(verts, xy); }

/* An outline edge of the bubble's frame between two points (x low, y high words), staged before the face cells. */
void vs_battle_bubbleEdge(int from, int to) { pc_bubble_edge(from, to); }

/* The staged cells as the box's two items: the outline's edges and the faces at the table entry `face` (a flat-coloured textured polygon of the bubble's paper
 * texture a cell: `rgb` its brightness) and the shadows at `shadow` (one slot under: a black polygon and its outline a cell), where
 * the polygons linked. */
void vs_battle_bubbleItems(unsigned* face, unsigned* shadow, int rgb)
{
    int first, count;
    if (!pc_bubble_commit(&first, &count))
        return;
    for (int part = 1; part <= 2; part++) {
        unsigned* cursor = cursor_get();
        int item = pc_frame_count();
        if (pc_bubble_item(first, count, part, rgb))
            cursor_set(pc_frame_place(item, 1, part == 1 ? face : shadow, cursor));
    }
}

short vs_battle_aiPackActorAiPersistenceFlags(int id);


/* 7C4F4.s: decide whether action slot (row, column) is usable and record it in
 * bit 7 of the slot's flags. Type 1 checks a signed 16-bit resource and a
 * blocking flag; type 3 compares cost plus half the high stat against the low
 * stat; type 4 checks a second signed resource. A 0x2000 state allows only
 * types 1 and 2. Rows with a count below 2 are never usable. */
int vs_battle_aiRefreshAiActionUsability(void* state, int row, int column);


extern void vs_battle_aiApplyActorActionReaction(void*, void*);
extern void vs_battle_aiPropagateActorRelationships(void*);
/* 73C84.s: run vs_battle_aiApplyActorActionReaction for every actor, then vs_battle_aiPropagateActorRelationships for every
 * actor (the second pass also receives the context in $a1, which it ignores).
 * The original walks the list as a do-while; an empty list would fault. */
void vs_battle_aiApplyActionRelationshipChanges(void* context);


/* 73B0C.s: copy an actor's stat words (0x18, 0x1c, 0x30, 0x948) and the
 * 0x528-byte block at 0x398 from src to dst, tail-calling vs_main_memcpy. */
void vs_battle_aiCopyPlanningActorStats(void* src, void* dst);


/* 7C4F4.s: derive three condition bytes from the actor's paired 16-bit stats
 * (low = current, high = maximum) and the state threshold at 0x17:
 * 0x12 = low1 * 2 < high1; 0x11 = threshold and (low2 < threshold or
 * low2 * 2 < high2); 0x10 = status flags. The original loads 0x90000 with lui
 * and then overwrites it with ori $zero, so the mask is 0xE2B0. */
void vs_battle_aiRefreshAiResourceRestrictions(void* state);


/* 73C24.s: snapshot each listed actor's id and stat words into a 0x18-byte
 * record indexed by id. Like the original do-while, an empty list faults. */
void vs_battle_aiCaptureActorConditionTable(void* snapshots);

void vs_battle_aiCopyActionCandidate(void* dst, void* src);


/* 73C84.s: bit 15 (vs_battle_aiIsActionHarmfulToActor) or 14 (vs_battle_aiIsActionBeneficialToActor) of the action's
 * target flags. For action 0x60 against an actor of class 2 the original
 * returns the whole shifted halfword xor 1, not just the inverted bit. */
int vs_battle_aiIsActionHarmfulToActor(int action, int id);

int vs_battle_aiIsActionBeneficialToActor(int action, int id);


extern int vs_battle_aiFallbackCandidateCount;
extern unsigned vs_battle_aiFallbackSlotMask;
extern unsigned char* vs_battle_aiFallbackCandidates; /* the fallback candidates (16 entries of 0x14 bytes) */
/* 73C84.s: remember the first candidate for each action slot whose action has
 * flag 0x40, up to 16 entries. The slot bit is set even when the list is full. */
void vs_battle_aiCacheFallbackActionCandidate(void* candidate, void* info);


/* 7C4F4.s: whether a candidate may target actor id. Requires a peer and a
 * relation >= 2; candidate bit 5 adds a relation < 3 check against the action's
 * target mask (unless action flag 0x100); bit 4 rejects relation < 3; a slot
 * flag bit 1 rejects targeting oneself. */
int vs_battle_aiCanAiActionAffectActor(void* state, void* candidate, int id);


extern unsigned char (*vs_battle_aiCandidateExclusions)[256]; /* the (target, action) used flags */
/* 73B0C.s: append a scored candidate (up to 16, nonzero weight) to the state's
 * list at 0x2F0, record its pointer at 0x430, and mark (target, action) used. */
void vs_battle_aiAppendActionCandidate(void* state, void* candidate);


/* 7E05C.s vs_core_sortPointersByDescendingKey: K&R quicksort of candidate pointers by their first
 * word (score), descending. The original packs left/right into bytes when
 * saving them, which is lossless for the 16-entry lists it sorts. The list
 * holds 4-byte guest pointers (PS1 layout of the AI record). */
/* 73C84.s: give the first `count` candidates (0x430) one chance each, in
 * order, to take the lead: a candidate with a nonzero byte at bit 5 of word 4
 * wins when rand() & 0x7F is below its weight (bits 19-26 of word 0xC,
 * capped at 0x4C); it swaps with the first entry and the rest are re-sorted
 * (L800E6958, the vs_core_sortPointersByDescendingKey quicksort from index 1). */
extern void vs_battle_aiSetTemporaryAwarenessIndicator(void*, int, int);
extern void vs_battle_aiRequestCommandWithCooldown(void*, int, int);
/* 73C84.s: mark target `id` (word 0x1A4 + id * 4) as classification 3 and
 * clear bits 8-14. Unless it already was, the actor first reacts: byte 0x18
 * is set (the original's rand() & 0x7F < 0x80 always holds, but rand is
 * still drawn), then vs_battle_aiSetTemporaryAwarenessIndicator(6, 0x28) and vs_battle_aiRequestCommandWithCooldown(2, 0x80). */
void vs_battle_aiMakeTargetHostile(void* state, int id);


extern int vs_battle_aiUpdatePatrolCombatBehavior(void*);
extern void vs_battle_aiFindNearestActiveWaypoint(void*, void*);
/* 70D4C.s: choose the movement mode at 0x12E. Actors already running
 * vs_battle_aiUpdatePatrolCombatBehavior, or whose best candidate's flags miss the mask at 0x2D, use
 * mode 1; otherwise mode 2 and a waypoint search into 0x134. */
void vs_battle_aiSelectActionMovementMode(void* state);


extern unsigned short (*vs_battle_aiTileFlagMap)[32];
extern unsigned vs_battle_aiAttributeActorMask;
extern int vs_battle_aiSecondPerceptionTarget;
extern void vs_battle_aiCacheActorAiWorkingState(void); /* pc/src/actor_update.c */
extern void vs_battle_aiUpdatePerceivingActor(void);
extern void vs_battle_aiUpdateActorDecisions(void);
extern void vs_battle_aiAnimateEngagementPhase(void);
extern void vs_battle_aiSaveMovementRandomState(void);
/* 7C7E0.s: per-frame AI driver. The original walks the null-terminated
 * routine table D_800F16BC: vs_battle_aiCacheActorAiWorkingState, 0x800E50C8 (advance to the next
 * active actor), 0x800E5100 (move $sp to the scratchpad at 0x1F800374),
 * vs_battle_aiUpdatePerceivingActor, vs_battle_aiUpdateActorDecisions, vs_battle_aiAnimateEngagementPhase, 0x800E5110 (restore $sp) and
 * vs_battle_aiSaveMovementRandomState. The table is fixed data, so it is called directly here; the
 * stack switch is a speed trick and is not reproduced (the host stack does not
 * overwrite scratchpad below 0x374 as the original's frames would). */
void vs_battle_aiRunActorAiUpdateStages(void);


extern void vs_battle_setActorMarker(int, int);
/* 6FA0C.s: forward (id, value) to vs_battle_setActorMarker for nonzero actor ids. For id 0
 * the original falls into vs_battle_aiIsEngagementReady's tail and returns 1; otherwise $v0 is
 * whatever vs_battle_setActorMarker leaves (callers ignore it). */
int vs_battle_aiSetActorAwarenessIndicator(int id, int value);

int vs_battle_aiIsEngagementReady(void* state);

/* 6FA6C.s: count down the timer at 0x12A. On reaching zero send 0 (L800D8254),
 * otherwise send the halfword at 0x138, both for the state's actor id. */
void vs_battle_aiUpdateTemporaryAwarenessIndicator(void* state);


/* 7B5DC.s: count down the two per-actor byte timers at 0x155 and 0x13F,
 * stopping at zero. */
void vs_battle_aiTickActorDecisionTimers(void* state);


extern int vs_core_mathSquaredVectorLength(int, int, int);
/* 7BDD4.s: squared distance between two short XYZ positions, with height
 * offsets added to each Y; falls through into vs_core_mathSquaredVectorLength (GTE SQR). */
int vs_core_mathSquaredDistanceWithHeightOffsets(short* a, short* b, int a_height, int b_height);


/* 7B5DC.s: whether height y is above the floor of the navigation cell at
 * (x >> 7, z >> 7) in the grid (64-byte rows) cached at scratchpad 0x3BC. A cell with
 * bit 13 set has floor 0; otherwise floor = sign15(sign((cell & 0x3FF) << 6)
 * - ((cell & 0x1C00) >> 3)). Returns 1 when y < floor. */
int vs_field_isPositionAboveGround(int x, int y, int z);

/* 7B5DC.s: sample 16 points from `from` toward `to` (each Y lowered by its
 * height argument, X read as unsigned 16-bit) in steps of delta >> 4; return 1
 * as soon as a sample has y >= floor (vs_field_isPositionAboveGround returns 0; Y grows down). */
int vs_field_isTerrainSegmentBlocked(short* from, short* to, int from_height, int to_height);

