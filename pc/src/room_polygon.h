/* The room's polygons decoded once (scene_capture.c); plain C types: game units (room_geometry.c) read them too. */
#ifndef ROOD_ROOM_POLYGON_H
#define ROOD_ROOM_POLYGON_H
#ifdef __cplusplus
extern "C" {
#endif
/* A polygon's texture: which image and palette it samples, one value that readers copy whole, compare and hand on. The image is
 * the handle actors' textures have (images.h pc_image) once the room's textures are images (A7); today it is the page of the PS1's
 * texture space they are loaded into, without the blend mode, which is the polygon's own (room_polygon.blend). Only the room's
 * decode (scene_capture.c) makes one. A reader that needs its parts asks the functions below: room_texture_page_word for the words the
 * renderer and the shaders still take (the page word with the blend mode put back; a texel read asks it with mode 0, as what is
 * sampled does not depend on it), room_texture_palette for the palette word. */
typedef struct {
    unsigned id; /* the page's place and texel size (its word's bits 0-4, 7 and 8) << 16 | the palette's word */
} room_texture;
/* (The disc's rooms set no other bit of a page word than these and the blend mode: 483426 polygons in 512 rooms.) */
enum { ROOM_TEXTURE_PAGE_BITS = 0x19f };
static inline room_texture room_texture_make(unsigned page_word, unsigned palette)
{
    room_texture t = { (page_word & ROOM_TEXTURE_PAGE_BITS) << 16 | (palette & 0xffff) };
    return t;
}
/* The blend mode a page word names (0 to 3: half, add, subtract, quarter). */
static inline unsigned room_texture_blend_of(unsigned page_word) { return (page_word >> 5) & 3; }
static inline unsigned room_texture_page_word(room_texture t, unsigned blend) { return t.id >> 16 | (blend & 3) << 5; }
static inline unsigned room_texture_palette(room_texture t) { return t.id & 0xffff; }
static inline int room_texture_same(room_texture a, room_texture b) { return a.id == b.id; }
/* The image the polygon's key cells are read by (image_cells.h; A7, pc/docs/plans/2026-12-29-actors-by-image-handle.md "S3 as built"):
 * a fixed block of ids after the actors' 1..128, one for each page the rooms draw (the disc's 512 rooms: page words 17, 19, 20, 21
 * and 22, all 4-bit), the same all game, their texels changing with the zone. A room image is the whole page at 4 bits, so its UVs are
 * its own (no place). 0: none (another page or depth), its keys read from the space at the page. */
enum { ROOM_IMAGE_FIRST = 129, ROOM_IMAGES = 5 };
static inline unsigned room_image_page(unsigned k) { return k < 2 ? 17 + 2 * k : 18 + k; } /* (image ROOM_IMAGE_FIRST + k's page word) */
static inline unsigned room_texture_image(room_texture t)
{
    unsigned page = (t.id >> 16) & ROOM_TEXTURE_PAGE_BITS;
    for (unsigned k = 0; k < ROOM_IMAGES; k++)
        if (page == room_image_page(k))
            return ROOM_IMAGE_FIRST + k;
    return 0;
}
/* A number that names the texture, for maps and sets keyed by it (equal numbers: the same image and palette). */
static inline unsigned room_texture_key(room_texture t) { return t.id; }
static inline int room_texture_none(room_texture t) { return !t.id; } /* (no page or palette: the studio's untextured stage) */
/* N5a pass 3: every reader of a room block's polygons reads these, never the packed words:
 * a geometry block's triangles then quads, each vertex group-local as the GTE takes it (16 bits). */
typedef struct {
    short v[4][3];
    unsigned char rgb[4][3]; /* the vertex colours as the data has them (red, green, blue) */
    unsigned char uv[4][2];
    room_texture texture;
    unsigned char blend; /* the blend mode of its semi-transparent pixels (0 to 3: half, add, subtract, quarter) */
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
