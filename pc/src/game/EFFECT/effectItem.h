/* An effect's polygon or line as a typed draw item (pc/src/draw_items.h). It takes the place in the
 * battle ordering table that the packet had: the marker packet links at slot `depth`, so the item draws
 * among the frame's other packets and native lists where the packet did. The item's fields are the
 * packet's: corners and texels as the GPU takes them, a texture page in `mode`. */
#ifndef VS_EFFECT_ITEM_H
#define VS_EFFECT_ITEM_H
#include "common.h"
#include "scratch.h"
#include "pc/src/draw_items.h"

/* The kinds the plugins draw: semi-transparent, bracketed by the default draw mode (the packets'). */
#define VS_EFFECT_GT4 (PC_ITEM_TEXTURED | PC_ITEM_SHADED | PC_ITEM_SEMI | PC_ITEM_BRACKET)
#define VS_EFFECT_GT3 VS_EFFECT_GT4
#define VS_EFFECT_FT4 (PC_ITEM_TEXTURED | PC_ITEM_SEMI | PC_ITEM_BRACKET)
#define VS_EFFECT_LINE (PC_ITEM_SEMI | PC_ITEM_BRACKET)

/* The frame's packet cursor and ordering table the plugins draw into (the scratch pad's first two words). */
static inline unsigned* vs_effect_cursor(void) { return vs_scratch.nextPrim; }
static inline void vs_effect_set_cursor(unsigned* cursor) { vs_scratch.nextPrim = cursor; }
static inline unsigned* vs_effect_ot(void) { return vs_scratch.depthOt; }

static inline pc_item* vs_effect_item(int kind, int verts, int flags, int depth)
{
    unsigned* cursor = vs_effect_cursor();
    pc_item* item = pc_frame_poly_at(depth, kind, verts, flags, vs_effect_ot(), &cursor);
    vs_effect_set_cursor(cursor);
    return item;
}

/* A patch of projected control points as one item (pc_patch, draw_items.h): the renderer makes its quads, each placed at the slot it had. `vertices`
 * are the control points the patch was projected from, in the space `view` takes to the camera, and `owner` the effect (its state): the renderer
 * draws the quads in the world from them, so a free camera and the display's in-between frames move them. */
static inline int vs_effect_patch_source(const pc_patch* patch, const void* vertices, const void* view, const void* owner,
    const void* source)
{
    pc_patch full = *patch;
    full.vertices = vertices, full.view = view, full.owner = owner, full.source = source;
    unsigned* cursor = vs_effect_cursor();
    int made = pc_prim_patch(&full, vs_effect_ot(), &cursor);
    vs_effect_set_cursor(cursor);
    return made;
}

/* Each patch emission site has a lifetime-stable identity even when
 * its projected control points are on the stack. */
#define vs_effect_patch(patch, vertices, view, owner) \
    __extension__ ({ static const char source; vs_effect_patch_source(patch, vertices, view, owner, &source); })

/* A patch that is a ring (pc_ring): the points were built from `centre`, the rows' `radius` and `height` and the columns' `angles`, which the renderer
 * keeps as the ring's state, so the display's in-between frames turn the ring along its arc and the radii and heights grow as the game's did. */
static inline int vs_effect_patch_ring_source(const pc_patch* patch, const void* vertices, const void* view, const void* owner,
    const void* source, const VECTOR* centre, const int* radius, const int* height, const int* angles, int cols, int tiled, int rows, const int* twist)
{
    pc_ring ring = { { 0 } };
    pc_patch full = *patch;
    int i;
    ring.centre[0] = centre->vx, ring.centre[1] = centre->vy, ring.centre[2] = centre->vz;
    for (i = 0; i < 5; ++i)
        ring.radius[i] = i < rows ? radius[i] : 0, ring.height[i] = i < rows ? height[i] : 0, ring.twist[i] = twist ? twist[i] : 0;
    for (i = 0; i < cols && i < 16; ++i)
        ring.angle[i] = tiled ? angles[0] + (i & 3) * 256 + (i >> 2) * 1024 : angles[i];
    full.ring = &ring;
    return vs_effect_patch_source(&full, vertices, view, owner, source);
}
/* ... with a column angle each (the open ring: nine columns, the jitter's), or the tiled ring's sixteen from one base angle (four columns a quarter turn
 * apart, each four a column of the same ring turned a quarter: column c + 4k is at the base + 256 c + 1024 k). */
#define vs_effect_patch_ring(patch, vertices, view, owner, centre, radius, height, angles, cols) \
    __extension__ ({ static const char source; vs_effect_patch_ring_source(patch, vertices, view, owner, &source, centre, radius, height, angles, cols, 0, 3, 0); })
#define vs_effect_patch_tiled(patch, vertices, view, owner, centre, radius, height, baseAngle) \
    __extension__ ({ static const char source; int base = (baseAngle); vs_effect_patch_ring_source(patch, vertices, view, owner, &source, centre, radius, height, &base, 16, 1, 3, 0); })
/* ... or the rotating surface's: five rows of the tiled ring's sixteen columns, each row turned by its own `twist` (the row's base angle) and with its own radius and height. */
#define vs_effect_patch_twisted(patch, vertices, view, owner, centre, radius, height, twist) \
    __extension__ ({ static const char source; int base = 0; vs_effect_patch_ring_source(patch, vertices, view, owner, &source, centre, radius, height, &base, 16, 1, 5, twist); })

/* A patch that is a wave grid (pc_grid, grids.h): the renderer keeps the grid's columns, rows, amplitudes and phases as its state, so the display's
 * in-between frames move the waves along their phases instead of flattening them between two frames' points. */
