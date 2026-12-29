/* The texture provider's PS1 adapter (pc/src/tex_provider.c) without a window or the game: versions per cell, handles, and the decode behind them. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "tex_provider.h"
#include "vram_texels.h"

static uint16_t image[1024 * 512];
static pc_tex_versions versions;

static uint16_t image_a[1024 * 512], image_b[1024 * 512], read_a[1024 * 512], read_b[1024 * 512];
static pc_tex_versions versions_rebuilt, versions_over;

/* A replacing image fed as the cells that differ (pc_tex_feed_cells_over) gives the layers and palettes the full rebuild (pc_tex_feed_cells) gives, and leaves what it did not write
 * current when restoring a nearby rewind mark. */
static void feed_over_equals_rebuild(void)
{
    for (size_t i = 0; i < sizeof image_a / sizeof *image_a; i++)
        image_a[i] = (uint16_t)(i * 2654435761u >> 11 | ((i >> 10) % 7 == 0 ? 0 : 0x8000));
    memcpy(image_b, image_a, sizeof image_a);
    for (int y = 100; y < 140; y++) /* a rectangle that moves bands of several pages (4-bit, 8-bit and 15-bit) */
        for (int x = 300; x < 700; x++)
            image_b[(size_t)y * 1024 + x] ^= (uint16_t)(x * 31 + y);
    for (int x = 0; x < 64; x++) /* a cell that goes to zero, one palette row among them */
        image_b[(size_t)480 * 1024 + 768 + x] = 0;
    image_b[511 * 1024 + 1023] = 0x1234; /* the last word */
    pc_tex_init_store(&versions_over);
    pc_tex_feed_cells(&versions_over, image_a);
    pc_tex_init_store(&versions_rebuilt);
    unsigned tp[3] = { 5 | 0 << 7, 3 | 1 << 7, 4 | 2 << 7 }; /* a 4-bit, an 8-bit and a 15-bit page */
    unsigned clut = 480u << 6 | 48;
    int box[4] = { 0, 0, 255, 255 };
    pc_tex_sampling before[3];
    for (int i = 0; i < 3; i++) /* (resident before the second image: the layers and a palette the delta has to carry over) */
        before[i] = pc_tex_describe(&versions_over, tp[i], clut, box);
    static uint16_t sink[256 * 256];
    for (int i = 0; i < 3; i++)
        pc_tex_box_indices((pc_tex_view) { NULL, &versions_over }, &before[i], sink, 256 * 256);
    int fed = pc_tex_feed_cells_over(&versions_over, image_b);
    assert(fed > 0 && fed < PC_TEX_CELLS_X * PC_TEX_CELLS_Y / 4); /* (only the cells that differ) */
    pc_tex_feed_cells(&versions_rebuilt, image_b);
    pc_tex_view over = { NULL, &versions_over }, rebuilt = { image_b, &versions_rebuilt };
    assert(pc_tex_resident_verify(over) == 0 && pc_tex_resident_verify(rebuilt) == 0);
    pc_tex_read(over, 0, 0, 1024, 512, read_a);
    pc_tex_read(rebuilt, 0, 0, 1024, 512, read_b);
    assert(!memcmp(read_a, read_b, sizeof read_a) && !memcmp(read_a, image_b, sizeof read_a));
    for (int i = 0; i < 3; i++) {
        static uint16_t first[256 * 256], second[256 * 256];
        pc_tex_sampling a = pc_tex_describe(&versions_over, tp[i], clut, box), b = pc_tex_describe(&versions_rebuilt, tp[i], clut, box);
        size_t na = pc_tex_box_indices(over, &a, first, 256 * 256), nb = pc_tex_box_indices(rebuilt, &b, second, 256 * 256);
        assert(na == nb && !memcmp(first, second, na * sizeof *first));
        assert(pc_tex_palette_colours(over, &a, first, 256) == pc_tex_palette_colours(rebuilt, &b, second, 256));
        assert(!memcmp(first, second, 16 * sizeof *first));
    }
    /* the same image again: nothing differs, nothing is fed */
    assert(pc_tex_feed_cells_over(&versions_over, image_b) == 0);
    assert(pc_tex_resident_verify(over) == 0);

    /* A partial write across both boundaries keeps the untouched words. */
    const uint16_t corner[] = { 0x89ab, 0x1234, 0xabcd, 0x8000 };
    pc_tex_uploaded(&versions_over, 1023, 511, 2, 2, corner);
    image_b[511 * 1024 + 1023] = corner[0];
    image_b[511 * 1024] = corner[1];
    image_b[1023] = corner[2];
    image_b[0] = corner[3];
    pc_tex_read(over, 0, 0, 1024, 512, read_a);
    assert(!memcmp(read_a, image_b, sizeof read_a));
    assert(pc_tex_resident_verify(over) == 0);
}

