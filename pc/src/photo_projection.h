/* Fixed-point camera inputs for projecting a held model. */
#ifndef ROOD_PHOTO_PROJECTION_H
#define ROOD_PHOTO_PROJECTION_H

#include "gte_value_core.h"
#include "render.h"
#include "view.h"
#include <stdint.h>

typedef struct photo_matrix {
    short m[3][3];
    short pad;
    int t[3];
} photo_matrix;

typedef struct photo_projection {
    photo_matrix camera;
    vs_gte_screen screen;
    int centre_x; /* pixel centre for Hor+ narrowing, in 16.16 */
    int narrowing; /* millionths */
    int eye[3]; /* whole world units */
    int angles[3]; /* 4096 to a turn */
    int has_pose_view;
} photo_projection;

typedef struct photo_model_vertex {
    short position[3];
    unsigned short bone;
} photo_model_vertex;

typedef struct {
    unsigned xy, depth;
} photo_projected_vertex;

static inline int photo_project_clamp(int value, int low, int high)
{
    return value < low ? low : value > high ? high : value;
}

/* The reciprocal used by perspective projection. Generate the reciprocal
 * seed from its index, then apply the two integer refinement steps. */
static inline unsigned photo_project_divide(unsigned h, unsigned depth)
{
    if (h >= 2 * depth)
        return 0x1ffff;
    unsigned shift = (unsigned)__builtin_clz(depth) - 16;
    unsigned divisor = depth << shift;
    unsigned index = ((divisor & 0x7fff) + 0x40) >> 7;
    unsigned seed = ((0x40000 / (index + 0x100) + 1) >> 1);
    if (seed < 0x101)
        seed = 0x101;
    int correction = (0x80 - (int)(seed * divisor)) >> 8;
    unsigned reciprocal = (seed * ((unsigned)correction & 0x1ffff) + 0x80) >> 8;
    unsigned result = (unsigned)(((uint64_t)reciprocal * (h << shift) + 0x8000) >> 16);
    return result > 0x1ffff ? 0x1ffff : result;
}

/* RTPS screen and depth outputs. The narrowing is applied before rounding
 * and all inputs belong to the retained view. No projection log is written. */
static inline photo_projected_vertex photo_project_vertex(const photo_projection* projection,
    const photo_matrix* matrix, const short vertex[3])
{
    int view[3];
    for (int row = 0; row < 3; ++row) {
        int64_t sum = (int64_t)matrix->t[row] * 4096;
        for (int col = 0; col < 3; ++col)
            sum += (int)matrix->m[row][col] * vertex[col];
        view[row] = (int)(sum >> 12);
    }
    unsigned depth = photo_project_clamp(view[2], 0, 65535);
    unsigned scale = photo_project_divide((unsigned short)projection->screen.h, depth);
    int64_t x = projection->screen.ofx + (int64_t)photo_project_clamp(view[0], -32768, 32767) * scale;
    int64_t y = projection->screen.ofy + (int64_t)photo_project_clamp(view[1], -32768, 32767) * scale;
    x = projection->centre_x + (x - projection->centre_x) * (PC_VIEW_ONE - projection->narrowing) / PC_VIEW_ONE;
    int sx = photo_project_clamp((int)(x >> 16), -1024, 1023);
    int sy = photo_project_clamp((int)(y >> 16), -1024, 1023);
    return (photo_projected_vertex){ (unsigned short)sx | ((unsigned)(unsigned short)sy << 16), depth };
}

static inline int photo_project_area(unsigned a, unsigned b, unsigned c)
{
    int ax = (short)a, ay = (short)(a >> 16);
    int bx = (short)b, by = (short)(b >> 16);
    int cx = (short)c, cy = (short)(c >> 16);
    return (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
}

uint32_t render_list_rejected_actors(const render_camera* camera);
uint32_t render_photo_rejected_actors(uint32_t scene_list);

/* Return unsorted painter keys for the retained list. A null moved view
 * uses the projection captured with each instance. Each output has space
 * for capacity keys, and counts gives the opaque and translucent sizes.
 * markers, when supplied, receives one bucket per instance. */
int render_photo_actor_keys(uint32_t list, const photo_projection* moved,
    uint64_t* opaque, uint64_t* translucent, int capacity, int counts[2], int* markers, int marker_capacity);

/* Unsorted drop-shadow face keys (bucket, candidate, face) for a held room.
 * Returns the number written, or -1 when the room or capacity is missing. */
int render_photo_shadow_keys(uint32_t list, const photo_projection* view, int hide_actors,
    uint64_t* keys, int capacity);

#endif
