/* The room's weather (T24, pc/docs/plans/2026-12-05-t24-effects.md): included by draw_items.c, after sky_native.inc.
 *
 * The game moves the particles and decides which are alive; it hands over, per sparkle, where it is on the screen, how deep, where it was a
 * frame ago and whether its slot is odd (pc_weather_sparkle), and the room's fade. It makes one draw item (PC_ITEM_WEATHER), no tile. The
 * renderer owns the look: the brightness a depth and the fade make, the size, the trail of two fainter tiles back along the motion, and
 * what is left out. The tiles are made at the frame's draw from the state and handed on as the typed items the walk draws, in the order
 * the game's tiles had (last made first), so the picture at the game's tick is the one the game built.
 *
 * Look parameters, all data (settings keys weather_density, weather_size, weather_brightness; the dev tools' panel next to the sky's):
 * the share of sparkles drawn (1: all), their size scale and a brightness scale. The defaults draw what the game drew. */

enum { WEATHER_NONE, WEATHER_SPARKLES, WEATHER_DROP, WEATHER_SPLASH, WEATHER_FLAKE, WEATHER_STREAK, WEATHER_POOL }; /* the item's `verts`: what it is */
static vs_gte_view weather_view PC_SAVED_STATE; /* the camera the frame's rain is projected through */
static int weather_drops, weather_splashes;         /* the last frame's, for the RPC */
static int weather_drops_now, weather_splashes_now; /* this frame's, as made */
static int weather_flakes, weather_flakes_now, weather_streaks, weather_streaks_now;
extern int pc_gte_anchored; /* PsyX_GTE.cpp: > 0 while projections are not narrowed (widescreen) */
#define WEATHER_MAX 1024

typedef struct {
    short x, y, z, prev_x, prev_y;
    unsigned char odd, pad;
} weather_sparkle;

typedef struct {
    int kind, count, fade;
    weather_sparkle sparkle[WEATHER_MAX];
} pc_weather_state;
static pc_weather_state weather_now PC_SAVED_STATE = { 0 };
static weather_sparkle weather_stage[WEATHER_MAX];
static int weather_staged;
static int weather_drawn_tiles; /* the last frame's, for the RPC */

float pc_weather_density = 1.0f;
float pc_weather_size = 1.0f;
float pc_weather_brightness = 1.0f;
/* The box (a free camera flies; see the comment above pc_weather_pool): its edge in world units, the density as a multiple of the game's
 * (1: as dense per volume as the pool is at the game's camera), the frames the game's particles take to give way to the box's and back. */
float pc_weather_box_size = 16384.0f;
float pc_weather_box_density = 1.0f;
float pc_weather_box_fade = 12.0f;

typedef struct {
    int kind, count, vel[3], time; /* the pool as the game last handed it; the ticks it has run (the box's particles are on the same clock) */
} weather_pool;
static weather_pool pool_now PC_SAVED_STATE;
/* Not saved: a photo render rewinds the game's state, and the blend has to go on across renders. */
static float weather_blend;      /* 0: the game's particles, 1: the box's */
static float weather_seen = -1;  /* the particles the game drew a frame, smoothed (-1: not yet measured) */
static float weather_rate;       /* particles of the box drawn per particle of a reference box, from the two above */
static int weather_pool_kind, weather_ref_frames;
static int weather_box_total, weather_box_drawn, weather_box_ref, weather_box_ref_here, weather_box_measure; /* the last box: its particles, those on the view; the reference box's on the view */

void pc_weather_sparkle(int x, int y, int z, int prev_x, int prev_y, int odd)
{
    if (weather_staged >= WEATHER_MAX)
        return;
    weather_stage[weather_staged++] = (weather_sparkle) { (short)x, (short)y, (short)z, (short)prev_x, (short)prev_y, (unsigned char)(odd != 0), 0 };
}

int pc_weather_sparkles_end(int fade)
{
    pc_item* it = pc_frame_add(PC_ITEM_WEATHER, 0);
    if (!it) {
        weather_staged = 0;
        return 0;
    }
    it->verts = WEATHER_SPARKLES;
    weather_now.kind = WEATHER_SPARKLES, weather_now.count = weather_staged, weather_now.fade = fade;
    memcpy(weather_now.sparkle, weather_stage, (size_t)weather_staged * sizeof weather_stage[0]);
    weather_staged = 0;
    return 1;
}

