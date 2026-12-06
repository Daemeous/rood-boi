#include "view.h"
/* The sky (T24, pc/docs/plans/2026-12-05-t24-effects.md): included by draw_items.c, after lower() and draw_one().
 *
 * The game says which sky the room shows and what drives it: the gradient sphere's five ring colours and the camera's rotation, the flat
 * backdrop's tint, the panorama's tiles, scroll and roll. It makes one draw item (PC_ITEM_SKY) and no polygon. The renderer owns the
 * geometry: the dome's vertices and triangles are data (pc/assets/environment/sky_dome.txt), turned by the camera's rotation here, at the
 * frame's draw; the panorama's tile grid is laid out here. The polygons are made at draw time from the state and handed on as the typed
 * items the walk draws (anchors, mode tracking and order as the game's own items had them: the picture is the one the game built), so a
 * camera other than the game's (the display-rate presenter, photo mode) is a different `view` over the same state.
 *
 * Look parameters, all data: the dome's mesh (the file; ROOD_SKY_DOME names another), sky_dome_scale (the dome's size about the eye: the
 * gradient's reach) and sky_dome_lift (screen pixels the dome is moved down), settings keys and the dev tools' Lighting panel's Sky row.
 * The defaults draw what the game drew. */

enum { SKY_NONE, SKY_SPHERE, SKY_FLAT, SKY_PANORAMA };
#define SKY_TILES 961 /* a layout's width and height are at most 31 */
#define SKY_DOME_VERTS 64
#define SKY_DOME_TRIS 128

typedef struct {
    short uv[4]; /* the tile's rectangle in its page: x, y, w, h */
    unsigned char colour[4][4]; /* the four corners' colours: r, g, b and the corner's colour mode bit */
} sky_tile;

typedef struct {
    int kind;
    int widescreen;        /* the view is widened: the sphere is the 3D view's own part, not 4:3 */
    int colour[5];         /* sphere: the rings' colours 0x00BBGGRR, zenith to nadir */
    vs_gte_view view;      /* sphere: the camera's rotation (and translation, zero for a free camera): the dome turns with it */
    int rgb;               /* flat: the tint (0x00BBGGRR); */
    int page, clut;        /* flat and panorama: the texture page word and CLUT the picture is read from */
    int texel[2];          /* flat: the one texel the quad stretches */
    int columns, rows;     /* panorama: the layout's size in tiles */
    int scroll[2];         /* panorama: the layout's offset, in pixels (what the camera's yaw and pitch and the room's offset make) */
    int roll[2];           /* panorama: cos and sin of the camera's roll, 4.12 */
    sky_tile tile[SKY_TILES];
} pc_sky_state;
static pc_sky_state sky_now PC_SAVED_STATE = { 0 };

/* Tuning (settings keys sky_dome_scale, sky_dome_lift). */
float pc_sky_dome_scale = 1.0f;
float pc_sky_dome_lift = 0.0f;
static int sky_drawn_triangles; /* the last frame's, for the RPC */

/* ---- the dome (data) ---- */
static struct {
    int tried, verts, tris;
    short v[SKY_DOME_VERTS][3];
    unsigned char ring[SKY_DOME_VERTS];
    unsigned char t[SKY_DOME_TRIS][3];
} dome;

static void sky_dome_load(void)
{
    const char* path = getenv("ROOD_SKY_DOME");
    FILE* f;
    char line[160];
    dome.tried = 1;
    f = fopen(path && *path ? path : "pc/assets/environment/sky_dome.txt", "r");
    if (!f) {
        fprintf(stderr, "[sky] no dome mesh (%s): the sphere is not drawn\n", path && *path ? path : "pc/assets/environment/sky_dome.txt");
        return;
    }
    while (fgets(line, sizeof line, f)) {
        int a, b, c, d;
        if (sscanf(line, "v %d %d %d %d", &a, &b, &c, &d) == 4 && dome.verts < SKY_DOME_VERTS && d >= 0 && d < 5) {
            dome.v[dome.verts][0] = (short)a, dome.v[dome.verts][1] = (short)b, dome.v[dome.verts][2] = (short)c;
            dome.ring[dome.verts++] = (unsigned char)d;
        } else if (sscanf(line, "t %d %d %d", &a, &b, &c) == 3 && dome.tris < SKY_DOME_TRIS && a >= 0 && b >= 0 && c >= 0) {
            dome.t[dome.tris][0] = (unsigned char)a, dome.t[dome.tris][1] = (unsigned char)b, dome.t[dome.tris++][2] = (unsigned char)c;
        }
    }
    fclose(f);
    for (int i = 0; i < dome.tris; i++)
        for (int j = 0; j < 3; j++)
            if (dome.t[i][j] >= dome.verts) { /* (a mesh that names a vertex it does not have is not drawn) */
                fprintf(stderr, "[sky] dome triangle %d names vertex %d of %d: the sphere is not drawn\n", i, dome.t[i][j], dome.verts);
                dome.tris = 0;
                return;
            }
}

