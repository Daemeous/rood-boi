/* The texture and palette provider (T5-7, pc/docs/plans/2026-11-17-vram.md "interface sketch"): textures as handles with versions, and the PS1
 * adapter that makes them from the words a primitive carries (tpage, clut, uv box, window) over a VRAM image. The renderer and the content systems
 * (materials, emissive, UI text) ask here for what a draw samples and for its content; none decodes VRAM by hand (vram_texels.h is this module's
 * internals). Another game implements the same handles: Kagero over native textures (versions never move), a PS2 port over GS memory.
 *
 * A VRAM image comes with its versions (pc_tex_versions): one counter per 64 x 16 halfword cell, bumped by every write that covers the cell (upload, fill,
 * copy, read-back, whole-image resync). A page's or palette's version is the highest of the cells it lies in, so a CLUT commit beside a page does not move
 * the page. The image and its versions are kept together by whoever owns the image (the renderer's copy, a published copy for the game thread). */
#ifndef PC_TEX_PROVIDER_H
#define PC_TEX_PROVIDER_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define PC_TEX_CELLS_X 16 /* 1024 / 64 */
#define PC_TEX_CELLS_Y 32 /* 512 / 16 */
/* What last wrote a cell (statistics: why a band or palette had to be read from the image). */
enum { PC_TEX_BY_OTHER, PC_TEX_BY_UNFED, PC_TEX_BY_COPY, PC_TEX_BY_RESYNC, PC_TEX_BY_FED, PC_TEX_BY_COUNT };
typedef struct {
    uint32_t cell[PC_TEX_CELLS_Y][PC_TEX_CELLS_X];
    uint32_t epoch; /* the last version handed out: a write's version is epoch + 1 */
    uint8_t cause[PC_TEX_CELLS_Y][PC_TEX_CELLS_X]; /* PC_TEX_BY_*: what wrote the cell at its version */
} pc_tex_versions;

typedef struct {
    uint32_t id;      /* opaque and stable while the resource exists; 0 is none */
    uint32_t version; /* bumped when the contents change */
} pc_tex_handle;
typedef enum { PC_TEX_INDEXED4, PC_TEX_INDEXED8, PC_TEX_DIRECT16 } pc_tex_mode;
typedef struct {
    pc_tex_handle page;
    pc_tex_handle palette; /* none (id 0) for DIRECT16 */
    pc_tex_mode mode;
    int box[4];        /* u0, v0, u1, v1, inclusive, in the page */
    uint32_t box_version; /* the version of the part of the page the box covers: what a cache of the box's content is keyed on (the page's own
                             version moves with every write anywhere in the page, a CLUT row that lies under it included) */
    unsigned window;   /* the texture window word (GP0 E2: mask and offset), 0 for none */
} pc_tex_sampling;
/* A VRAM image with its versions (neither is owned here). */
typedef struct {
    const uint16_t* image; /* 1024 x 512 halfwords */
    const pc_tex_versions* versions;
} pc_tex_view;

/* Writes: the rectangle (x, y, w, h), wrapping at the edges as the hardware does, changed; or all of it. */
void pc_tex_written(pc_tex_versions* versions, int x, int y, int w, int h);
void pc_tex_written_as(pc_tex_versions* versions, int x, int y, int w, int h, int cause); /* (PC_TEX_BY_*, for the statistics) */
/* A write whose pixels the caller has (an upload, a fill, a read-back of the target): as pc_tex_written, and the layers and palettes the CPU side has decoded from the rectangle are made
 * from `pixels` (the rectangle's rows in order, w per row) in place of being read from the image again; call before writing them into the image. A rectangle
 * that wraps, or no pixels, is a plain write. */
void pc_tex_uploaded(pc_tex_versions* versions, int x, int y, int w, int h, const uint16_t* pixels);
/* The halfwords of a rectangle, wrapping at the edges, rows in order, read from the 16-bit layers (mask bit included): the inverse of pc_tex_uploaded. */
void pc_tex_read(pc_tex_view view, int x, int y, int w, int h, uint16_t* out);
/* The store back to an all-zero image's state (every version moves on), and an image given to it as its non-zero 64 x 16 cells, each fed as an upload. */
void pc_tex_reset(pc_tex_versions* versions);
void pc_tex_feed_cells(pc_tex_versions* versions, const uint16_t* image);
/* As pc_tex_feed_cells for an eager store whose layers equal `current`: only the 64 x 16 cells that differ from it are fed (the layers come out the same), nothing else is touched; returns the cells fed. */
int pc_tex_feed_cells_over(pc_tex_versions* versions, const uint16_t* image, const uint16_t* current);
/* ROOD_TEX_CHECK: after the pixels are in the image, whether what the last pc_tex_uploaded made equals what the image decodes to (differences counted). */
long pc_tex_feed_verify(pc_tex_view view);
/* ROOD_TEX_CHECK, at exit: every band and palette the store keeps as current equals what the image decodes to (count of those that differ). */
long pc_tex_resident_verify(pc_tex_view view);
void pc_tex_resident_size(pc_tex_view view, int* layers, int* palettes); /* what the store holds (a layer is 128 KB) */
/* Makes the store of this versions block the renderer's resident one: every write reaches it with its pixels (pc_tex_uploaded), so its layers are filled by the writes
 * and its palettes read from the 16-bit layers, and nothing is decoded from the image. Call once, with the image as it is (an all-zero image costs nothing). */