static void weather_tile(pc_item* out, int x, int y, int size, int grey)
{
    memset(out, 0, sizeof *out);
    out->kind = PC_ITEM_TILE, out->flags = PC_ITEM_SEMI, out->mode = PC_ITEM_INHERIT;
    out->x[0] = (short)x, out->y[0] = (short)y, out->w = (short)size, out->h = (short)size;
    out->rgb[0][0] = out->rgb[0][1] = out->rgb[0][2] = (unsigned char)grey;
}

/* The tiles of the state: a sparkle is one tile, and when it has a place a frame ago, two fainter ones (half and a quarter of its
 * brightness): that place and its mirror about the sparkle. */
static int weather_build(const pc_weather_state* w, pc_item* out, int max)
{
    int n = 0;
    float density = pc_weather_density < 0 ? 0 : pc_weather_density > 1 ? 1 : pc_weather_density;
    unsigned keep = (unsigned)(density * 65536.0f);
    for (int k = 0; k < w->count && w->kind == WEATHER_SPARKLES; k++) {
        const weather_sparkle* s = &w->sparkle[k];
        int x = s->x, y = s->y;
        int brightness = (255 - s->z) / 4, color = brightness - (w->fade - 32);
        int size = s->odd ? 2 : 1;
        if (density < 1.0f && ((((unsigned)k * 2654435761u) >> 8) & 0xffff) >= keep)
            continue;
        if (color < 0)
            color = 0;
        if (pc_weather_brightness != 1.0f)
            color = (int)((float)color * pc_weather_brightness + 0.5f);
        if (color > 255)
            color = 255;
        if (pc_weather_size != 1.0f) {
            size = (int)((float)size * pc_weather_size + 0.5f);
            if (size < 1)
                size = 1;
        }
        if ((unsigned)x < 320 && (unsigned)y < 240 && n < max)
            weather_tile(&out[n++], x, y, size, color);
        if ((unsigned short)s->prev_x < 320 && (unsigned short)s->prev_y < 240 && n + 2 <= max) {
            color >>= 1;
            weather_tile(&out[n++], s->prev_x, s->prev_y, size, color);
            color >>= 1;
            weather_tile(&out[n++], x - (x - s->prev_x) * 2, y - (y - s->prev_y) * 2, size, color);
        }
    }
    return n;
}

void pc_weather_view(const void* view)
{
    weather_view = *(const vs_gte_view*)view;
    weather_flakes = weather_flakes_now, weather_flakes_now = 0;
    weather_streaks = weather_streaks_now, weather_streaks_now = 0;
    weather_drops = weather_drops_now, weather_splashes = weather_splashes_now;
    weather_drops_now = weather_splashes_now = 0;
}

int pc_weather_drop(const short pos[3], const short back[3], int hidden)
{
    pc_item* it = pc_frame_add(PC_ITEM_WEATHER, 0);
    if (!it)
        return 0;
    weather_drops_now++;
    it->verts = WEATHER_DROP, it->flags = (unsigned short)(hidden ? PC_ITEM_HW_HIDDEN : 0);
    it->x[0] = pos[0], it->y[0] = pos[1], it->x[1] = pos[2];
    it->x[2] = back[0], it->y[2] = back[1], it->x[3] = back[2];
    return 1;
}

int pc_weather_splash(const short pos[3], int frame, int hidden)
{
    pc_item* it = pc_frame_add(PC_ITEM_WEATHER, 0);
    if (!it)
        return 0;
    weather_splashes_now++;
    it->verts = WEATHER_SPLASH, it->flags = (unsigned short)(hidden ? PC_ITEM_HW_HIDDEN : 0);
    it->x[0] = pos[0], it->y[0] = pos[1], it->x[1] = pos[2], it->x[2] = (short)frame;
    return 1;
}

int pc_weather_flake(const short pos[3], int dx, int dy, int flags, int grey)
{
    pc_item* it = pc_frame_add(PC_ITEM_WEATHER, 0);
    if (!it)
        return 0;
    weather_flakes_now++;
    it->verts = WEATHER_FLAKE;
    it->x[0] = pos[0], it->y[0] = pos[1], it->x[1] = pos[2], it->y[1] = (short)dx, it->x[2] = (short)dy, it->y[2] = (short)flags, it->y[3] = (short)grey;
    return 1;
}