/* ---- what the game submits ---- */
extern int pc_gte_widescreen;                                 /* the 3D view is widened (widescreen.h) */
extern int pc_live_camera_active(void) __attribute__((weak)); /* a free camera flies */
#define PC_ANCHOR_SCENE 0x14                                  /* 2D that is part of the 3D view (widescreen.h) */
static int sky_begin(int kind)
{
    pc_item* it = pc_frame_add(PC_ITEM_SKY, 0);
    if (!it)
        return 0;
    memset(&sky_now, 0, offsetof(pc_sky_state, tile));
    sky_now.kind = kind;
    return 1;
}
/* The gradient sphere: the five ring colours, and the camera's view (its rotation turns the dome; the translation is the eye's, zero when a free camera flies). */
int pc_sky_sphere(const int colour[5], const void* view)
{
    if (!sky_begin(SKY_SPHERE))
        return 0;
    memcpy(sky_now.colour, colour, sizeof sky_now.colour);
    sky_now.view = *(const vs_gte_view*)view;
    if (pc_live_camera_active && pc_live_camera_active()) /* (the sphere is about the eye: the free camera's view matrix is built from its own, which would offset the sky) */
        sky_now.view.t[0] = sky_now.view.t[1] = sky_now.view.t[2] = 0;
    sky_now.widescreen = pc_view_n();
    if (sky_now.widescreen)
        pc_frame_anchor(pc_frame_count() - 1, pc_frame_count(), PC_ANCHOR_SCENE);
    return 1;
}
/* The flat backdrop: a texel of the page, stretched over the view, tinted. */
int pc_sky_flat(int rgb, int page, int clut, int u, int v)
{
    if (!sky_begin(SKY_FLAT))
        return 0;
    sky_now.rgb = rgb, sky_now.page = page, sky_now.clut = clut, sky_now.texel[0] = u, sky_now.texel[1] = v;
    return 1;
}
/* The panorama: the layout's tiles (a pointer to its width, height, a word, then its tiles), the page and CLUT, the scroll and the roll. */
int pc_sky_panorama(const void* layout, int page, int clut, int scroll_x, int scroll_y, int roll_cos, int roll_sin)
{
    const int* head = layout;
    int n;
    if (!layout || head[0] < 1 || head[1] < 1 || head[0] > 31 || head[1] > 31 || !sky_begin(SKY_PANORAMA))
        return 0;
    sky_now.columns = head[0], sky_now.rows = head[1];
    n = head[0] * head[1];
    memcpy(sky_now.tile, head + 3, (size_t)n * sizeof sky_now.tile[0]);
    sky_now.page = page, sky_now.clut = clut, sky_now.scroll[0] = scroll_x, sky_now.scroll[1] = scroll_y;
    sky_now.roll[0] = roll_cos, sky_now.roll[1] = roll_sin;
    sky_now.widescreen = pc_view_n();
    pc_frame_anchor(pc_frame_count() - 1, pc_frame_count(), PC_ANCHOR_SCENE);
    return 1;
}

/* ---- the polygons, made at the draw ---- */

/* The sphere: the dome's vertices through the camera's rotation (no perspective: a screen-sized disc of sky), the triangles that reach the
 * view as shaded items. In creation order: they draw last first, as the game's run did. */