/* The palette objects (rows 224 to 255 of columns 768 to 1023): a write moves an object's version only when it changes its colours, so the palette
 * bank's commit (all 14 rows at once) moves only the slots whose colours it changed; a write that does not give its words moves every object it meets. */
static pc_tex_versions versions_objects;
static void palette_objects(void)
{
    static uint16_t bank[14 * 256];
    for (int i = 0; i < 14 * 256; i++)
        bank[i] = (uint16_t)(0x0421 * (i / 256 + 1) + i % 256);
    pc_tex_init_store(&versions_objects);
    pc_tex_uploaded(&versions_objects, 768, 224, 256, 14, bank);
    pc_tex_view view = { NULL, &versions_objects };
    int box[4] = { 0, 0, 255, 255 };
    unsigned slot3 = 227u << 6 | 48, slot5_16 = 229u << 6 | (784 / 16), slot20 = 244u << 6 | 48, below = 223u << 6 | 48;
    pc_tex_sampling a = pc_tex_describe(&versions_objects, 1 | 1 << 7, slot3, box); /* an 8-bit draw through slot 3 */
    pc_tex_sampling b = pc_tex_describe(&versions_objects, 1, slot5_16, box);       /* a 4-bit draw through 16 colours of slot 5, at column 16 */
    pc_tex_sampling c = pc_tex_describe(&versions_objects, 1, slot20, box);         /* slot 20: past the bank, a row of its own */
    pc_tex_sampling d = pc_tex_describe(&versions_objects, 1, below, box);          /* row 223: not an object, versioned by its cells */
    pc_tex_sampling page = pc_tex_describe(&versions_objects, 12 | 2 << 7, 0, box); /* the 15-bit page whose top lies over the rows */
    uint16_t colours[256];
    assert(pc_tex_palette_colours(view, &a, colours, 256) == 256 && colours[5] == bank[3 * 256 + 5]);
    assert(pc_tex_palette_colours(view, &b, colours, 256) == 16 && colours[2] == bank[5 * 256 + 18]);
    /* the bank again with only slot 3 changed: slot 3 moves, slot 5 and the others keep their versions */
    bank[3 * 256 + 5] ^= 0x7fff;
    pc_tex_uploaded(&versions_objects, 768, 224, 256, 14, bank);
    assert(!pc_tex_current(&versions_objects, a.palette) && pc_tex_current(&versions_objects, b.palette));
    assert(pc_tex_current(&versions_objects, c.palette) && pc_tex_current(&versions_objects, d.palette));
    assert(!pc_tex_current(&versions_objects, page.page)); /* (the texels under the rows changed) */
    a = pc_tex_describe(&versions_objects, 1 | 1 << 7, slot3, box);
    assert(pc_tex_palette_colours(view, &a, colours, 256) == 256 && colours[5] == bank[3 * 256 + 5]);
    /* the same bank once more: nothing moves */
    pc_tex_uploaded(&versions_objects, 768, 224, 256, 14, bank);
    assert(pc_tex_current(&versions_objects, a.palette) && pc_tex_current(&versions_objects, b.palette));
    /* 16 colours set at column 16 of slot 5 (the way vs_main_loadClut sets part of a slot): slot 5 moves, slot 3 does not */
    uint16_t part[16];
    for (int i = 0; i < 16; i++)
        part[i] = (uint16_t)(0x5000 + i);
    pc_tex_uploaded(&versions_objects, 784, 229, 16, 1, part);
    assert(!pc_tex_current(&versions_objects, b.palette) && pc_tex_current(&versions_objects, a.palette));
    b = pc_tex_describe(&versions_objects, 1, slot5_16, box);
    assert(pc_tex_palette_colours(view, &b, colours, 256) == 16 && colours[3] == 0x5003);
    assert(pc_tex_resident_verify(view) == 0);
    /* a write whose words are not given moves every object it meets, and only those (the store's layers are not current after it: nothing reads them here) */
    pc_tex_written(&versions_objects, 768, 240, 64, 8); /* rows 240..247: slot 20 among them */
    assert(!pc_tex_current(&versions_objects, c.palette) && pc_tex_current(&versions_objects, a.palette) && pc_tex_current(&versions_objects, b.palette));
    /* a write below the rows moves row 223's cells, no object */
    pc_tex_uploaded(&versions_objects, 768, 208, 4, 16, bank);
    assert(!pc_tex_current(&versions_objects, d.palette) && pc_tex_current(&versions_objects, a.palette));
}

