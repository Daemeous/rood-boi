#ifndef ROOD_PHOTO_EFFECTS_H
#define ROOD_PHOTO_EFFECTS_H

#include "draw_items.h"
#include "frames.h"
#include "gte_value_core.h"
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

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
    int view_n;            /* captured viewport narrowing used to derive the sky's horizontal bounds */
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

enum { WEATHER_NONE, WEATHER_SPARKLES, WEATHER_DROP, WEATHER_SPLASH, WEATHER_FLAKE, WEATHER_STREAK, WEATHER_POOL }; /* the item's `verts`: what it is */

#define WEATHER_MAX 1024

typedef struct {
    short x, y, z, prev_x, prev_y;
    unsigned char odd, pad;
} weather_sparkle;

typedef struct {
    int kind, count, fade;
    weather_sparkle sparkle[WEATHER_MAX];
} pc_weather_state;

typedef struct {
    int kind, count, vel[3], time; /* the pool as the game last handed it; the ticks it has run (the box's particles are on the same clock) */
} weather_pool;

/* The same world-fixed weather lattice is sampled around both the game
 * camera and the moved camera, at the clock captured with the pool. */
static inline double weather_box_fraction(unsigned i, unsigned axis)
{
    unsigned x = i * 4u + axis + 1u;
    x ^= x >> 16, x *= 0x7feb352dU, x ^= x >> 15, x *= 0x846ca68bU, x ^= x >> 16;
    return (double)(x >> 8) / 16777216.0;
}

static inline int weather_box_position(int kind, int i, double size, const weather_pool* pool,
    const double eye[3], short pos[3])
{
    const double lo = kind == 4 ? -1024.0 : -2816.0;
    const double span = kind == 4 ? 1280.0 : 2816.0;
    const double half = size * 0.5;
    double p[3] = {
        weather_box_fraction((unsigned)i, 0) * size + (double)pool->vel[0] * pool->time,
        0,
        weather_box_fraction((unsigned)i, 2) * size + (double)pool->vel[2] * pool->time
    };
    double y = weather_box_fraction((unsigned)i, 1) * span + (double)pool->vel[1] * pool->time;
    for (int k = 0; k < 3; k += 2) {
        double w = p[k] - eye[k];
        w -= size * floor(w / size);
        p[k] = eye[k] + w - half;
    }
    y -= span * floor(y / span);
    p[1] = lo + y;
    if (fabs(p[0]) > 32000.0 || fabs(p[2]) > 32000.0)
        return 0;
    for (int k = 0; k < 3; ++k)
        pos[k] = (short)lround(p[k]);
    return 1;
}

/* The reference box the box's density is measured with (weather_native.inc box_count): its particles and its edge. */
enum { WEATHER_BOX_REF_N = 16384 };
#define WEATHER_BOX_REF_SIZE 16384.0

/* The draw mode a box particle of `kind` draws with: the page of the game's own items of that kind (its semi-transparency). */
static inline int weather_box_page(int kind) { return kind == 1 ? 96 : kind == 4 ? 32 : 0x71; }

/* A box particle as the game's own item (pc_weather_drop, pc_weather_flake, pc_weather_streak lay theirs out the same way): particle `i`
 * of a box of `kind` at `pos`, a wind step back at `back`. The flakes' second tile and size alternate with the particle. */
static inline void weather_box_item(int kind, int i, const short pos[3], const short back[3], pc_item* in)
{
    memset(in, 0, sizeof *in);
    in->kind = PC_ITEM_WEATHER;
    in->x[0] = pos[0], in->y[0] = pos[1], in->x[1] = pos[2];
    if (kind == 1) {
        in->verts = WEATHER_DROP;
        in->x[2] = back[0], in->y[2] = back[1], in->x[3] = back[2];
    } else if (kind == 4)
        in->verts = WEATHER_STREAK;
    else {
        in->verts = WEATHER_FLAKE;
        in->y[1] = (short)(64.0 * sin((double)(i & 127) * 32.0 * 2.0 * 3.14159265358979 / 4096.0));
        in->x[2] = (short)(-64.0 * cos((double)(i & 127) * 32.0 * 2.0 * 3.14159265358979 / 4096.0));
        in->y[2] = (short)(3 | ((i & 1) ? 4 : 8)), in->y[3] = 255;
    }
}

enum { BUBBLE_FACE = 1, BUBBLE_SHADOW = 2 }; /* the item's `verts`: which part of the box it is */

typedef struct {
    short x[4], y[4];
    unsigned char verts, pad[3];
} bubble_cell;

/* Snowfly's authored samples are screen coordinates with a synthetic depth.
 * Retain both the authored values and world points for a moved camera. */
typedef struct {
    vs_gte_view view;
    int count, fade;
} photo_sparkle_state;

typedef struct {
    weather_sparkle authored;
    float position[3], previous[3];
} photo_sparkle;

typedef struct {
    vs_gte_view view;
    float blend, pool_rate;
} photo_weather_view;

/* Draw state at the point where the typed item is expanded. The draw mode
 * is the effective GPU state, even across placed runs. The drawing area and the draw
 * offset are in `frame`'s units (frames.h; -1: the target's), with the frames as they were then (the renderer
 * places them: photo_draw_area). */
typedef struct {
    int frame, clip[4], offset[2];
    unsigned mode, mask_set, mask_check;
    pc_frames_state frames;
} photo_effect_draw_state;

/* A native patch's world cells already live in its list. Their authored
 * depth rule and the source marker's tier order belong to the held scene. */
typedef struct {
    int64_t order, slot_stride;
    int slot, add, mode, near_depth;
} photo_patch_placement;

typedef struct {
    pc_item item;
    photo_effect_draw_state draw;
    unsigned state_bytes, table_bytes;
} photo_effect_submission;


/* An operation boundary can lie inside a recorded triangle batch. A
 * span keeps both coordinates so the typed expansion it replaces can be
 * dropped without losing its neighboring triangles. */
typedef struct {
    int op, vertex;
} photo_draw_cursor;

/* Each placed cell keeps its own ordering key, including cells emitted in the
 * same native draw. part indexes the cell's entry within that draw range. */
typedef struct {
    int64_t key;
    photo_draw_cursor cursor, end;
    uint32_t list;
    int first, count, native_op; /* recorded draw state for a native range */
    int part, parts;
} photo_scene_placement;

typedef struct {
    photo_draw_cursor first, end;
    size_t effect_offset; /* offset in the retained typed payload, SIZE_MAX for a recorded span */
} photo_scene_draw;

void pc_hwc_photo_placement(const int64_t* keys, int count, int64_t origin);
void pc_hwc_photo_placement_end(void);
void pc_hw_photo_placement_now(const void* keys, int count, int first, int total);
void pc_hw_photo_placement_end_now(void);

int pc_photo_sky_sphere(const pc_sky_state* sky, pc_item* out, int capacity);

int render_photo_sparkles(const vs_gte_view* view, const weather_sparkle* authored,
    int count, photo_sparkle* out);
void pc_photo_effect_draw_state(photo_effect_draw_state* state);
void pc_hwc_photo_effect(const photo_effect_submission* submission,
    const void* state, const void* table);
void pc_hwc_photo_effect_end(void);
void pc_hw_photo_effect_end_now(void);
void pc_hw_photo_effect_now(const photo_effect_submission* submission, const void* data);

#endif