static int sky_build_sphere(const pc_sky_state* s, pc_item* out, int max)
{
    int xyz[SKY_DOME_VERTS][4], count = 0, margin = pc_view_margin(s->widescreen);
    if (!dome.tried)
        sky_dome_load();
    for (int i = 0; i < dome.verts; i++) {
        short vector[3] = { dome.v[i][0], dome.v[i][1], dome.v[i][2] };
        if (pc_sky_dome_scale != 1.0f)
            for (int k = 0; k < 3; k++) {
                float scaled = (float)vector[k] * pc_sky_dome_scale;
                vector[k] = (short)(scaled > 32767.0f ? 32767 : scaled < -32768.0f ? -32768 : (int)(scaled < 0 ? scaled - 0.5f : scaled + 0.5f));
            }
        vs_gte_result r = vs_gte_run(VS_GTE_RTV0TR, &s->view, vector, __builtin_return_address(0));
        xyz[i][0] = r.mac[1], xyz[i][1] = r.mac[2], xyz[i][2] = r.mac[3], xyz[i][3] = s->colour[dome.ring[i]];
    }
    int lift = (int)(pc_sky_dome_lift < 0 ? pc_sky_dome_lift - 0.5f : pc_sky_dome_lift + 0.5f);
    for (int i = 0; i < dome.tris && count < max; i++) {
        const int* v[3];
        int x[3], y[3];
        for (int j = 0; j < 3; j++) {
            v[j] = xyz[dome.t[i][j]];
            x[j] = v[j][0] + 160;
            y[j] = v[j][1] + 120 + lift;
        }
        if (v[0][2] <= 0 && v[1][2] <= 0 && v[2][2] <= 0)
            continue;
        if ((x[0] < -margin && x[1] < -margin && x[2] < -margin) || (x[0] >= 320 + margin && x[1] >= 320 + margin && x[2] >= 320 + margin)
            || (y[0] < 0 && y[1] < 0 && y[2] < 0) || (y[0] >= 224 && y[1] >= 224 && y[2] >= 224))
            continue;
        pc_item* item = &out[count++];
        memset(item, 0, sizeof *item);
        item->kind = PC_ITEM_POLY, item->verts = 3, item->flags = PC_ITEM_SHADED, item->mode = PC_ITEM_INHERIT;
        for (int j = 0; j < 3; j++) {
            item->x[j] = (short)x[j], item->y[j] = (short)y[j];
            item->rgb[j][0] = (unsigned char)v[j][3], item->rgb[j][1] = (unsigned char)(v[j][3] >> 8), item->rgb[j][2] = (unsigned char)(v[j][3] >> 16);
        }
    }
    return count;
}

/* The flat backdrop: one textured quad over the 320 x 240 view. */
static int sky_build_flat(const pc_sky_state* s, pc_item* out)
{
    static const short corner[4][2] = { { 0, 0 }, { 320, 0 }, { 0, 240 }, { 320, 240 } };
    pc_item* item = &out[0];
    memset(item, 0, sizeof *item);
    item->kind = PC_ITEM_POLY, item->verts = 4, item->flags = PC_ITEM_TEXTURED;
    item->mode = (unsigned short)s->page, item->clut = (unsigned short)s->clut;
    item->rgb[0][0] = (unsigned char)s->rgb, item->rgb[0][1] = (unsigned char)(s->rgb >> 8), item->rgb[0][2] = (unsigned char)(s->rgb >> 16);
    for (int i = 0; i < 4; i++) {
        item->x[i] = corner[i][0], item->y[i] = corner[i][1];
        item->u[i] = (unsigned char)(s->texel[0] + (i & 1)), item->v[i] = (unsigned char)(s->texel[1] + (i >> 1));
    }
    return 1;
}

