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

/* The staged geometry of a batch (draw_items.h pc_prim_stage_polygon, pc_prim_stage_ribbon): the points in the world and what the game makes of them;
 * vs_effect_stage_end_world makes the staged cells one item, `owner` the effect (its state, the key of the batch's shape the frame before). */
static inline void vs_effect_stage_end_world(const void* owner)
{
    unsigned* cursor = vs_effect_cursor();
    pc_prim_commit_owned(owner, vs_effect_ot(), &cursor);
    vs_effect_set_cursor(cursor);
}
/* A polygon of the batch from its corners' points (short vectors of the space `view` takes to the camera): the renderer makes it in the world. */
static inline void vs_effect_polygon(const void* view, const SVECTOR* const* corner, int verts, const unsigned char (*uv)[2], const int* rgb, int flags, int mode, int clut,
    int depth)
{
    pc_prim_stage_polygon(view, (const short* const*)corner, verts, uv, rgb, flags, mode, clut, depth);
}
/* A ribbon of the batch (pc_ribbon): its samples' points, widths, colours and texels and each segment's slot; the renderer makes its quads. */
static inline void vs_effect_ribbon(const pc_ribbon* ribbon)
{
    pc_prim_stage_ribbon(ribbon);
}
/* A segment's slot from the mean of its two samples' depths, as the particle renderers place them: PC_RIBBON_HIDDEN outside (near clip, 0x800), else
 * moved by the effect's depth mode (0 as is, 1 the far slot, 2 to 4 fixed near slots, 5 sixteen nearer when that is still past the near clip). */
static inline int vs_effect_segment_depth(int depth, int mode, int nearClip)
{
    if (!(depth < 0x800 && nearClip < depth))
        return PC_RIBBON_HIDDEN;
    switch (mode) {
    case 1:
        return 0x7FE;
    case 2:
        return -15;
    case 3:
        return -13;
    case 4:
        return -11;
    case 5:
        return nearClip < depth - 16 ? depth - 16 : depth;
    }
    return depth;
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

#endif