int pc_weather_streak(const short pos[3])
{
    pc_item* it = pc_frame_add(PC_ITEM_WEATHER, 0);
    if (!it)
        return 0;
    weather_streaks_now++;
    it->verts = WEATHER_STREAK;
    it->x[0] = pos[0], it->y[0] = pos[1], it->x[1] = pos[2];
    return 1;
}

static uint32_t* weather_arena;
static vs_gte_result weather_project(const short v[3])
{
    return vs_gte_run(VS_GTE_RTPS, &weather_view, v, 0);
}
static short weather_point(int op, const short v[3], short* y)
{
    vs_gte_result r = vs_gte_run(op, &weather_view, v, 0);
    *y = r.sy;
    return r.sx;
}
/* The game's own items while the box takes over: out of the way (1) or as faint as the blend leaves them. */
static void weather_fade(pc_item* t)
{
    if (weather_blend > 0.0f)
        t->flags |= PC_ITEM_OPACITY, t->opacity = (unsigned short)((1.0f - weather_blend) * 256.0f);
}
/* A flake: its place projected not narrowed (the game anchored the projection), one or two tiles: the first at it, the second offset by
 * (dx, dy), each 1 or 2 pixels square; a landed flake is one grey tile. Made first-first, drawn last-first. */
static int weather_build_flake(const pc_item* in, pc_item* out)
{
    const short pos[3] = { in->x[0], in->y[0], in->x[1] };
    int flags = in->y[2], n = 0;
    short sy, sx;
    pc_gte_anchored++;
    sx = weather_point(VS_GTE_RTPS, pos, &sy);
    pc_gte_anchored--;
    if (flags & 1)
        weather_tile(&out[n++], sx, sy, flags & 4 ? 2 : 1, in->y[3]);
    if (flags & 2)
        weather_tile(&out[n++], sx + in->y[1], sy + in->x[2], flags & 8 ? 2 : 1, in->y[3]);
    return n;
}
/* A streak: from the place's projection to that of the place 192 lower (y runs down), a quad widened at the head by a 32nd of the way
 * across (its fourth corner's y as the game computed it: the step along x added, not subtracted). */
static void weather_build_streak(const pc_item* in, pc_item* out)
{
    static const unsigned char colour[4][3] = { { 32, 8, 32 }, { 192, 64, 64 }, { 0, 0, 0 }, { 32, 8, 32 } };
    const short low[3] = { in->x[0], (short)(in->y[0] + 192), in->x[1] };
    const short pos[3] = { in->x[0], in->y[0], in->x[1] };
    short y1, y2, x1, x2;
    int dx, dy;
    pc_gte_anchored++; /* (the game anchored the projection) */
    x1 = weather_point(VS_GTE_RTPS, pos, &y1);
    x2 = weather_point(VS_GTE_RTPS, low, &y2);
    pc_gte_anchored--;
    dx = (x2 - x1) / 32, dy = (y2 - y1) / 32;
    memset(out, 0, sizeof *out);
    out->kind = PC_ITEM_POLY, out->verts = 4, out->flags = PC_ITEM_SHADED | PC_ITEM_SEMI, out->mode = PC_ITEM_INHERIT;
    out->x[0] = (short)(x1 + dx + dy), out->y[0] = (short)(y1 + dy - dx);
    out->x[1] = x1, out->y[1] = y1;
    out->x[2] = x2, out->y[2] = y2;
    out->x[3] = (short)(x1 + dx - dy), out->y[3] = (short)(dx + (y1 + dy));
    for (int i = 0; i < 4; i++)
        memcpy(out->rgb[i], colour[i], 3);
}
/* A drop: the semi-transparent shaded line between the projections of its place and of the place a wind step back (blue-grey, fading). */
static void weather_build_drop(const pc_item* in, pc_item* out)
{
    const short pos[3] = { in->x[0], in->y[0], in->x[1] }, back[3] = { in->x[2], in->y[2], in->x[3] };
    memset(out, 0, sizeof *out);
    out->kind = PC_ITEM_LINE, out->flags = (unsigned short)(PC_ITEM_SHADED | PC_ITEM_SEMI | (in->flags & PC_ITEM_HW_HIDDEN)), out->mode = PC_ITEM_INHERIT;
    out->x[0] = weather_point(VS_GTE_RTPS, pos, &out->y[0]);
    out->x[1] = weather_point(VS_GTE_RTPS, back, &out->y[1]);
    out->rgb[0][0] = 96, out->rgb[0][1] = 96, out->rgb[0][2] = 128;
    out->rgb[1][0] = 32, out->rgb[1][1] = 32, out->rgb[1][2] = 100;
}
/* A splash: a semi-transparent textured quad 48 units square on the floor about the drop's place, frame `frame` of the strip. */
static void weather_build_splash(const pc_item* in, pc_item* out)
{
    static const short corner[4][2] = { { -24, -24 }, { 24, -24 }, { -24, 24 }, { 24, 24 } };
    int frame = in->x[2] * 16;
    memset(out, 0, sizeof *out);
    out->kind = PC_ITEM_POLY, out->verts = 4, out->flags = (unsigned short)(PC_ITEM_TEXTURED | PC_ITEM_SEMI | (in->flags & PC_ITEM_HW_HIDDEN));
    out->mode = 0x71, out->clut = 0x38BF;
    out->rgb[0][0] = out->rgb[0][1] = out->rgb[0][2] = 0x80;
    for (int i = 0; i < 4; i++) {
        const short v[3] = { (short)(in->x[0] + corner[i][0]), in->y[0], (short)(in->x[1] + corner[i][1]) };
        out->x[i] = weather_point(VS_GTE_RTPS, v, &out->y[i]);
        out->u[i] = (unsigned char)((frame + (i & 1) * 16) & 0xff), out->v[i] = (unsigned char)(192 + (i >> 1) * 16);
    }
}