/* A host image (no place in the space) is decoded equal to the same words in a page, at each texel size, past its edge 0; its handle moves with a
 * write to it and with no write to the space; it is read back as written, and dropped it is gone. */
static uint16_t image_h[1024 * 512];
static pc_tex_versions versions_h;
static void host_image_equals_page(void)
{
    enum { W = 48, H = 200 };
    static uint16_t words[W * H], back[W * H];
    for (int i = 0; i < W * H; i++)
        words[i] = (uint16_t)(i * 2654435761u >> 9);
    pc_tex_init_store(&versions_h);
    for (int depth = 0; depth < 3; depth++) {
        unsigned tpage = 6 | 1 << 4 | (unsigned)depth << 7; /* (x 384, y 256) */
        memset(image_h, 0, sizeof image_h);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                image_h[(size_t)(256 + y) * 1024 + 384 + x] = words[y * W + x];
        pc_tex_feed_cells(&versions_h, image_h);
        unsigned id = (unsigned)(7 + depth);
        assert(pc_tex_image_set(&versions_h, id, W, H, depth) && pc_tex_image_write(&versions_h, id, 0, 0, W, H, words));
        pc_tex_view view = { NULL, &versions_h };
        static uint16_t page[256 * 256];
        memcpy(page, pc_tex_layer(view, tpage), sizeof page);
        const uint16_t* host = pc_tex_image_layer(view, id);
        int width = W * (4 >> depth); /* (texels the image's words hold in a row) */
        for (int v = 0; v < 256; v++)
            for (int u = 0; u < 256; u++)
                assert(host[v * 256 + u] == (u < width && v < H ? page[v * 256 + u] : 0));
        pc_tex_handle h = pc_tex_image_handle(&versions_h, id);
        assert(h.id && pc_tex_current(&versions_h, h));
        pc_tex_written(&versions_h, 384, 256, 64, 256); /* (the space where the same words lie: not the image) */
        assert(pc_tex_current(&versions_h, h));
        uint16_t one = 0x1234;
        assert(pc_tex_image_write(&versions_h, id, 5, 9, 1, 1, &one) && !pc_tex_current(&versions_h, h));
        assert(pc_tex_image_layer(view, id)[9 * 256 + (5 * (4 >> depth))] == (depth == 0 ? 4 : depth == 1 ? 0x34 : 0x1234));
        assert(pc_tex_image_read(view, id, 0, 0, W, H, back) && back[9 * W + 5] == 0x1234 && back[0] == words[0]);
        assert(!pc_tex_image_write(&versions_h, id, W - 1, 0, 2, 1, words) && !pc_tex_image_read(view, id, 0, H, 1, 1, back));
        pc_tex_image_drop(&versions_h, id);
        assert(!pc_tex_image_handle(&versions_h, id).id && !pc_tex_image_layer(view, id) && !pc_tex_current(&versions_h, h));
    }
    assert(!pc_tex_image_set(&versions_h, 0, 4, 4, 0) && !pc_tex_image_set(&versions_h, PC_TEX_IMAGES + 1, 4, 4, 0)
           && !pc_tex_image_set(&versions_h, 1, PC_TEX_IMAGE_W + 1, 4, 0) && !pc_tex_image_set(&versions_h, 1, 4, 4, 3));
}