#define vs_effect_patch_grid(patch, vertices, view, owner, waves) \
    __extension__ ({ static const char source; pc_patch full = *(patch); full.grid = (waves); vs_effect_patch_source(&full, vertices, view, owner, &source); })

/* A polygon or line of a batch (pc_prim_stage): filled as vs_effect_item's is; vs_effect_stage_end makes the staged ones one item. */
static inline pc_item* vs_effect_stage(int kind, int verts, int flags, int depth)
{
    return pc_prim_stage(kind, verts, flags, depth);
}
static inline void vs_effect_stage_end(void)
{
    unsigned* cursor = vs_effect_cursor();
    pc_prim_commit(vs_effect_ot(), &cursor);
    vs_effect_set_cursor(cursor);
}
/* The same for a batch drawn in the world: its cells' corners were given by vs_effect_corner, `owner` is the effect (its state). */
static inline void vs_effect_stage_end_world(const void* owner)
{
    unsigned* cursor = vs_effect_cursor();
    pc_prim_commit_owned(owner, vs_effect_ot(), &cursor);
    vs_effect_set_cursor(cursor);
}
/* A staged cell's corner `corner` in the world: where the game's camera draws the screen position (sx, sy) at the depth of `point` (a short vector of
 * the space `view` takes to the camera). */
static inline void vs_effect_corner(pc_item* item, int corner, const void* view, const void* point, int sx, int sy)
{
    pc_prim_stage_corner(item, corner, view, (const short*)point, sx, sy);
}

/* A corner from the GTE's packed screen position (x in the low half, y in the high). */
static inline void vs_effect_xy(pc_item* item, int corner, int sxy)
{
    item->x[corner] = (short)sxy;
    item->y[corner] = (short)(sxy >> 16);
}

/* A corner's texel from a u, v byte pair (u in the low byte). */
static inline void vs_effect_uv(pc_item* item, int corner, int uv)
{
    item->u[corner] = (unsigned char)uv;
    item->v[corner] = (unsigned char)(uv >> 8);
}

/* A corner's colour from a colour word (r, g, b in the low three bytes). */
static inline void vs_effect_rgb(pc_item* item, int corner, int word)
{
    item->rgb[corner][0] = (unsigned char)word;
    item->rgb[corner][1] = (unsigned char)(word >> 8);
    item->rgb[corner][2] = (unsigned char)(word >> 16);
}

/* A ribbon segment's quad from a template item: its corners' positions and texels, with the texture page
 * and CLUT. The caller sets the colours. */
static inline void vs_effect_quad(pc_item* item, const pc_item* quad, int mode, int clut)
{
    int i;
    for (i = 0; i < 4; ++i) {
        item->x[i] = quad->x[i];
        item->y[i] = quad->y[i];
        item->u[i] = quad->u[i];
        item->v[i] = quad->v[i];
    }
    item->mode = (unsigned short)mode;
    item->clut = (unsigned short)clut;
}

/* A corner's colour copied from another item's. */
static inline void vs_effect_rgb_of(pc_item* item, int corner, const pc_item* from, int fromCorner)
{
    item->rgb[corner][0] = from->rgb[fromCorner][0];
    item->rgb[corner][1] = from->rgb[fromCorner][1];
    item->rgb[corner][2] = from->rgb[fromCorner][2];
}

/* A ribbon quad as the game drew it: corners 0 and 2 hang from the point `a` (a short vector of the space `view` takes to the camera), 1 and 3 from `b`; each
 * corner is the quad's own screen position, so what the renderer keeps is the pixels from its point: it blends the points between ticks and draws the
 * corners at those pixels, facing whichever camera looks. */
static inline void vs_effect_ribbon(pc_item* item, const pc_item* quad, const void* view, const void* a, const void* b)
{
    int corner;
    for (corner = 0; corner < 4; ++corner)
        pc_prim_stage_ribbon(item, corner, view, (const short*)(corner & 1 ? b : a), quad->x[corner], quad->y[corner]);
}

/* A staged line from the points `a` and `b` (short vectors of the space `view` takes to the camera): its ends were drawn at the packed screen positions
 * `aScreen` and `bScreen`. The renderer draws a quad one pixel wide from the points, the ends the pixels away from them that the game's were (a line's random
 * jitter is such pixels, kept between ticks), facing whichever camera looks. */
static inline void vs_effect_line(pc_item* item, const void* view, const void* a, int aScreen, const void* b, int bScreen)
{
    pc_prim_stage_ribbon(item, 0, view, (const short*)a, (short)aScreen, (short)(aScreen >> 16));
    pc_prim_stage_ribbon(item, 1, view, (const short*)b, (short)bScreen, (short)(bScreen >> 16));
}

/* A corner of a template item takes another's position and texel (a ribbon moves on by one segment). */
static inline void vs_effect_advance(pc_item* quad, int to, int from)
{
    quad->x[to] = quad->x[from];
    quad->y[to] = quad->y[from];
    quad->u[to] = quad->u[from];
    quad->v[to] = quad->v[from];
}

/* A line's end moves one pixel toward its start along the longer axis (the step the packet code gave every
 * segment: a line is drawn to its last pixel). */
static inline void vs_effect_shorten_line(pc_item* line)
{
    int sx = -1, sy = -1, dx = line->x[1] - line->x[0], dy = line->y[1] - line->y[0];
    if (dx == 0 && dy == 0)
        return;
    if (dx < 0)
        dx = -dx, sx = 1;
    if (dy < 0)
        dy = -dy, sy = 1;
    if (dy < dx) {
        line->x[1] += sx;
        if (dx < dy * 2)
            line->y[1] += sy;
    } else {
        line->y[1] += sy;
        if (dy < dx * 2)
            line->x[1] += sx;
    }
}
#endif
