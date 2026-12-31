/* The PS1 adapter of the texture and palette provider (tex_provider.h). */
#include "tex_provider.h"
#include "tex_window.h"
#include "vram_texels.h"
#include "images.h"
#include <stdlib.h>
#include <string.h>

/* A texture window that is not a box (tex_window.h): counted, logged once, and fatal in a test run (ROOD_TEST=1, set by
 * pc/tools/rood_rpc.py for every game it launches) so no gate passes with one; a player's game draws on through the nearest box. */
unsigned long long pc_tex_window_not_box;
void pc_tex_window_alarm(const char* what, unsigned value)
{
    static int test = -1;
    if (test < 0) {
        const char* env = getenv("ROOD_TEST");
        test = env && *env == '1';
    }
    if (!pc_tex_window_not_box++ || test)
        fprintf(stderr, "[tex] a texture window that is not a box (%s %x): drawn through the largest box inside it, not exactly\n", what, value);
    if (test)
        abort();
}

enum { PAGE_ID = 0x100000, PALETTE_ID = 0x200000, IMAGE_ID = 0x300000 };
static unsigned tpage_of(const pc_tex_sampling* s);
static const uint16_t* palette_ptr(pc_tex_view view, unsigned clut, int wide, uint16_t* scratch);

static inline uint32_t* cell_at(pc_tex_versions* t, int cx, int cy) { return &t->cell[cy & (PC_TEX_CELLS_Y - 1)][cx & (PC_TEX_CELLS_X - 1)]; }
/* Whether the page columns [tx, tx + pw) (halfwords, wrapping at 1024) hold any column of [x, x + w). */
static int columns_meet(int tx, int pw, int x, int w)
{
    int lo = (x - tx) & 1023;
    return lo < pw || lo + w > 1024;
}
/* The palette object (tex_provider.h) a palette of `count` colours at (x, y) is, or -1: one outside the palette rows, or one that wraps their right edge. */
static int palette_object(int x, int y, int count)
{
    int slot = (y & 511) - PC_TEX_PALETTE_Y;
    return slot >= 0 && slot < PC_TEX_PALETTE_OBJECTS && x >= PC_TEX_PALETTE_X && x + count <= 1024 ? slot : -1;
}
/* The palette objects a rectangle (wrapping at the edges) meets, a bit each. */
static uint32_t objects_met(int x, int y, int w, int h)
{
    uint32_t met = 0;
    if (w <= 0 || h <= 0 || !columns_meet(PC_TEX_PALETTE_X, 1024 - PC_TEX_PALETTE_X, x, w))
        return 0;
    for (int o = 0; o < PC_TEX_PALETTE_OBJECTS; o++)
        if (h >= 512 || ((PC_TEX_PALETTE_Y + o - y) & 511) < h)
            met |= 1u << o;
    return met;
}
static uint32_t area_version(const pc_tex_versions* t, int x, int y, int w, int h);
/* A palette's version: its object's, else the highest of its cells'. */
static uint32_t palette_version(const pc_tex_versions* t, int x, int y, int count)
{
    int o = palette_object(x, y, count);
    return o >= 0 ? t->palette[o] : area_version(t, x, y, count, 1);
}
/* The cells' part of a write: its version. */
static uint32_t cells_written(pc_tex_versions* t, int x, int y, int w, int h, int cause)
{
    uint32_t version = ++t->epoch;
    int x0 = (x & 1023) >> 6, y0 = (y & 511) >> 4;
    int x1 = ((x + w - 1) & 1023) >> 6, y1 = ((y + h - 1) & 511) >> 4;
    int nx = w >= 1024 ? PC_TEX_CELLS_X : ((x1 - x0) & (PC_TEX_CELLS_X - 1)) + 1; /* (a rectangle that wraps covers the cells across the edge) */
    int ny = h >= 512 ? PC_TEX_CELLS_Y : ((y1 - y0) & (PC_TEX_CELLS_Y - 1)) + 1;
    for (int j = 0; j < ny; j++)
        for (int i = 0; i < nx; i++)
            *cell_at(t, x0 + i, y0 + j) = version, t->cause[(y0 + j) & (PC_TEX_CELLS_Y - 1)][(x0 + i) & (PC_TEX_CELLS_X - 1)] = (uint8_t)cause;
    return version;
}
/* A write whose words are not looked at: every palette object it meets moves with its cells. */
void pc_tex_written_as(pc_tex_versions* t, int x, int y, int w, int h, int cause)
{
    if (w <= 0 || h <= 0)
        return;
    uint32_t version = cells_written(t, x, y, w, h, cause), met = objects_met(x, y, w, h);
    for (int o = 0; o < PC_TEX_PALETTE_OBJECTS; o++)
        if (met >> o & 1)
            t->palette[o] = version;
}
void pc_tex_written(pc_tex_versions* t, int x, int y, int w, int h) { pc_tex_written_as(t, x, y, w, h, PC_TEX_BY_OTHER); }
void pc_tex_written_all(pc_tex_versions* t)
{
    uint32_t version = ++t->epoch;
    for (int j = 0; j < PC_TEX_CELLS_Y; j++)
        for (int i = 0; i < PC_TEX_CELLS_X; i++)
            t->cell[j][i] = version, t->cause[j][i] = PC_TEX_BY_RESYNC;
    for (int o = 0; o < PC_TEX_PALETTE_OBJECTS; o++)
        t->palette[o] = version;
}