/* ---- the box ----
 *
 * While a free camera flies (photo mode, the editor) the game's pool is the pool as the game's camera left it: its recycling of what is off
 * the view is the game's camera's, so the free camera sees the particles where the game's did. The box is the renderer's own pool about the
 * camera: world-fixed particles on a hashed lattice that wrap about the eye (so it follows the camera), moving on the pool's clock at the
 * velocity the game hands over, culled as the game culls (the same window, the same depths), made into the game's own items by the builders
 * above. Its density per volume is the game's at the game's camera: the same box is run (a reference one) through the game's view while the
 * game's camera is the one flying, and the particles of it on the view compared with the ones the game drew; that ratio sets the box's
 * count for its size. */
enum { BOX_REF_N = 16384, BOX_REF_EVERY = 4, BOX_MAX = 16384 };
#define BOX_REF_SIZE 16384.0
#include "view.h"
extern int pc_weather_drop_hidden(int x, int y, int z) __attribute__((weak)); /* environment.cpp: the drop is under a roof or behind a wall */

static unsigned box_hash(unsigned x)
{
    x ^= x >> 16, x *= 0x7feb352dU, x ^= x >> 15, x *= 0x846ca68bU, x ^= x >> 16;
    return x;
}
static double box_frac(unsigned i, unsigned k) { return (double)(box_hash(i * 4u + k + 1u) >> 8) / 16777216.0; }
/* The eye in the world: the view rotates then translates, so it is where that gives the origin (the rotation is 4096 a unit). */
static void box_eye(double e[3])
{
    for (int k = 0; k < 3; k++) {
        e[k] = 0;
        for (int j = 0; j < 3; j++)
            e[k] -= (double)weather_view.rot[j][k] * (double)weather_view.t[j] / 4096.0;
    }
}
/* The game's column the particles fall in (world y, y runs down): rain and snow from the room's ceiling, the streaks rising from the floor. */
static void box_column(int kind, double* lo, double* span)
{
    if (kind == 4)
        *lo = -1024.0, *span = 1280.0;
    else
        *lo = -2816.0, *span = 2816.0;
}
/* Whether a projected place is on the view the way the game's own culling of this kind decides (its window and its depths). */
static int box_on_view(int kind, const vs_gte_result* r, int margin)
{
    int x = r->sx, y = r->sy, depth = (int)r->otz;
    if (y < 1 || y > 239 || depth >= 2048)
        return 0;
    if (kind == 1)
        return x > 0 && x < 320 && depth > 4;
    if (kind == 4)
        return x > -margin && x < 320 + margin && depth > 64;
    return x > -margin && x < 320 + margin && depth > 4;
}
typedef void (*box_emit)(void* ctx, int i, const short pos[3], const short back[3]);
/* The box of `n` particles `size` across, its places on the view: each is handed to `emit` (when there is one); the count of them. */
static int box_run(int kind, int n, double size, const weather_pool* pool, box_emit emit, void* ctx)
{
    double eye[3], lo, span, half = size * 0.5;
    int seen = 0, margin = pc_view_margin(pc_view_n()); /* the culling margin past the 4:3 sides (view.h) */
    box_eye(eye);
    box_column(kind, &lo, &span);
    if (kind == 1)
        margin = 0; /* (the game's rain is not widened) */
    for (int i = 0; i < n; i++) {
        double p[3] = { box_frac((unsigned)i, 0) * size + (double)pool->vel[0] * pool->time, 0, box_frac((unsigned)i, 2) * size + (double)pool->vel[2] * pool->time };
        double y = box_frac((unsigned)i, 1) * span + (double)pool->vel[1] * pool->time;
        short pos[3], back[3];
        vs_gte_result r;
        for (int k = 0; k < 3; k += 2) {
            double w = p[k] - eye[k];
            w -= size * floor(w / size);
            p[k] = eye[k] + w - half;
        }
        y -= span * floor(y / span);
        p[1] = lo + y;
        if (fabs(p[0]) > 32000.0 || fabs(p[2]) > 32000.0)
            continue;
        pos[0] = (short)lround(p[0]), pos[1] = (short)lround(p[1]), pos[2] = (short)lround(p[2]);
        if (kind != 1)
            pc_gte_anchored++;
        r = weather_project(pos);
        if (kind != 1)
            pc_gte_anchored--;
        if (!box_on_view(kind, &r, margin))
            continue;
        seen++;
        if (emit) {
            back[0] = (short)(pos[0] - pool->vel[0]), back[1] = (short)(pos[1] - pool->vel[1]), back[2] = (short)(pos[2] - pool->vel[2]);
            emit(ctx, i, pos, back);
        }
    }
    return seen;
}
/* How many particles the box has: the rate the game's camera measured, for the reference's size, by the box's size and density settings. */
static int box_count(void)
{
    double size = pc_weather_box_size < 256.0f ? 256.0f : pc_weather_box_size;
    double n = (double)weather_rate * BOX_REF_N * (size / BOX_REF_SIZE) * (size / BOX_REF_SIZE) * (double)pc_weather_box_density;
    return n > BOX_MAX ? BOX_MAX : n < 0 ? 0 : (int)(n + 0.5);
}
/* The pool's box, from the game's own state as the game's camera has it. */
int pc_weather_pool(int kind, int count, const int vel[3], int ticks)
{
    int live = pc_live_camera_active && pc_live_camera_active(), seen;
    float step = 1.0f / (pc_weather_box_fade > 1.0f ? pc_weather_box_fade : 1.0f), size = pc_weather_box_size < 256.0f ? 256.0f : pc_weather_box_size;
    pc_item* it;
    weather_blend += live ? step : -step;
    weather_blend = weather_blend < 0.0f ? 0.0f : weather_blend > 1.0f ? 1.0f : weather_blend;
    if (kind != weather_pool_kind)
        weather_pool_kind = kind, weather_seen = -1, weather_rate = 0;
    memcpy(pool_now.vel, vel, sizeof pool_now.vel);
    pool_now.kind = kind, pool_now.count = count, pool_now.time += ticks;
    if (!live && weather_blend <= 0.0f) { /* the game's camera is the one that flies: the density to match is its */
        seen = kind == 1 ? weather_drops : kind == 2 ? weather_flakes : weather_streaks; /* (the frame before's, counted as the items were made) */
        weather_seen = weather_seen < 0 ? (float)(seen > 0 ? seen : count) : weather_seen * 0.9f + (float)seen * 0.1f;
        if (weather_ref_frames++ % BOX_REF_EVERY == 0 || weather_box_ref <= 0) /* (the view moves little a frame: a count in a fourth of them) */
            weather_box_ref = box_run(kind, BOX_REF_N, BOX_REF_SIZE, &pool_now, NULL, NULL);
        weather_rate = weather_box_ref > 0 ? weather_seen / (float)weather_box_ref : 0.0f;
    }
    weather_box_total = box_count();
    it = pc_frame_add(PC_ITEM_WEATHER, 0);
    if (!it)
        return 0;
    it->verts = WEATHER_POOL;
    it->x[1] = (short)kind; /* (nothing of what the renderer measured is in the item: the item list is saved state, and a restored run has measured otherwise) */
    return 1;
}