int main(void)
{
    feed_over_equals_rebuild();
    host_image_equals_page();
    palette_objects();
    /* a 4-bit page at (64, 0) (tpage 1) through a CLUT at (768, 224) (clut = 224 << 6 | 48) */
    unsigned tpage = 1, clut = 224u << 6 | 48;
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 64; x++)
            image[(size_t)y * 1024 + 64 + x] = (uint16_t)(0x4321 + x + y);
    for (int i = 0; i < 16; i++)
        image[(size_t)224 * 1024 + 768 + i] = (uint16_t)(0x100 + i);
    pc_tex_written_all(&versions);
    int box[4] = { 3, 5, 6, 6 };
    pc_tex_sampling s = pc_tex_describe(&versions, tpage, clut, box);
    assert(s.mode == PC_TEX_INDEXED4 && s.page.id && s.palette.id && s.page.id != s.palette.id);
    assert(pc_tex_current(&versions, s.page) && pc_tex_current(&versions, s.palette));

    /* the decode: the raw index and the colour through the palette */
    pc_tex_view view = { image, &versions };
    uint16_t out[64];
    size_t n = pc_tex_box_indices(view, &s, out, 64);
    assert(n == 8);
    for (int v = 5; v <= 6; v++)
        for (int u = 3; u <= 6; u++)
            assert(out[(v - 5) * 4 + (u - 3)] == pc_tex_index(image, tpage, u, v));
    assert(pc_tex_palette_colours(view, &s, out, 64) == 16 && out[7] == 0x107);
    assert(pc_tex_texel(view, &s, 3, 5) == (unsigned)(0x100 + pc_tex_index(image, tpage, 3, 5)));

    /* a CLUT commit beside the page moves the palette, not the page */
    pc_tex_written(&versions, 768, 224, 256, 14);
    assert(pc_tex_current(&versions, s.page) && !pc_tex_current(&versions, s.palette));
    s = pc_tex_describe(&versions, tpage, clut, box);
    assert(pc_tex_current(&versions, s.palette));

    /* an upload inside the page moves the page and only the pages that cover it */
    pc_tex_sampling other = pc_tex_describe(&versions, 2, clut, box); /* page x 128, same row */
    pc_tex_written(&versions, 70, 20, 4, 4);
    assert(!pc_tex_current(&versions, s.page) && pc_tex_current(&versions, other.page) && pc_tex_current(&versions, s.palette));
    s = pc_tex_describe(&versions, tpage, clut, box);

    /* an 8-bit page at the same x covers twice the width: a write at x 150 (inside it, outside the 4-bit page) moves it */
    pc_tex_sampling wide = pc_tex_describe(&versions, 1 | 1 << 7, clut, box);
    assert(wide.mode == PC_TEX_INDEXED8 && wide.page.id != s.page.id);
    pc_tex_written(&versions, 150, 0, 2, 2);
    assert(!pc_tex_current(&versions, wide.page) && pc_tex_current(&versions, s.page));

    /* a box's version follows only the texels it covers: a write in the page outside the box leaves the box current */
    s = pc_tex_describe(&versions, tpage, clut, box);
    assert(pc_tex_box_current(&versions, &s));
    pc_tex_written(&versions, 64 + 20, 100, 4, 4); /* the page, far from rows 5..6 and u 3..6 */
    assert(pc_tex_box_current(&versions, &s) && !pc_tex_current(&versions, s.page));
    pc_tex_written(&versions, 64, 5, 2, 1); /* under u 3..6 (x 64 + 0..1) */
    assert(!pc_tex_box_current(&versions, &s));
    s = pc_tex_describe(&versions, tpage, clut, box);

    /* a 15-bit page has no palette */
    pc_tex_sampling direct = pc_tex_describe(&versions, 1 | 2 << 7, clut, box);
    assert(direct.mode == PC_TEX_DIRECT16 && direct.palette.id == 0);

    /* a write wrapping the right edge moves the cells on both sides */
    pc_tex_sampling edge = pc_tex_describe(&versions, 15 | 2 << 7, 0, box); /* 15-bit page at x 960, 256 wide: wraps to x 0..191 */
    pc_tex_sampling left = pc_tex_describe(&versions, 0, clut, box); /* 4-bit page at x 0..63 */
    pc_tex_sampling far = pc_tex_describe(&versions, 8, clut, box);  /* 4-bit page at x 512 */
    pc_tex_written(&versions, 1020, 0, 8, 1);
    assert(!pc_tex_current(&versions, edge.page) && !pc_tex_current(&versions, left.page) && pc_tex_current(&versions, far.page));

    /* a resync moves everything */
    pc_tex_sampling all = pc_tex_describe(&versions, tpage, clut, box);
    pc_tex_written_all(&versions);
    assert(!pc_tex_current(&versions, all.page) && !pc_tex_current(&versions, all.palette));
    pc_tex_handle none = { 0, 0 };
    assert(!pc_tex_current(&versions, none));
    puts("tex_provider_test: ok");
    return 0;
}