void pc_tex_eager(pc_tex_versions* versions, const uint16_t* image);
typedef struct {
    unsigned long long bands_decoded; /* 16-row bands of a layer read from an image */
    unsigned long long bands_first;   /* of them, bands never read before (the rest: written by something other than a fed write since) */
    unsigned long long palettes_first; /* of the palettes read, the ones never read before */
    unsigned long long bands_fed;     /* bands made from an upload's pixels */
    unsigned long long palettes_read; /* palettes read from an image row */
    unsigned long long palettes_fed;  /* palettes made from an upload's pixels */
    unsigned long long palettes_from_layers; /* palettes of the eager store made from its 16-bit layers (no image read) */
    unsigned long long bands_by[PC_TEX_BY_COUNT];    /* the bands read again (not the first read), by what last wrote them */
    unsigned long long palettes_by[PC_TEX_BY_COUNT]; /* likewise the palettes */
    unsigned long long verified, verify_bad;
} pc_tex_stats;
void pc_tex_stats_get(pc_tex_stats* out);        /* the renderer's resident (eager) store */
void pc_tex_stats_get_others(pc_tex_stats* out); /* every other view */
void pc_tex_written_all(pc_tex_versions* versions);

pc_tex_handle pc_tex_page_handle(const pc_tex_versions* versions, unsigned tpage);
pc_tex_handle pc_tex_palette_handle(const pc_tex_versions* versions, unsigned tpage, unsigned clut);
/* What one draw samples, from the words its primitive carries. */
pc_tex_sampling pc_tex_describe(const pc_tex_versions* versions, unsigned tpage, unsigned clut, unsigned window, const int uv_box[4]);
/* The VRAM a sampling reaches, as inclusive rectangles {x0, y0, x1, y1}: [0] the texels under its box (x in halfwords, not wrapped: x1 may pass 1023), [1] the
 * palette's row (16 or 256 entries; only for the 4- and 8-bit modes). Returns how many (1 or 2). A draw that goes through a texture window, or whose box wraps
 * the page, reaches its whole page: its caller describes it with the whole-page box. */
int pc_tex_reach(const pc_tex_sampling* sampling, int rects[2][4]);
/* Whether the handle still names the resource's current contents. */
int pc_tex_current(const pc_tex_versions* versions, pc_tex_handle handle);
/* Whether the texels under the sampling's box are as they were when it was described. */
int pc_tex_box_current(const pc_tex_versions* versions, const pc_tex_sampling* sampling);

/* Content, for the systems that recognise and light an image. The page's raw texels of the box, row by row (CLUT indices for 4- and 8-bit pages, colours for
 * 16-bit), and the palette's entries (16 or 256 colours; none for DIRECT16). Return the count written (at most `max`). */
size_t pc_tex_box_indices(pc_tex_view view, const pc_tex_sampling* sampling, uint16_t* out, size_t max);
size_t pc_tex_palette_colours(pc_tex_view view, const pc_tex_sampling* sampling, uint16_t* out, size_t max);
/* The colour of texel (u, v) of the sampling's page (through its palette), as the hardware reads it. */
unsigned pc_tex_texel(pc_tex_view view, const pc_tex_sampling* sampling, int u, int v);

/* The texture resources on the CPU side: what a reader that recognises, lays out or hashes an image reads, so that it never indexes a VRAM image itself.
 * pc_tex_layer: the decoded texels of the page `tpage` names (256 x 256 halfwords, row stride 256: CLUT indices for 4- and 8-bit pages, colours for
 * 16-bit ones), current as of the view's versions. A layer is kept per view (each versions block has its own set) and only the 16-row bands whose cells
 * were written since are decoded again, so a page that is not rewritten costs a version check; GPU layers are filled from the same decode (gpu_hw.c
 * tex_fill_page). The pointer holds until the next call for the same page on the same view; a view without versions decodes into a short ring of
 * scratch layers instead (never kept). pc_tex_clut: the CLUT's 16 (or, `wide`, 256) colours, copied into `out`. This file is the only place that reads
 * the image for a reader: the day the renderer owns the layers and palettes as resources, the decode below is what changes. */
const uint16_t* pc_tex_layer(pc_tex_view view, unsigned tpage);
void pc_tex_clut(pc_tex_view view, unsigned clut, int wide, uint16_t* out);
/* The colour of texel (u, v) (wrapped to the page) of the page `tpage` names through CLUT `clut`: what the hardware reads, for a reader that needs one. */
unsigned pc_tex_colour_at(pc_tex_view view, unsigned tpage, unsigned clut, int u, int v);
/* The page word of a 4-bit page at (x, y) (halfwords; y 0 or 256). */
static inline unsigned pc_tex_tpage4(int x, int y) { return (unsigned)(x >> 6 & 15) | (unsigned)(y >> 8 & 1) << 4; }
#ifdef __cplusplus
}
#endif
#endif