/* The highest version of the cells an area covers. */
/* (the answer for an area is kept per thread while no write has moved the versions' epoch: the draws of a frame ask for the same few pages, palettes and boxes over and over) */
typedef struct {
    const pc_tex_versions* t;
    uint32_t epoch, version;
    int16_t x, y, w, h;
} area_memo;
static uint32_t area_version(const pc_tex_versions* t, int x, int y, int w, int h)
{
    static _Thread_local area_memo memo[512];
    uint32_t hash = ((uint32_t)(x & 1023) * 31u + (uint32_t)(y & 511)) * 31u + (uint32_t)w * 7u + (uint32_t)h * 131u + (uint32_t)(uintptr_t)t / 64u;
    area_memo* m = &memo[hash & 511];
    if (m->t == t && m->epoch == t->epoch && m->x == x && m->y == y && m->w == w && m->h == h)
        return m->version;
    uint32_t top = 0;
    int x0 = (x & 1023) >> 6, y0 = (y & 511) >> 4;
    int x1 = ((x + w - 1) & 1023) >> 6, y1 = ((y + h - 1) & 511) >> 4;
    int nx = ((x1 - x0) & (PC_TEX_CELLS_X - 1)) + 1, ny = ((y1 - y0) & (PC_TEX_CELLS_Y - 1)) + 1;
    for (int j = 0; j < ny; j++)
        for (int i = 0; i < nx; i++) {
            uint32_t v = t->cell[(y0 + j) & (PC_TEX_CELLS_Y - 1)][(x0 + i) & (PC_TEX_CELLS_X - 1)];
            top = v > top ? v : top;
        }
    *m = (area_memo) { t, t->epoch, top, (int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h };
    return top;
}
/* What wrote the newest cell of an area. */
static int area_cause(const pc_tex_versions* t, int x, int y, int w, int h)
{
    uint32_t top = 0;
    int cause = PC_TEX_BY_OTHER;
    int x0 = (x & 1023) >> 6, y0 = (y & 511) >> 4;
    int x1 = ((x + w - 1) & 1023) >> 6, y1 = ((y + h - 1) & 511) >> 4;
    int nx = ((x1 - x0) & (PC_TEX_CELLS_X - 1)) + 1, ny = ((y1 - y0) & (PC_TEX_CELLS_Y - 1)) + 1;
    for (int j = 0; j < ny; j++)
        for (int i = 0; i < nx; i++) {
            int cy = (y0 + j) & (PC_TEX_CELLS_Y - 1), cx = (x0 + i) & (PC_TEX_CELLS_X - 1);
            if (t->cell[cy][cx] > top)
                top = t->cell[cy][cx], cause = t->cause[cy][cx];
        }
    return cause;
}
static pc_tex_mode mode_of(unsigned tpage)
{
    int depth = pc_tex_depth(tpage);
    return depth == 0 ? PC_TEX_INDEXED4 : depth == 1 ? PC_TEX_INDEXED8 : PC_TEX_DIRECT16;
}
/* The page's extent in halfwords: 64, 128 or 256 wide, 256 high. */
static int page_width(pc_tex_mode mode) { return mode == PC_TEX_INDEXED4 ? 64 : mode == PC_TEX_INDEXED8 ? 128 : 256; }
static int palette_width(pc_tex_mode mode) { return mode == PC_TEX_INDEXED4 ? 16 : 256; }

pc_tex_handle pc_tex_page_handle(const pc_tex_versions* t, unsigned tpage)
{
    pc_tex_mode mode = mode_of(tpage);
    pc_tex_handle h = { PAGE_ID | (uint32_t)mode << 8 | (tpage & 0x1f), 0 }; /* x (4 bits) and y (1 bit) of the page, and its mode */
    h.version = area_version(t, pc_tex_page_x(tpage), pc_tex_page_y(tpage), page_width(mode), 256);
    return h;
}
pc_tex_handle pc_tex_palette_handle(const pc_tex_versions* t, unsigned tpage, unsigned clut)
{
    pc_tex_mode mode = mode_of(tpage);
    pc_tex_handle none = { 0, 0 };
    if (mode == PC_TEX_DIRECT16)
        return none;
    pc_tex_handle h = { PALETTE_ID | (uint32_t)(mode == PC_TEX_INDEXED8) << 16 | (clut & 0x7fff), 0 };
    h.version = palette_version(t, (int)(clut & 63) * 16, (int)(clut >> 6 & 511), palette_width(mode));
    return h;
}
/* The version of the part of the page a box covers (its texels' halfwords: a 4-bit texel is a quarter halfword, an 8-bit one a half). */
static uint32_t box_version(const pc_tex_versions* t, unsigned tpage, pc_tex_mode mode, const int box[4])
{
    int shift = mode == PC_TEX_INDEXED4 ? 2 : mode == PC_TEX_INDEXED8 ? 1 : 0;
    int u0 = box[0] & 255, u1 = box[2] & 255, v0 = box[1] & 255, v1 = box[3] & 255;
    if (u1 < u0 || v1 < v0) /* (a box that wraps the page: the whole page) */
        u0 = v0 = 0, u1 = v1 = 255;
    int x0 = pc_tex_page_x(tpage) + (u0 >> shift), x1 = pc_tex_page_x(tpage) + (u1 >> shift);
    return area_version(t, x0, pc_tex_page_y(tpage) + v0, x1 - x0 + 1, v1 - v0 + 1);
}
pc_tex_sampling pc_tex_describe(const pc_tex_versions* t, unsigned tpage, unsigned clut, const int uv_box[4])
{
    static const pc_tex_versions none; /* (geometry only: versions of 0) */
    if (!t)
        t = &none;
    pc_tex_sampling s;
    s.mode = mode_of(tpage);
    s.page = pc_tex_page_handle(t, tpage);
    s.palette = pc_tex_palette_handle(t, tpage, clut);
    for (int i = 0; i < 4; i++)
        s.box[i] = uv_box[i];
    s.box_version = box_version(t, tpage, s.mode, uv_box);
    return s;
}
int pc_tex_reach(const pc_tex_sampling* s, int rects[2][4])
{
    unsigned tpage = tpage_of(s);
    int shift = s->mode == PC_TEX_INDEXED4 ? 2 : s->mode == PC_TEX_INDEXED8 ? 1 : 0;
    int tx = pc_tex_page_x(tpage), ty = pc_tex_page_y(tpage);
    rects[0][0] = tx + (s->box[0] >> shift), rects[0][1] = ty + s->box[1];
    rects[0][2] = tx + (s->box[2] >> shift), rects[0][3] = ty + s->box[3];
    if (s->mode == PC_TEX_DIRECT16)
        return 1;
    unsigned clut = s->palette.id & 0x7fff;
    rects[1][0] = (int)(clut & 63) * 16, rects[1][1] = (int)(clut >> 6 & 511);
    rects[1][2] = rects[1][0] + palette_width(s->mode) - 1, rects[1][3] = rects[1][1];
    return 2;
}
int pc_tex_box_current(const pc_tex_versions* t, const pc_tex_sampling* s)
{
    return box_version(t, (s->page.id & 0x1f) | (unsigned)s->mode << 7, s->mode, s->box) == s->box_version;
}
/* The area a handle names, from its id. */
static int handle_area(pc_tex_handle h, int* x, int* y, int* w, int* hh)
{
    if ((h.id & 0xf00000) == PAGE_ID) {
        pc_tex_mode mode = (pc_tex_mode)(h.id >> 8 & 3);
        *x = (int)(h.id & 15) * 64, *y = (int)(h.id >> 4 & 1) * 256, *w = page_width(mode), *hh = 256;
        return 1;
    }
    if ((h.id & 0xf00000) == PALETTE_ID) {
        unsigned clut = h.id & 0x7fff;
        *x = (int)(clut & 63) * 16, *y = (int)(clut >> 6 & 511), *w = h.id >> 16 & 1 ? 256 : 16, *hh = 1;
        return 1;
    }
    return 0;
}
int pc_tex_current(const pc_tex_versions* t, pc_tex_handle handle)
{
    int x, y, w, h;
    if ((handle.id & 0xf00000) == IMAGE_ID) /* (a host image: its own version, not a place's) */
        return pc_tex_image_handle(t, handle.id & 0xffff).version == handle.version && handle.version;
    if (!handle_area(handle, &x, &y, &w, &h))
        return 0;
    return (h == 1 ? palette_version(t, x, y, w) : area_version(t, x, y, w, h)) == handle.version;
}

/* A page's raw texel needs the page's tpage word: rebuilt from its id (x, y and mode; the depth bits). */
static unsigned tpage_of(const pc_tex_sampling* s)
{
    return (s->page.id & 0x1f) | (unsigned)s->mode << 7;
}
size_t pc_tex_box_indices(pc_tex_view view, const pc_tex_sampling* s, uint16_t* out, size_t max)
{
    const uint16_t* layer = pc_tex_layer(view, tpage_of(s));
    size_t n = 0;
    for (int v = s->box[1]; v <= s->box[3]; v++)
        for (int u = s->box[0]; u <= s->box[2] && n < max; u++)
            out[n++] = layer[(v & 255) * 256 + (u & 255)];
    return n;
}
size_t pc_tex_palette_colours(pc_tex_view view, const pc_tex_sampling* s, uint16_t* out, size_t max)
{
    if (s->mode == PC_TEX_DIRECT16)
        return 0;
    size_t count = (size_t)palette_width(s->mode), n = count < max ? count : max;
    uint16_t scratch[256];
    memcpy(out, palette_ptr(view, s->palette.id & 0x7fff, s->mode == PC_TEX_INDEXED8, scratch), n * sizeof *out);
    return n;
}
unsigned pc_tex_texel(pc_tex_view view, const pc_tex_sampling* s, int u, int v)
{
    unsigned index = pc_tex_layer(view, tpage_of(s))[(v & 255) * 256 + (u & 255)];
    unsigned clut = s->palette.id & 0x7fff;
    uint16_t scratch[256];
    if (s->mode == PC_TEX_DIRECT16)
        return index;
    return view.versions ? palette_ptr(view, clut, s->mode == PC_TEX_INDEXED8, scratch)[index & 255] : pc_vram_at(view.image, (int)(clut & 63) * 16 + (int)index, (int)(clut >> 6 & 511));
}
unsigned pc_tex_colour_at(pc_tex_view view, unsigned tpage, unsigned clut, int u, int v)
{
    unsigned index = pc_tex_layer(view, tpage)[(v & 255) * 256 + (u & 255)];
    uint16_t scratch[256];
    if (pc_tex_depth(tpage) >= 2)
        return index;
    return view.versions ? palette_ptr(view, clut, pc_tex_depth(tpage) == 1, scratch)[index & 255] : pc_vram_at(view.image, (int)(clut & 63) * 16 + (int)index, (int)(clut >> 6 & 511));
}

/* The CPU-side layers (tex_provider.h). A store holds the decoded layers of one versions block, found by the block's address: the renderer's copy and the
 * game thread's copy are two, each used from one thread only. A layer is decoded band by band (16 rows: a cell row of the versions) when its cells moved. */
#define LAYERS 96
#define SCRATCH 8
typedef struct {
    uint16_t* texels; /* 256 x 256, allocated when first read */
    uint32_t band[16]; /* the version each 16-row band was decoded at, + 1 (0: not decoded) */
    uint32_t epoch;    /* the versions' epoch it was last found current at, + 1: no write anywhere since, so no band to check */
} layer_store;
/* A palette read once (16 or 256 colours of a CLUT row), at the version of its cells + 1; patched from an upload's pixels while it stays current. */
typedef struct palette_store {
    struct palette_store* next; /* the next in the chain of its row */
    uint32_t version;           /* 0: not read */
    uint16_t key;               /* clut word (15 bits) */
    uint8_t wide;
    uint16_t colour[256];
} palette_store;
/* A host image (tex_provider.h): its words, and its layer decoded at the version it was last decoded at (+ 1; 0 not decoded). */
typedef struct {
    uint16_t* words;  /* w x h, allocated at the largest size (PC_TEX_IMAGE_WORDS x PC_TEX_IMAGE_H) when first made */
    uint16_t* texels; /* 256 x 256, allocated when first read */
    uint32_t version, decoded;
    uint16_t w, h;
    uint8_t depth, live;
} image_store;
typedef struct {
    int eager;            /* a store the renderer owns (pc_tex_init_store): every write reaches it with its pixels, so a band no write has touched since `zero_epoch` is as it was at the start */
    uint32_t zero_epoch;  /* eager: the versions' epoch the image was known to be all zero at (cells at or below it have not been written) */
    layer_store layer[LAYERS];
    palette_store** palette; /* by (wide << 15 | clut), 65,536 entries, allocated on the first palette read */
    palette_store* row[512]; /* every palette read, chained by the VRAM row it lies in */
    image_store image[PC_TEX_IMAGES]; /* the host images, by id - 1 */
} store;
#define STORES 4
static const pc_tex_versions* store_key[STORES];
static store stores[STORES];
static store* store_of(const pc_tex_versions* key)
{
    for (int i = 0; i < STORES; i++) {
        const pc_tex_versions* seen = __atomic_load_n(&store_key[i], __ATOMIC_ACQUIRE);
        if (!seen && __atomic_compare_exchange_n(&store_key[i], &seen, key, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            return &stores[i];
        if (seen == key)
            return &stores[i];
    }
    return NULL;
}
static pc_tex_stats stat_eager, stat_other; /* the renderer's resident store; every other view (the game side's copy, the emissive published copy) */
static pc_tex_stats* stat_of(const store* st) { return st && st->eager ? &stat_eager : &stat_other; }
void pc_tex_stats_get(pc_tex_stats* out) { *out = stat_eager; }
void pc_tex_stats_get_others(pc_tex_stats* out) { *out = stat_other; }
/* Rows [v0, v0 + 16) of the page, decoded from the image. */
static void decode_band(pc_tex_stats* stat, const uint16_t* image, int depth, int tx, int ty, int v0, uint16_t* texels)
{
    ++stat->bands_decoded;
    for (int v = v0; v < v0 + 16; v++)
        for (int u = 0; u < 256; u++)
            texels[v * 256 + u] = (uint16_t)pc_tex_index_at(image, depth, tx, ty, u, v);
}
/* One band of a layer, made current: kept as it is when it was made from pixels or has not been written since the start (an eager store), else decoded from the image. */
static void ensure_band(store* st, pc_tex_view view, int layer, int b)
{
    layer_store* l = &st->layer[layer];
    int depth = layer / 32, tx = pc_tex_page_x((unsigned)(layer & 31)), ty = pc_tex_page_y((unsigned)(layer & 31));
    int width = page_width(depth == 0 ? PC_TEX_INDEXED4 : depth == 1 ? PC_TEX_INDEXED8 : PC_TEX_DIRECT16);
    if (!l->texels && !(l->texels = calloc(256 * 256, sizeof(uint16_t))))
        abort();
    uint32_t version = area_version(view.versions, tx, ty + b * 16, width, 16) + 1;
    if (l->band[b] == version)
        return;
    if (st->eager && l->band[b] == 0 && version - 1 <= st->zero_epoch) { /* (never written: zero, as the image was) */
        l->band[b] = version;
        return;
    }
    pc_tex_stats* stat = stat_of(st);
    if (l->band[b])
        ++stat->bands_by[area_cause(view.versions, tx, ty + b * 16, width, 16)];
    stat->bands_first += l->band[b] == 0;
    decode_band(stat, view.image, depth, tx, ty, b * 16, l->texels);
    l->band[b] = version;
}
const uint16_t* pc_tex_layer(pc_tex_view view, unsigned tpage)
{
    int depth = pc_tex_depth(tpage) > 2 ? 2 : pc_tex_depth(tpage), tx = pc_tex_page_x(tpage), ty = pc_tex_page_y(tpage);
    store* st = view.versions ? store_of(view.versions) : NULL;
    if (!st) { /* no versions to key on (or too many views): decoded afresh into a scratch layer */
        static uint16_t* scratch[SCRATCH];
        static unsigned next;
        unsigned n = __atomic_fetch_add(&next, 1, __ATOMIC_RELAXED) % SCRATCH;
        if (!scratch[n] && !(scratch[n] = malloc(256 * 256 * sizeof(uint16_t))))
            abort();
        for (int b = 0; b < 16; b++)
            decode_band(&stat_other, view.image, depth, tx, ty, b * 16, scratch[n]);
        return scratch[n];
    }
    int layer = depth * 32 + (int)(tpage & 0x1f);
    layer_store* l = &st->layer[layer];
    if (l->texels && l->epoch == view.versions->epoch + 1)
        return l->texels;
    for (int b = 0; b < 16; b++)
        ensure_band(st, view, layer, b);
    l->epoch = view.versions->epoch + 1;
    return l->texels;
}
static void clut_from_image(const uint16_t* image, unsigned clut, int wide, uint16_t* out)
{
    const uint16_t* row = pc_vram_clut(image, clut);
    int cx = (int)(clut & 63) * 16;
    for (int i = 0; i < (wide ? 256 : 16); i++)
        out[i] = cx + i < 1024 ? row[i] : (uint16_t)pc_vram_at(image, cx + i, (int)(clut >> 6 & 511)); /* (the row wraps at the edge) */
}
/* A palette's colours from the layers of the 16-bit mode (an eager store: they hold every word of the image, each in its page, whatever wrote it). */
static void clut_from_layers(store* st, pc_tex_view view, unsigned clut, int wide, uint16_t* out)
{
    int cx = (int)(clut & 63) * 16, cy = (int)(clut >> 6 & 511), ready = -1;
    for (int i = 0; i < (wide ? 256 : 16); i++) {
        int x = (cx + i) & 1023;
        int layer = 64 + ((x >> 6) | (cy >> 8) << 4), b = (cy & 255) >> 4;
        if (ready != layer * 16 + b)
            ensure_band(st, view, layer, b), ready = layer * 16 + b;
        out[i] = st->layer[layer].texels[(cy & 255) * 256 + (x & 63)];
    }
}
/* The palette's colours, kept at its cells' version: `scratch` (256 entries) holds them when no store keeps them. */
static const uint16_t* palette_ptr(pc_tex_view view, unsigned clut, int wide, uint16_t* scratch)
{
    store* st = view.versions ? store_of(view.versions) : NULL;
    if (!st) {
        clut_from_image(view.image, clut, wide, scratch);
        return scratch;
    }
    if (!st->palette && !(st->palette = calloc(65536, sizeof *st->palette)))
        abort();
    unsigned key = (clut & 0x7fff) | (unsigned)(wide != 0) << 15;
    palette_store* p = st->palette[key];
    if (!p) {
        if (!(p = calloc(1, sizeof *p)))
            abort();
        p->key = (uint16_t)(clut & 0x7fff), p->wide = (uint8_t)(wide != 0);
        p->next = st->row[clut >> 6 & 511];
        st->row[clut >> 6 & 511] = st->palette[key] = p;
    }
    int count = wide ? 256 : 16;
    uint32_t version = palette_version(view.versions, (int)(clut & 63) * 16, (int)(clut >> 6 & 511), count) + 1;
    if (p->version != version) {
        pc_tex_stats* stat = stat_of(st);
        if (st->eager) {
            clut_from_layers(st, view, clut, wide, p->colour);
            ++stat->palettes_from_layers;
        } else {
            if (p->version)
                ++stat->palettes_by[area_cause(view.versions, (int)(clut & 63) * 16, (int)(clut >> 6 & 511), count, 1)];
            stat->palettes_first += p->version == 0;
            clut_from_image(view.image, clut, wide, p->colour);
            ++stat->palettes_read;
        }
        p->version = version;
    }
    return p->colour;
}
void pc_tex_clut(pc_tex_view view, unsigned clut, int wide, uint16_t* out)
{
    uint16_t scratch[256];
    memcpy(out, palette_ptr(view, clut, wide, scratch), (size_t)(wide ? 256 : 16) * sizeof *out);
}

/* An upload's (or fill's) pixels reach the image: the versions move as for pc_tex_written, and what has been decoded from the rectangle is made from the
 * pixels instead of read from the image again later: every resident band of a layer the rectangle touches, and every palette read from a row it touches,
 * that was current before the write. What was not resident or not current is read from the image when it is next asked for. The rectangle must lie
 * inside the image (one that wraps is a plain write). The caller writes the pixels into the image after this (the verify below reads it then). */
static void uploaded_inner(store* st, pc_tex_versions* t, int x, int y, int w, int h, const uint16_t* pixels);
void pc_tex_init_store(pc_tex_versions* t)
{
    store* st = store_of(t);
    if (!st)
        abort();
    if (!st->eager) {
        pc_tex_written_all(t);
        st->zero_epoch = t->epoch;
        st->eager = 1;
    }
}
void pc_tex_uploaded(pc_tex_versions* t, int x, int y, int w, int h, const uint16_t* pixels)
{
    store* st = pixels && w > 0 && h > 0 && w <= 1024 && h <= 512 ? store_of(t) : NULL;
    if (!st) {
        pc_tex_written_as(t, x, y, w, h, PC_TEX_BY_UNFED);
        return;
    }
    if (x >= 0 && y >= 0 && x + w <= 1024 && y + h <= 512) {
        uploaded_inner(st, t, x, y, w, h, pixels);
        return;
    }
    /* A rectangle that wraps at the edges is up to four that do not. */
    x &= 1023, y &= 511;
    uint16_t* part = malloc((size_t)w * (size_t)h * sizeof *part);
    if (!part)
        abort();
    for (int ry = 0; ry < 2; ry++)
        for (int rx = 0; rx < 2; rx++) {
            int px = rx ? 0 : x, py = ry ? 0 : y;
            int pw = rx ? x + w - 1024 : (x + w > 1024 ? 1024 - x : w), ph = ry ? y + h - 512 : (y + h > 512 ? 512 - y : h);
            if (pw <= 0 || ph <= 0)
                continue;
            int sx = rx ? 1024 - x : 0, sy = ry ? 512 - y : 0; /* where the part starts in the rectangle */
            for (int row = 0; row < ph; row++)
                memcpy(part + (size_t)row * pw, pixels + (size_t)(sy + row) * w + sx, (size_t)pw * sizeof *part);
            uploaded_inner(st, t, px, py, pw, ph, part);
        }
    free(part);
}
static void uploaded_inner(store* st, pc_tex_versions* t, int x, int y, int w, int h, const uint16_t* pixels)
{
    /* Which bands and palettes the rectangle touches and which of them are current now, before the write moves their versions. A band the rectangle covers
     * whole is made from it whatever it was; in an eager store every layer the rectangle reaches is resident (a layer not allocated yet is zero). */
    static uint8_t was[LAYERS][16];
    static palette_store** touched;
    static uint8_t* touched_current;
    static int touched_cap;
    int touched_n = 0;
    memset(was, 0, sizeof was);
    for (int layer = 0; layer < LAYERS; layer++) {
        layer_store* l = &st->layer[layer];
        int depth = layer / 32, tx = pc_tex_page_x((unsigned)(layer & 31)), ty = pc_tex_page_y((unsigned)(layer & 31));
        int pw = page_width(depth == 0 ? PC_TEX_INDEXED4 : depth == 1 ? PC_TEX_INDEXED8 : PC_TEX_DIRECT16);
        if ((!l->texels && !st->eager) || ty >= y + h || ty + 256 <= y || !columns_meet(tx, pw, x, w))
            continue;
        if (!l->texels && !(l->texels = calloc(256 * 256, sizeof(uint16_t))))
            abort();
        int whole_columns = (x <= 0 && w >= 1024) || (tx + pw <= 1024 && tx >= x && tx + pw <= x + w);
        for (int b = 0; b < 16; b++) {
            int band_y = ty + b * 16;
            if (band_y >= y + h || band_y + 16 <= y)
                continue;
            uint32_t version = area_version(t, tx, band_y, pw, 16) + 1;
            was[layer][b] = l->band[b] == version || (st->eager && l->band[b] == 0 && version - 1 <= st->zero_epoch) || (whole_columns && band_y >= y && band_y + 16 <= y + h);
        }
    }
    /* (a palette shares its 64 x 16 cells with its neighbours': the rows and columns of the cells the rectangle covers, so a palette beside the one written stays current too) */
    int cell_x = x & ~63, cell_w = ((x + w - 1) | 63) - cell_x + 1, cell_y0 = y & ~15, cell_y1 = (y + h - 1) | 15;
    for (int row = cell_y0; row <= cell_y1 && row < 512; row++)
        for (palette_store* p = st->row[row]; p; p = p->next) {
            int count = p->wide ? 256 : 16, cx = (p->key & 63) * 16;
            if (!columns_meet(cx, count, cell_x, cell_w))
                continue;
            if (touched_n == touched_cap) {
                touched_cap = touched_cap ? touched_cap * 2 : 256;
                touched = realloc(touched, (size_t)touched_cap * sizeof *touched);
                touched_current = realloc(touched_current, (size_t)touched_cap);
                if (!touched || !touched_current)
                    abort();
            }
            touched[touched_n] = p;
            touched_current[touched_n++] = p->version == palette_version(t, cx, row, count) + 1;
        }
    /* The palette objects whose colours the words change (the rest keep their versions): compared with the 16-bit layers, which hold every word an
     * eager store was given (another store cannot tell: every object it meets moves). */
    uint32_t met = objects_met(x, y, w, h), changed = st->eager ? 0 : met;
    for (int o = 0; st->eager && o < PC_TEX_PALETTE_OBJECTS; o++) {
        if (!(met >> o & 1))
            continue;
        int row = PC_TEX_PALETTE_Y + o, c0 = x > PC_TEX_PALETTE_X ? x : PC_TEX_PALETTE_X, n = x + w - c0;
        uint16_t now[1024 - PC_TEX_PALETTE_X];
        pc_tex_read((pc_tex_view) { NULL, t }, c0, row, n, 1, now);
        if (memcmp(now, pixels + (size_t)(row - y) * (size_t)w + (size_t)(c0 - x), (size_t)n * sizeof *now))
            changed |= 1u << o;
    }
    uint32_t written = cells_written(t, x, y, w, h, PC_TEX_BY_FED);
    for (int o = 0; o < PC_TEX_PALETTE_OBJECTS; o++)
        if (changed >> o & 1)
            t->palette[o] = written;
    pc_tex_stats* stat = stat_of(st);
    for (int layer = 0; layer < LAYERS; layer++) {
        layer_store* l = &st->layer[layer];
        int depth = layer / 32, tx = pc_tex_page_x((unsigned)(layer & 31)), ty = pc_tex_page_y((unsigned)(layer & 31));
        int shift = depth == 0 ? 2 : depth == 1 ? 1 : 0;
        int pw = page_width(depth == 0 ? PC_TEX_INDEXED4 : depth == 1 ? PC_TEX_INDEXED8 : PC_TEX_DIRECT16);
        for (int b = 0; b < 16; b++) {
            if (!was[layer][b])
                continue;
            int r0 = ty + b * 16 > y ? ty + b * 16 : y, r1 = ty + b * 16 + 16 < y + h ? ty + b * 16 + 16 : y + h;
            for (int row = r0; row < r1; row++)
                for (int seg = 0; seg < 2; seg++) { /* the page's columns: [tx, tx + pw) and, past the edge, [0, tx + pw - 1024) */
                    int sa = seg ? 0 : tx, sb = seg ? tx + pw - 1024 : tx + pw < 1024 ? tx + pw : 1024;
                    for (int c = sa > x ? sa : x; c < (sb < x + w ? sb : x + w); c++) {
                    int k = (c - tx) & 1023; /* the word's column in the page */
                    unsigned word = pixels[(size_t)(row - y) * (size_t)w + (size_t)(c - x)];
                    uint16_t* texel = l->texels + (size_t)(row - ty) * 256 + (size_t)(k << shift);
                    if (shift == 2)
                        texel[0] = word & 15, texel[1] = word >> 4 & 15, texel[2] = word >> 8 & 15, texel[3] = word >> 12 & 15;
                    else if (shift == 1)
                        texel[0] = word & 255, texel[1] = word >> 8 & 255;
                    else
                        texel[0] = (uint16_t)word;
                    }
                }
            l->band[b] = area_version(t, tx, ty + b * 16, pw, 16) + 1;
            ++stat->bands_fed;
        }
    }
    for (int n = 0; n < touched_n; n++) {
        palette_store* p = touched[n];
        int count = p->wide ? 256 : 16, cx = (p->key & 63) * 16, cy = p->key >> 6 & 511;
        if (!touched_current[n])
            continue;
        for (int i = 0; i < count && cy >= y && cy < y + h; i++) {
            int xx = (cx + i) & 1023;
            if (xx >= x && xx < x + w)
                p->colour[i] = pixels[(size_t)(cy - y) * (size_t)w + (size_t)(xx - x)];
        }
        p->version = palette_version(t, cx, cy, count) + 1;
        ++stat->palettes_fed;
    }
}
/* The halfwords of the rectangle (x, y, w, h), wrapping at the edges, rows in order (the inverse of pc_tex_uploaded), read from the 16-bit layers (the mask bit included). A
 * band the store does not hold as current is made current first (decoded from the image: only a store not fed by every write has any). */
void pc_tex_read(pc_tex_view view, int x, int y, int w, int h, uint16_t* out)
{
    store* st = view.versions ? store_of(view.versions) : NULL;
    int ready = -1;
    for (int row = 0; row < h; row++) {
        int yy = (y + row) & 511;
        for (int col = 0; col < w;) {
            int xx = (x + col) & 1023;
            int run = 64 - (xx & 63); /* the rest of the word's 64-column layer row */
            run = run < w - col ? run : w - col;
            uint16_t* dst = out + (size_t)row * w + col;
            if (!st) {
                for (int k = 0; k < run; k++)
                    dst[k] = (uint16_t)pc_vram_at(view.image, (xx + k) & 1023, yy);
            } else {
                int layer = 64 + ((xx >> 6) | (yy >> 8) << 4), b = (yy & 255) >> 4;
                if (ready != layer * 16 + b)
                    ensure_band(st, view, layer, b), ready = layer * 16 + b;
                memcpy(dst, st->layer[layer].texels + (yy & 255) * 256 + (xx & 63), (size_t)run * sizeof *dst);
            }
            col += run;
        }
    }
}
/* The store back to the state of an image that is all zero (the start of an eager store): the layers zeroed, the palettes forgotten, every cell's version moved on. What is fed
 * after it (pc_tex_feed_cells, or any pc_tex_uploaded) is all the store holds. */
void pc_tex_reset(pc_tex_versions* t)
{
    store* st = store_of(t);
    pc_tex_written_all(t);
    if (!st)
        return;
    for (int i = 0; i < LAYERS; i++) {
        layer_store* l = &st->layer[i];
        if (l->texels)
            memset(l->texels, 0, 256 * 256 * sizeof *l->texels);
        memset(l->band, 0, sizeof l->band);
        l->epoch = 0;
    }
    for (int row = 0; row < 512; row++)
        for (palette_store* p = st->row[row]; p; p = p->next)
            p->version = 0;
    st->zero_epoch = t->epoch; /* (every band not written since is zero: as at the start) */
}
/* A reset store given an image as its cells: each 64 x 16 cell that is not all zero is fed as an upload of its own rows (a cell not fed is zero). */
void pc_tex_feed_cells(pc_tex_versions* t, const uint16_t* image)
{
    pc_tex_reset(t);
    for (int cy = 0; cy < PC_TEX_CELLS_Y; cy++)
        for (int cx = 0; cx < PC_TEX_CELLS_X; cx++) {
            uint16_t cell[64 * 16];
            uint16_t any = 0;
            for (int r = 0; r < 16; r++) {
                memcpy(cell + r * 64, image + (size_t)(cy * 16 + r) * 1024 + (size_t)cx * 64, 64 * sizeof *cell);
                for (int k = 0; k < 64; k++)
                    any |= cell[r * 64 + k];
            }
            if (any)
                pc_tex_uploaded(t, cx * 64, cy * 16, 64, 16, cell);
        }
}
/* Restore packed texture words a cell at a time. Keep versions for cells already equal to the snapshot. */
int pc_tex_feed_cells_over(pc_tex_versions* t, const uint16_t* image)
{
    pc_tex_view view = { NULL, t };
    int fed_cells = 0;
    for (int cy = 0; cy < PC_TEX_CELLS_Y; cy++)
        for (int cx = 0; cx < PC_TEX_CELLS_X; cx++) {
            uint16_t cell[64 * 16];
            uint16_t prior[64 * 16];
            pc_tex_read(view, cx * 64, cy * 16, 64, 16, prior);
            int differs = 0;
            for (int r = 0; r < 16; r++) {
                const uint16_t* row = image + (size_t)(cy * 16 + r) * 1024 + (size_t)cx * 64;
                differs |= memcmp(row, prior + r * 64, 64 * sizeof *cell) != 0;
                memcpy(cell + r * 64, row, 64 * sizeof *cell);
            }
            if (!differs)
                continue;
            pc_tex_uploaded(t, cx * 64, cy * 16, 64, 16, cell);
            ++fed_cells;
        }
    return fed_cells;
}
/* Debug (ROOD_TEX_CHECK, at exit): every band and palette the store holds as current equals what the image decodes to now. Returns the count of bands and palettes that differ. */
long pc_tex_resident_verify(pc_tex_view view)
{
    uint16_t* snapshot = NULL;
    if (!view.image && view.versions) {
        snapshot = malloc(1024 * 512 * sizeof *snapshot);
        if (!snapshot)
            abort();
        pc_tex_read(view, 0, 0, 1024, 512, snapshot);
        view.image = snapshot;
    }
    store* st = view.versions ? store_of(view.versions) : NULL;
    long bad = 0;
    for (int layer = 0; st && layer < LAYERS; layer++) {
        const layer_store* l = &st->layer[layer];
        int depth = layer / 32, tx = pc_tex_page_x((unsigned)(layer & 31)), ty = pc_tex_page_y((unsigned)(layer & 31));
        int pw = page_width(depth == 0 ? PC_TEX_INDEXED4 : depth == 1 ? PC_TEX_INDEXED8 : PC_TEX_DIRECT16);
        for (int b = 0; l->texels && b < 16; b++) {
            if (l->band[b] != area_version(view.versions, tx, ty + b * 16, pw, 16) + 1)
                continue;
            uint16_t want[256 * 16];
            for (int v = 0; v < 16; v++)
                for (int u = 0; u < 256; u++)
                    want[v * 256 + u] = (uint16_t)pc_tex_index_at(view.image, depth, tx, ty, u, b * 16 + v);
            bad += memcmp(want, l->texels + b * 16 * 256, sizeof want) != 0;
        }
    }
    for (int row = 0; st && row < 512; row++)
        for (const palette_store* p = st->row[row]; p; p = p->next) {
            int count = p->wide ? 256 : 16;
            if (p->version != palette_version(view.versions, (p->key & 63) * 16, row, count) + 1)
                continue;
            uint16_t want[256];
            clut_from_image(view.image, p->key, p->wide, want);
            bad += memcmp(want, p->colour, (size_t)count * sizeof *want) != 0;
        }
    free(snapshot);
    return bad;
}
/* Layers the store holds allocated (each 256 x 256 halfwords, 128 KB) and palettes it keeps (each up to 512 bytes). */
void pc_tex_resident_size(pc_tex_view view, int* layers, int* palettes)
{
    store* st = view.versions ? store_of(view.versions) : NULL;
    *layers = *palettes = 0;
    for (int i = 0; st && i < LAYERS; i++)
        *layers += st->layer[i].texels != NULL;
    for (int row = 0; st && row < 512; row++)
        for (const palette_store* p = st->row[row]; p; p = p->next)
            ++*palettes;
}
/* Host images (tex_provider.h). The image table's ids are these (images.h). */
_Static_assert(PC_TEX_IMAGES == PC_IMAGE_HOSTS + PC_IMAGE_TWINS && PC_TEX_IMAGE_W == PC_IMAGE_HOST_W && PC_TEX_IMAGE_H == PC_IMAGE_HOST_H, "the image table's host images are the store's");
static image_store* image_of(const pc_tex_versions* t, unsigned id)
{
    store* st = t && id >= 1 && id <= PC_TEX_IMAGES ? store_of(t) : NULL;
    return st && st->image[id - 1].live ? &st->image[id - 1] : NULL;
}
int pc_tex_image_set(pc_tex_versions* t, unsigned id, int w, int h, int depth)
{
    store* st = t && id >= 1 && id <= PC_TEX_IMAGES ? store_of(t) : NULL;
    if (!st || depth < 0 || depth > 2 || w <= 0 || h <= 0 || w > PC_TEX_IMAGE_W << depth || h > PC_TEX_IMAGE_H)
        return 0;
    image_store* m = &st->image[id - 1];
    if (!m->words && !(m->words = malloc((size_t)PC_TEX_IMAGE_WORDS * PC_TEX_IMAGE_H * sizeof *m->words)))
        abort();
    memset(m->words, 0, (size_t)w * (size_t)h * sizeof *m->words);
    m->w = (uint16_t)w, m->h = (uint16_t)h, m->depth = (uint8_t)depth, m->live = 1;
    m->version = ++t->epoch, m->decoded = 0;
    return 1;
}
int pc_tex_image_write(pc_tex_versions* t, unsigned id, int x, int y, int w, int h, const uint16_t* words)
{
    image_store* m = image_of(t, id);
    if (!m || !words || x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > m->w || y + h > m->h)
        return 0;
    for (int row = 0; row < h; row++)
        memcpy(m->words + (size_t)(y + row) * m->w + x, words + (size_t)row * w, (size_t)w * sizeof *m->words);
    m->version = ++t->epoch;
    return 1;
}
void pc_tex_image_drop(pc_tex_versions* t, unsigned id)
{
    image_store* m = image_of(t, id);
    if (m)
        m->live = 0, m->decoded = 0; /* (its buffers stay for the next image of the id) */
}
int pc_tex_image_read(pc_tex_view view, unsigned id, int x, int y, int w, int h, uint16_t* out)
{
    const image_store* m = image_of(view.versions, id);
    if (!m || x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > m->w || y + h > m->h)
        return 0;
    for (int row = 0; row < h; row++)
        memcpy(out + (size_t)row * w, m->words + (size_t)(y + row) * m->w + x, (size_t)w * sizeof *out);
    return 1;
}
pc_tex_handle pc_tex_image_handle(const pc_tex_versions* t, unsigned id)
{
    const image_store* m = image_of(t, id);
    pc_tex_handle h = { m ? IMAGE_ID | id : 0, m ? m->version : 0 };
    return h;
}
const uint16_t* pc_tex_image_layer(pc_tex_view view, unsigned id)
{
    image_store* m = image_of(view.versions, id);
    if (!m)
        return NULL;
    if (!m->texels && !(m->texels = malloc(256 * 256 * sizeof *m->texels)))
        abort();
    if (m->decoded == m->version + 1)
        return m->texels;
    int per_word = 4 >> m->depth, bits = 16 / per_word; /* (4, 2 or 1 texels a word, as a page of that mode holds them) */
    unsigned mask = bits == 16 ? 0xffffu : (1u << bits) - 1;
    for (int v = 0; v < 256; v++)
        for (int u = 0; u < 256; u++) {
            int word = u / per_word;
            m->texels[v * 256 + u] = v < m->h && word < m->w ? (uint16_t)(m->words[(size_t)v * m->w + word] >> (u % per_word * bits) & mask) : 0;
        }
    m->decoded = m->version + 1;
    return m->texels;
}
