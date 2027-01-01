/* The images' key cells (the actors' twins, S3, and the rooms' pages, A7; pc/docs/plans/2026-12-29-actors-by-image-handle.md "S3 as built").
 *
 * The draw shaders' per-texel keys (emissive.h: plane 0 the emissive slot, 1 its amount, 2-4 the glow colour, 5-13 the material planes
 * (roughness, specular, metal, the relief's slopes and cavity, the graph's slot, the detail's binding and coverage), 14-17 the studio's
 * tint) are cells of the 1024 x 512 space, read at a texel's place there. An image drawn by its id (an actor's twin) reads its keys by its
 * own coordinates instead: each (image, plane) that has a key gets an area of its own in a second image, and one that has none gets
 * nothing (the shader stops there, no fetch, and reads the plane's "none": 255 for roughness, else 0).
 *
 * The image (R8_UINT, PC_IMAGE_CELL_W wide, grown by doubling its areas' rows, up to the card's limit): rows 0-35, the table, 16 bits by
 * plane and image id - 1 (the low byte in row `plane`, the high byte in row 18 + `plane`): the area + 1, 0 none, PC_IMAGE_CELL_SPACE when
 * the card refused the memory (that plane of that image is read from the space: counted, said once, never dropped). 16 bits and 2048 ids
 * a row so that the rooms' images (A7: one id per polygon, a page at a depth, a block of ids after the actors') take the same table. Then the areas, PC_IMAGE_CELL_AREAS_ACROSS a band, each 1024 x 256 cells (an
 * image's texels << its depth by its rows: the largest twin, images.h PC_IMAGE_HOST_W at 16 bits). A draw with no image (no area yet made,
 * a 1 x 1 stand-in bound) reads every plane from the space.
 *
 * The table is keyed by image id, not by instance. The actors' twins take ids 1..128 (the draw's UBO names the id and its place); a room's
 * polygons name theirs one by one (A7: room_polygon.h room_texture_image, a flat varying), a fixed block 129..133, one for each page the
 * rooms draw, at place zero: a room image is the whole page at 4 bits.
 *
 * Until S6 this is a bridge: the keys are still written at the image's place in the space (the catalogs match uses there), and each area is
 * a copy of its image's rectangle, made when an image is first drawn at a place and brought up to date, row by row where they differ, when
 * a plane's rows there change (copies and bytes counted: render_stats image_cells). S6 deletes the copying: the writers key by image. An
 * unplaced image (no place) has empty cells until S6.
 *
 * One rule, in two places that must agree: plane_cell (emissive.glsl) for the shaders and rule_value in image_cells.c for the CPU (the
 * checks). The rays read no key plane (rt_common.glsl surface_texel reads the texel only). */
#ifndef ROOD_IMAGE_CELLS_H
#define ROOD_IMAGE_CELLS_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define PC_IMAGE_CELL_PLANES 18
#define PC_IMAGE_CELL_IDS 133 /* the actors' twins 1..128 (tex_layout.glsl VK_TEX_IMAGE_IDS), then the rooms' pages 129..133 (room_polygon.h ROOM_IMAGE_FIRST) */
#define PC_IMAGE_CELL_W 2048 /* (not the space's 4096: a shader tells the real image from the stand-in by it) */
#define PC_IMAGE_CELL_AREA_W 1024
#define PC_IMAGE_CELL_AREA_H 256
#define PC_IMAGE_CELL_AREAS_ACROSS 2
#define PC_IMAGE_CELL_TABLE_H 64
#define PC_IMAGE_CELL_MAX_H 16384
#define PC_IMAGE_CELL_AREAS ((PC_IMAGE_CELL_MAX_H - PC_IMAGE_CELL_TABLE_H) / PC_IMAGE_CELL_AREA_H * PC_IMAGE_CELL_AREAS_ACROSS)
#define PC_IMAGE_CELL_SPACE 0xffff
enum { PC_IMAGE_CELL_NONE, PC_IMAGE_CELL_AREA, PC_IMAGE_CELL_FROM_SPACE };
/* The CPU's planes (emissive.h) and the rows each changed in since the last sync: the map's rows (planes 0-4: [row0, row1) of the map),
 * the material and tint planes' rows ([row0, row1) of their 512). `colours`: the map holds the glow colour planes. */
typedef struct {
    const uint8_t *map, *material, *tint;
    int colours;
    int map_row0, map_row1, material_row0, material_row1, tint_row0, tint_row1;
} pc_image_cells_planes;
/* Once per game frame, after the planes' own uploads (gpu_hw.c emissive_sync). */
void pc_image_cells_sync(const pc_image_cells_planes* planes);
/* Image `id` drawn this frame from page word `page` at `place` (u, v, w, h in the page's texels; page 0xffff: no place): a new place makes
 * its areas at once (uploaded before the draw). */
void pc_image_cells_draw(unsigned id, unsigned page, const int16_t place[4]);
void pc_image_cells_upload(void);
/* Plane `plane`'s first row in the map image (emissive.h) and its "none". */
int pc_image_cells_plane_row(int plane);
unsigned pc_image_cells_none(int plane);
/* Where image `id`'s plane is read: PC_IMAGE_CELL_NONE, _AREA (its origin in x, y) or _FROM_SPACE. */
int pc_image_cells_area(unsigned id, int plane, int* x, int* y);
/* RPC render_stats image_cells: the areas in use (`room_areas`: the rooms' images' of them) and at most, the image's rows, the rows copied and their bytes, the card's refusals, and the
 * two rules checked: cells where the CPU's rule differs from the space (`differ`), cells of the image the shaders read that differ
 * from the CPU's copy (`gpu_differ`). Both 0 in every test. */
void pc_image_cells_stats(int* areas, int* room_areas, int* areas_most, int* height, unsigned long long* copied, unsigned long long* copied_bytes,
    unsigned long long* refusals, unsigned long long* differ, unsigned long long* gpu_differ);
#ifdef __cplusplus
}
#endif
#endif