typedef struct {
    const pc_item* item;
    int* mode;
    unsigned* window;
    int kind, blend, drawn, shown;
} box_draw;
static void box_emit_one(void* ctx, int i, const short pos[3], const short back[3])
{
    box_draw* d = ctx;
    pc_item in, out[2];
    int n = 1, page = d->kind == 1 ? 96 : d->kind == 4 ? 32 : 0x71;
    memset(&in, 0, sizeof in);
    if (d->kind == 1) {
        in.x[0] = pos[0], in.y[0] = pos[1], in.x[1] = pos[2], in.x[2] = back[0], in.y[2] = back[1], in.x[3] = back[2];
        if (pc_weather_drop_hidden && pc_weather_drop_hidden(pos[0], pos[1], pos[2]))
            in.flags |= PC_ITEM_HW_HIDDEN;
        weather_build_drop(&in, out);
    } else if (d->kind == 4) {
        in.x[0] = pos[0], in.y[0] = pos[1], in.x[1] = pos[2];
        weather_build_streak(&in, out);
    } else {
        in.x[0] = pos[0], in.y[0] = pos[1], in.x[1] = pos[2];
        in.y[1] = (short)(64.0 * sin((double)(i & 127) * 32.0 * 2.0 * 3.14159265358979 / 4096.0));
        in.x[2] = (short)(-64.0 * cos((double)(i & 127) * 32.0 * 2.0 * 3.14159265358979 / 4096.0));
        in.y[2] = (short)(3 | ((i & 1) ? 4 : 8)), in.y[3] = 255;
        n = weather_build_flake(&in, out);
    }
    for (int k = n - 1; k >= 0; k--) {
        out[k].flags |= (unsigned short)(in.flags & PC_ITEM_HW_HIDDEN);
        out[k].mode = (unsigned short)PC_ITEM_MODE(page);
        if (d->item->flags & PC_ITEM_ANCHORED)
            out[k].flags |= PC_ITEM_ANCHORED, out[k].anchor = d->item->anchor, out[k].anchor_span = d->item->anchor_span;
        if (d->blend < 256)
            out[k].flags |= PC_ITEM_OPACITY, out[k].opacity = (unsigned short)d->blend;
        draw_one(&out[k], weather_arena + (size_t)((d->shown * 2 + k) % (WEATHER_MAX * 3)) * STRIDE, d->mode, d->window, -1, 0);
    }
    d->shown++;
}
static void draw_weather_box(const pc_item* item, int* mode, unsigned* window)
{
    box_draw d = { item, mode, window, item->x[1], (int)lroundf(weather_blend * 256.0f), 0, 0 };
    int before = *mode, total = box_count();
    weather_box_drawn = 0;
    if (d.blend <= 0 || total <= 0 || (d.kind != 1 && d.kind != 2 && d.kind != 4))
        return;
    if (!weather_arena && !(weather_arena = malloc((size_t)WEATHER_MAX * 3 * STRIDE * sizeof *weather_arena)))
        return;
    weather_box_drawn = box_run(d.kind, total, (double)(pc_weather_box_size < 256.0f ? 256.0f : pc_weather_box_size), &pool_now, box_emit_one, &d);
    if (weather_box_measure) /* (the RPC has asked once: the reference box on this view with each draw, to compare the density per volume with the game's camera's; the pair is the last draw's) */
        weather_box_ref_here = box_run(d.kind, BOX_REF_N, BOX_REF_SIZE, &pool_now, NULL, NULL);
    if (before >= 0 && *mode != before) { /* (the box's draw mode is not the one the items after it expect) */
        pc_item restore;
        memset(&restore, 0, sizeof restore);
        restore.kind = PC_ITEM_MODE_SET, restore.mode = (unsigned short)before;
        draw_one(&restore, weather_arena, mode, window, -1, 0);
    }
}

