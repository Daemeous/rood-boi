/* The room's polygons decoded once (scene_capture.c); plain C types: game units (room_geometry.c) read them too. */
#ifndef ROOD_ROOM_POLYGON_H
#define ROOD_ROOM_POLYGON_H
#ifdef __cplusplus
extern "C" {
#endif
/* A polygon's texture: which image and palette it samples, one value that readers copy whole and hand on (A7 makes it an image
 * handle). Today the image is a page of the PS1's texture space and the palette a place in it: only the room's decode
 * (scene_capture.c) makes one, and only what turns it into the renderer's own words (room_native.c's render_polygon,
 * scene_capture.c's scene_triangle) and room_flames' texel reads take it apart, through the functions below. */
typedef struct {
    unsigned id; /* the page's word << 16 | the palette's word */
} room_texture;
static inline room_texture room_texture_make(unsigned page, unsigned palette)
{
    room_texture t = { (page & 0xffff) << 16 | (palette & 0xffff) };
    return t;
}
static inline unsigned room_texture_page(room_texture t) { return t.id >> 16; }
static inline unsigned room_texture_palette(room_texture t) { return t.id & 0xffff; }
static inline int room_texture_same(room_texture a, room_texture b) { return a.id == b.id; }
static inline int room_texture_none(room_texture t) { return !t.id; } /* (no page or palette: the studio's untextured stage) */
/* N5a pass 3: every reader of a room block's polygons reads these, never the packed words:
 * a geometry block's triangles then quads, each vertex group-local as the GTE takes it (16 bits). */
typedef struct {
    short v[4][3];
    unsigned char rgb[4][3]; /* the vertex colours as the data has them (red, green, blue) */
    unsigned char uv[4][2];
    room_texture texture;
    unsigned char code; /* the data's code byte: bit 0 double-sided, bit 1 semi-transparent, bit 2 textured */
    unsigned char quad;
    unsigned offset; /* the polygon's byte offset in the block (scene_triangle.polygon) */
} room_polygon;
/* The polygons of the geometry block at byte `offset` of the room block `data` (a count, then 64-byte group records; any block
 * vs_render_drawRoomGeometry draws), the group's vertex shift `shift` (0 or 3): *tris triangles, then *quads quads. Decoded
 * the first time any of its groups is asked for, kept until the block changes (the group records' geometry offsets) or
 * pc_room_polygons_forget; NULL when the block has no such geometry. *generation (may be NULL) changes with each decode of
 * the block. */
const room_polygon* pc_room_polygons(const void* data, unsigned offset, unsigned shift, unsigned* tris, unsigned* quads,
    unsigned* generation);
/* The block's polygons are decoded again when next asked for (the studio rewrote its stage). */
void pc_room_polygons_forget(const void* data);
#ifdef __cplusplus
}
#endif
#endif
