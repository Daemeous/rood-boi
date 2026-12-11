/* The battle range disk (the filled floor circle of the targeting sphere) as a decal the presenter paints, not the game's rows of lines.
 *
 * The game fills the circle where the sphere meets the floor from one translucent line per scanline, cut by the collision map's 9 x 9 tiles
 * (BATTLE vs_battle_cacheSphereTerrainRow: each tile's collision height and flags decide whether it keeps its piece of the fill), so the fill
 * has tile-shaped holes wherever neighbouring tiles differ. With range_disk 1 (decal, the default) the game's draw (game/battle/pc
 * draw_area_map_screen.zig) hands over only the circle (where, and the two axes of its ellipse), makes no lines, and the Vulkan presenter paints
 * the disk: the circle's flat sheet at the plane's height, clipped by the scene's own depth, and the floor a little above it (pc/shaders/vulkan/
 * scaled.frag range_disk_add). The disk is one continuous shape clipped only by what is really there.
 * OpenGL keeps the game's lines (pc_range_disk_publish answers 0). Tunables are settings (project_settings.cpp range_disk_*, Dev tools panel).
 *
 * Per game frame the circle is recorded (this file, game thread); a present request copies it into its header (present_header.c), the previous
 * game frame's beside it, so an image between two game frames shows the disk between the two like the sphere's wire (gpu_hw.c pc_hw_present_blend). */
#include "range_disk.h"
#include <math.h>
#include <string.h>

/* range_disk: 0 the game's lines (classic), 1 the decal. */
int pc_range_disk = 1;
/* Its colour (rgb, 0..1, scales the ramp below) and the ramp down the screen: the game's rows are green (row / 2) of 255 at the screen's row
 * 0..224, added to what is behind: 0 at the top to 112 / 255 at the bottom. */
float pc_range_disk_color[3] = { 0.0f, 1.0f, 0.0f };
float pc_range_disk_top = 0.0f, pc_range_disk_bottom = 112.0f / 255.0f;
/* The rim's softness (game pixels across); how far above the plane's height (world units) a surface still takes the disk, fading out over its last
 * `soft` (the floor a little higher than the plane: a step, a kerb); and how upward such a surface must face (the y of its normal, full from `up` + 0.3). */
float pc_range_disk_rim = 1.0f;
float pc_range_disk_above = 40.0f, pc_range_disk_below = 300.0f, pc_range_disk_soft = 40.0f, pc_range_disk_up = 0.35f;

extern int pc_vk_active __attribute__((weak));
extern int pc_hw_active __attribute__((weak));
extern unsigned pc_frame_serial(void);

typedef struct {
    float origin[3];
    float m[4]; /* the ellipse's axes: (x, z) - origin = [m0 m1; m2 m3] (cos, sin) */
} record;
static record current, previous;
static int current_ok, previous_ok;
static unsigned current_serial;

/* The decal is drawn only by the hardware renderer on Vulkan; elsewhere the game's lines. */
int pc_range_disk_native(void)
{
    return pc_range_disk == 1 && &pc_vk_active && pc_vk_active && &pc_hw_active && pc_hw_active;
}

int pc_range_disk_publish(int x, int y, int z, int ax, int az, int bx, int bz)
{
    if (!pc_range_disk_native())
        return 0;
    unsigned serial = pc_frame_serial();
    if (!current_ok || current_serial != serial) {
        previous = current;
        previous_ok = current_ok && current_serial + 1 == serial;
        current_serial = serial;
    }
    current_ok = 1;
    current.origin[0] = (float)x, current.origin[1] = (float)y, current.origin[2] = (float)z;
    current.m[0] = (float)ax, current.m[1] = (float)az, current.m[2] = (float)bx, current.m[3] = (float)bz;
    return 1;
}

/* A present request's copy (the game thread): this game frame's circle and the one before it, or none. */
void pc_range_disk_frame(pc_range_disk_header* out)
{
    memset(out, 0, sizeof *out);
    if (!pc_range_disk_native() || !current_ok || pc_frame_serial() != current_serial)
        return;
    out->on = 1;
    out->previous_on = previous_ok;
    out->current = (pc_range_disk_record) { { current.origin[0], current.origin[1], current.origin[2] },
        { current.m[0], current.m[1], current.m[2], current.m[3] } };
    out->before = (pc_range_disk_record) { { previous.origin[0], previous.origin[1], previous.origin[2] },
        { previous.m[0], previous.m[1], previous.m[2], previous.m[3] } };
    for (int i = 0; i < 3; i++)
        out->color[i] = pc_range_disk_color[i];
    out->top = pc_range_disk_top, out->bottom = pc_range_disk_bottom, out->rim = pc_range_disk_rim;
    out->above = pc_range_disk_above, out->below = pc_range_disk_below, out->soft = pc_range_disk_soft, out->up = pc_range_disk_up;
}

/* The presenter's: the two records blended by t (0 the previous game frame's, 1 this one's) as the shader's rows: the circle's place and
 * its axes' inverse. Returns 0 when the circle is degenerate. */
int pc_range_disk_blend(const pc_range_disk_header* h, float t, float origin[3], float inverse[4], float* radius)
{
    if (!h->on)
        return 0;
    if (!h->previous_on || t >= 1.0f)
        t = 1.0f;
    else if (t < 0.0f)
        t = 0.0f;
    const pc_range_disk_record *a = &h->before, *b = &h->current;
    float m[4];
    for (int i = 0; i < 3; i++)
        origin[i] = h->previous_on ? a->origin[i] + (b->origin[i] - a->origin[i]) * t : b->origin[i];
    for (int i = 0; i < 4; i++)
        m[i] = h->previous_on ? a->m[i] + (b->m[i] - a->m[i]) * t : b->m[i];
    float det = m[0] * m[3] - m[1] * m[2];
    if (fabsf(det) < 1.0f)
        return 0;
    inverse[0] = m[3] / det, inverse[1] = -m[1] / det, inverse[2] = -m[2] / det, inverse[3] = m[0] / det;
    *radius = sqrtf(fabsf(det));
    return 1;
}