/* The panorama: the layout's 32 x 32 tiles, wrapped every 1024 pixels across, scrolled and rolled; then the black tile over the view behind them. */
static int sky_build_panorama(const pc_sky_state* s, pc_item* out, int max)
{
    int count = 0;
    int c = s->roll[0], n = s->roll[1], step_c = c * 32, step_s = n * 32;
    int wide = pc_view_margin(s->widescreen);
    for (int row = 0; row < s->rows * 32; row += 32) {
        int y = row - s->scroll[1];
        for (int col = 0; col < 1024; col += 32) {
            int x = ((col + s->scroll[0]) & 1023) - 512;
            int sx = c * x - n * y, sy = n * x + c * y;
            if (sx < -0x40000 - (wide << 12) || sx > 0x180000 + (wide << 12) || sy < -0x40000 || sy > 0x130000)
                continue;
            const sky_tile* tile = &s->tile[(row / 32) * s->columns + (col / 32) % s->columns];
            if (tile->uv[2] == 0 && tile->uv[3] == 0)
                continue;
            if (count >= max - 1)
                break;
            pc_item* item = &out[count++];
            memset(item, 0, sizeof *item);
            item->kind = PC_ITEM_POLY, item->verts = 4, item->flags = PC_ITEM_TEXTURED | PC_ITEM_SHADED;
            item->mode = (unsigned short)((s->page | (tile->colour[1][3] << 7)) & 0xffff), item->clut = (unsigned short)s->clut;
            const int cx[4] = { sx, sx + step_c, sx - step_s, sx + step_c - step_s }, cy[4] = { sy, sy + step_s, sy + step_c, sy + step_s + step_c };
            for (int i = 0; i < 4; i++) {
                item->x[i] = (short)(cx[i] / 4096), item->y[i] = (short)(cy[i] / 4096);
                item->u[i] = (unsigned char)(tile->uv[0] + (i & 1 ? tile->uv[2] : 0)), item->v[i] = (unsigned char)(tile->uv[1] + (i >> 1 ? tile->uv[3] : 0));
                item->rgb[i][0] = tile->colour[i][0], item->rgb[i][1] = tile->colour[i][1], item->rgb[i][2] = tile->colour[i][2];
            }
        }
    }
    pc_item* black = &out[count++];
    memset(black, 0, sizeof *black);
    black->kind = PC_ITEM_TILE, black->mode = PC_ITEM_INHERIT, black->x[0] = 0, black->y[0] = 0, black->w = 320, black->h = 240;
    return count;
}

/* Draws the sky item: its polygons made from the state and drawn, last made first (the order a run of items at one depth drew in). */
static uint32_t* sky_arena;
static void draw_sky(const pc_item* sky, int* mode, unsigned* window)
{
    static pc_item list[SKY_TILES + SKY_DOME_TRIS + 2];
    int n = 0, max = (int)(sizeof list / sizeof list[0]);
    if (!sky_arena && !(sky_arena = malloc((size_t)max * STRIDE * sizeof *sky_arena)))
        return;
    switch (sky_now.kind) {
    case SKY_SPHERE:
        n = sky_build_sphere(&sky_now, list, max);
        break;
    case SKY_FLAT:
        n = sky_build_flat(&sky_now, list);
        break;
    case SKY_PANORAMA:
        n = sky_build_panorama(&sky_now, list, max);
        break;
    }
    sky_drawn_triangles = n;
    for (int k = n - 1; k >= 0; k--) {
        if (sky->flags & PC_ITEM_ANCHORED)
            list[k].flags |= PC_ITEM_ANCHORED, list[k].anchor = sky->anchor, list[k].anchor_span = sky->anchor_span;
        draw_one(&list[k], sky_arena + (size_t)k * STRIDE, mode, window, -1, 0);
    }
}

int pc_sky_json(char* out, int size)
{
    static const char* const names[] = { "none", "sphere", "flat", "panorama" };
    const pc_sky_state* s = &sky_now;
    int n = snprintf(out, (size_t)size, "{\"kind\":\"%s\",\"colours\":[%d,%d,%d,%d,%d],\"widescreen\":%d,\"tint\":%d,\"polygons\":%d,\"tiles\":%d,\"dome\":{\"vertices\":%d,\"triangles\":%d,"
                     "\"scale\":%g,\"lift\":%g}}",
        names[s->kind & 3], s->colour[0], s->colour[1], s->colour[2], s->colour[3], s->colour[4], s->widescreen, s->rgb, sky_drawn_triangles,
        s->columns * s->rows, dome.verts, dome.tris, (double)pc_sky_dome_scale, (double)pc_sky_dome_lift);
    return n;
}
