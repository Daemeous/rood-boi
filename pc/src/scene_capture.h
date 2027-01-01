/* Captured room geometry (scene_capture.c), shared with the editor view. */
#ifndef ROOD_SCENE_CAPTURE_H
#define ROOD_SCENE_CAPTURE_H
#include <stdint.h>
#include "room_polygon.h"

typedef struct {
    float position[3]; /* world space */
    uint8_t rgb[3]; /* baked vertex colour (128 = neutral texture modulation) */
    uint8_t u, v;
} scene_vertex;
typedef struct {
    scene_vertex vertex[3];
    room_texture texture; /* the polygon's (room_polygon.h) */
    uint8_t blend; /* the polygon's blend mode (room_polygon.blend) */
    uint16_t group;
    uint32_t flags; /* group flags: 0x8000 alternate set, low byte camera-facing cutaway mask */
    uint8_t code; /* GPU polygon command (bit 1 semi-transparent, bit 0 raw texture) */
    uint8_t quad; /* 0 a triangle; a quad's halves: 1 (vertex 1-2 is its diagonal), 2 (vertex 0-2) */
    uint8_t moving; /* its group is one the room's data moves (pc_room_group_moves): captured where it was then; the
                     * path tracer takes the group from the draw instead (vk_rt.inc's movers) */
    uint32_t polygon; /* the polygon's byte offset in the room data block */
} scene_triangle;
/* The words the renderers and their shaders take for a scene triangle's texture (the PS1's: its page word with the blend mode, and
 * its palette word), put together here and nowhere else. */
static inline unsigned scene_triangle_page_word(const scene_triangle* t) { return room_texture_page_word(t->texture, t->blend); }
static inline unsigned scene_triangle_palette_word(const scene_triangle* t) { return room_texture_palette(t->texture); }

#ifdef __cplusplus
extern "C" {
#endif
void pc_scene_studio_room(const void* data, unsigned length);
const scene_triangle* pc_scene_triangle_data(int* count);
/* The room geometry block last captured while it is still the game's loaded
 * room (vs_battle_roomData), and its size in bytes; NULL while a room loads
 * (the old block freed, the disc reading the next room, possibly into the
 * same memory) and until the new block is captured. pc_scene_room_data:
 * the same block. */
const void* pc_scene_room_block(unsigned* length);
const void* pc_scene_room_data(void);
/* Group `index`'s polygon block in a room geometry block of `length` bytes
 * (its triangle and quad counts), or NULL when the group's record or its
 * polygons do not lie inside the block. */
const unsigned* pc_room_group_geometry(
    const void* data, unsigned length, unsigned index, unsigned* tris, unsigned* quads);
int pc_scene_serial(void);
/* Where a group the room's data moves (scene_triangle.moving) is now against where it was captured: world_now =
 * rotation * world_captured + translation, from its record in the loaded room block (the game's side; identity and 0
 * for any other group). pc_scene_moved_point: a captured point of the group where it is now. */
int pc_scene_group_motion(unsigned group, float rotation[3][3], float translation[3]);
void pc_scene_moved_point(unsigned group, const float in[3], float out[3]);
/* Every moving group's motion (as pc_scene_group_motion, row-major 3x4: rotation | translation), groups ascending, at most
 * `max`; *signature changes when any of them does (and with the room). Returns how many. */
enum { PC_SCENE_MOTIONS_MAX = 256 };
int pc_scene_motions(uint16_t groups[], float motion[][12], int max, unsigned* signature);
/* A point through one of those motions. */
static inline void pc_scene_motion_apply(const float m[12], const float in[3], float out[3])
{
    float p[3] = { in[0], in[1], in[2] };
    for (int r = 0; r < 3; r++)
        out[r] = m[r * 4] * p[0] + m[r * 4 + 1] * p[1] + m[r * 4 + 2] * p[2] + m[r * 4 + 3];
}
/* Room texture effects (room_effects.c) animate some triangles' UVs: the
 * triangles' UVs follow the drawn frame (updated once per game frame), the
 * indices of those triangles, and a serial that changes whenever one did
 * (the ray-traced scene re-reads their UVs). */
const int* pc_scene_animated(int* count);
int pc_scene_uv_serial(void);
/* The room triangle under world point `p` (within `slack` units of its
 * plane, inside its edges), -1 when none. */
int pc_scene_triangle_at(const float p[3], float slack);
unsigned pc_scene_facing(void);
int pc_scene_camera_inverse(float inverse[3][3]);
int pc_scene_camera_get(float rotation[3][3], float translation[3], float* h, float* ofx, float* ofy);
/* The GTE camera of the frame the game is building, without the presented
 * picture's override (pc_scene_camera_get: the picture's camera). */
int pc_scene_game_camera(float rotation[3][3], float translation[3], float* h, float* ofx, float* ofy);
int pc_scene_game_inverse(float inverse[3][3]);
int pc_scene_game_projection(float* h, float* ofx, float* ofy);
/* The captured room's bounds, and its main floor's height (world y; 0: none). */
void pc_scene_bounds(float lo[3], float hi[3]);
int pc_scene_floor(float* y);
/* The room's floor seen from above, a PC_SCENE_FLOOR_GRID x PC_SCENE_FLOOR_GRID
 * grid over its bounds (x, z): per cell the lowest up-facing level face's
 * height (world y; the street, not the roofs above it), each cell the
 * lowest of its neighbours too (a street's edge is the street), cells
 * without a floor from their neighbours. With the room setting
 * haze_interior on, black shells (groups whose every triangle has vertex
 * colour 0) count for nothing; off, the grid is the old one. heights[j * N + i]: cell i in x, j in z; corner
 * (lo_x, lo_z), cell size (cell_x, cell_z). Cached per capture. Returns 0
 * without a captured room (or no level face). The ground fog lies on it
 * (atmosphere.cpp). */
#define PC_SCENE_FLOOR_GRID 24
int pc_scene_floor_grid(float heights[PC_SCENE_FLOOR_GRID * PC_SCENE_FLOOR_GRID], float corner[2], float cell[2]);
/* The same grid's cells (floor_grid.h PC_FLOOR_EMPTY / SOLID / FILLED):
 * where the room has a floor (any up-facing face up to haze_interior_slope
 * degrees, default 60, not a black shell), and its holes up to 2 x the room setting haze_interior_fill
 * cells across. The haze and ground fog keep to them (atmosphere.cpp). */
int pc_scene_floor_cells(unsigned char cells[PC_SCENE_FLOOR_GRID * PC_SCENE_FLOOR_GRID]);
#ifdef __cplusplus
}
#endif
#endif