static void draw_weather(const pc_item* item, int* mode, unsigned* window)
{
    if (item->verts == WEATHER_POOL) {
        draw_weather_box(item, mode, window);
        return;
    }
    if (item->verts != WEATHER_SPARKLES && weather_blend >= 1.0f) /* (the box's particles are the picture's: a free camera flies) */
        return;
    if (item->verts == WEATHER_STREAK) {
        pc_item one;
        if (!weather_arena && !(weather_arena = malloc((size_t)WEATHER_MAX * 3 * STRIDE * sizeof *weather_arena)))
            return;
        weather_build_streak(item, &one);
        weather_fade(&one);
        if (item->flags & PC_ITEM_ANCHORED)
            one.flags |= PC_ITEM_ANCHORED, one.anchor = item->anchor, one.anchor_span = item->anchor_span;
        draw_one(&one, weather_arena + (size_t)((int)(item - pc_item_frame.item) % (WEATHER_MAX * 3)) * STRIDE, mode, window, -1, 0);
        return;
    }
    if (item->verts == WEATHER_FLAKE) {
        pc_item two[2];
        int n = weather_build_flake(item, two);
        if (!weather_arena && !(weather_arena = malloc((size_t)WEATHER_MAX * 3 * STRIDE * sizeof *weather_arena)))
            return;
        for (int k = n - 1; k >= 0; k--) {
            weather_fade(&two[k]);
            if (item->flags & PC_ITEM_ANCHORED) /* (the game anchored the snow to the scene, widescreen's) */
                two[k].flags |= PC_ITEM_ANCHORED, two[k].anchor = item->anchor, two[k].anchor_span = item->anchor_span;
            draw_one(&two[k], weather_arena + (size_t)(((int)(item - pc_item_frame.item) * 2 + k) % (WEATHER_MAX * 3)) * STRIDE, mode, window, -1, 0);
        }
        return;
    }
    if (item->verts == WEATHER_DROP || item->verts == WEATHER_SPLASH) {
        pc_item one;
        int slot = (int)(item - pc_item_frame.item) % (WEATHER_MAX * 3);
        if (!weather_arena && !(weather_arena = malloc((size_t)WEATHER_MAX * 3 * STRIDE * sizeof *weather_arena)))
            return;
        if (item->verts == WEATHER_DROP)
            weather_build_drop(item, &one);
        else
            weather_build_splash(item, &one);
        weather_fade(&one);
        draw_one(&one, weather_arena + (size_t)slot * STRIDE, mode, window, -1, 0);
        return;
    }
    static pc_item list[WEATHER_MAX * 3];
    int max = (int)(sizeof list / sizeof list[0]), n;
    if (!weather_arena && !(weather_arena = malloc((size_t)max * STRIDE * sizeof *weather_arena)))
        return;
    n = weather_build(&weather_now, list, max);
    weather_drawn_tiles = n;
    for (int k = n - 1; k >= 0; k--) {
        if (item->flags & PC_ITEM_ANCHORED)
            list[k].flags |= PC_ITEM_ANCHORED, list[k].anchor = item->anchor, list[k].anchor_span = item->anchor_span;
        draw_one(&list[k], weather_arena + (size_t)k * STRIDE, mode, window, -1, 0);
    }
}

int pc_weather_json(char* out, int size)
{
    weather_box_measure = 1;
    return snprintf(out, (size_t)size, "{\"kind\":\"%s\",\"sparkles\":%d,\"flakes\":%d,\"streaks\":%d,\"drops\":%d,\"splashes\":%d,\"fade\":%d,\"tiles\":%d,\"density\":%g,\"size\":%g,\"brightness\":%g,\"box\":{\"total\":%d,\"drawn\":%d,\"reference\":%d,\"reference_here\":%d,\"blend\":%g,\"seen\":%g,\"rate\":%g,\"size\":%g,\"density\":%g,\"fade\":%g}}",
        weather_now.kind == WEATHER_SPARKLES ? "sparkles" : "none", weather_now.count, weather_flakes, weather_streaks, weather_drops, weather_splashes, weather_now.fade, weather_drawn_tiles, (double)pc_weather_density,
        (double)pc_weather_size, (double)pc_weather_brightness, weather_box_total, weather_box_drawn, weather_box_ref, weather_box_ref_here, (double)weather_blend, (double)weather_seen,
        (double)weather_rate, (double)pc_weather_box_size, (double)pc_weather_box_density, (double)pc_weather_box_fade);
}
