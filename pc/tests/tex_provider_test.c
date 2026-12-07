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
 * current: the photo mode's rewind puts back almost the image it has. */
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
        before[i] = pc_tex_describe(&versions_over, tp[i], clut, 0, box);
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
        pc_tex_sampling a = pc_tex_describe(&versions_over, tp[i], clut, 0, box), b = pc_tex_describe(&versions_rebuilt, tp[i], clut, 0, box);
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

int main(void)
{
    feed_over_equals_rebuild();
    /* a 4-bit page at (64, 0) (tpage 1) through a CLUT at (768, 224) (clut = 224 << 6 | 48) */
    unsigned tpage = 1, clut = 224u << 6 | 48;
    for (int y = 0; y < 256; y++)
        for (int x = 0; x < 64; x++)
            image[(size_t)y * 1024 + 64 + x] = (uint16_t)(0x4321 + x + y);
    for (int i = 0; i < 16; i++)
        image[(size_t)224 * 1024 + 768 + i] = (uint16_t)(0x100 + i);
    pc_tex_written_all(&versions);
    int box[4] = { 3, 5, 6, 6 };
    pc_tex_sampling s = pc_tex_describe(&versions, tpage, clut, 0, box);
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
    s = pc_tex_describe(&versions, tpage, clut, 0, box);
    assert(pc_tex_current(&versions, s.palette));

    /* an upload inside the page moves the page and only the pages that cover it */
    pc_tex_sampling other = pc_tex_describe(&versions, 2, clut, 0, box); /* page x 128, same row */
    pc_tex_written(&versions, 70, 20, 4, 4);
    assert(!pc_tex_current(&versions, s.page) && pc_tex_current(&versions, other.page) && pc_tex_current(&versions, s.palette));
    s = pc_tex_describe(&versions, tpage, clut, 0, box);

    /* an 8-bit page at the same x covers twice the width: a write at x 150 (inside it, outside the 4-bit page) moves it */
    pc_tex_sampling wide = pc_tex_describe(&versions, 1 | 1 << 7, clut, 0, box);
    assert(wide.mode == PC_TEX_INDEXED8 && wide.page.id != s.page.id);
    pc_tex_written(&versions, 150, 0, 2, 2);
    assert(!pc_tex_current(&versions, wide.page) && pc_tex_current(&versions, s.page));

    /* a box's version follows only the texels it covers: a write in the page outside the box leaves the box current */
    s = pc_tex_describe(&versions, tpage, clut, 0, box);
    assert(pc_tex_box_current(&versions, &s));
    pc_tex_written(&versions, 64 + 20, 100, 4, 4); /* the page, far from rows 5..6 and u 3..6 */
    assert(pc_tex_box_current(&versions, &s) && !pc_tex_current(&versions, s.page));
    pc_tex_written(&versions, 64, 5, 2, 1); /* under u 3..6 (x 64 + 0..1) */
    assert(!pc_tex_box_current(&versions, &s));
    s = pc_tex_describe(&versions, tpage, clut, 0, box);

    /* a 15-bit page has no palette */
    pc_tex_sampling direct = pc_tex_describe(&versions, 1 | 2 << 7, clut, 0, box);
    assert(direct.mode == PC_TEX_DIRECT16 && direct.palette.id == 0);

    /* a write wrapping the right edge moves the cells on both sides */
    pc_tex_sampling edge = pc_tex_describe(&versions, 15 | 2 << 7, 0, 0, box); /* 15-bit page at x 960, 256 wide: wraps to x 0..191 */
    pc_tex_sampling left = pc_tex_describe(&versions, 0, clut, 0, box); /* 4-bit page at x 0..63 */
    pc_tex_sampling far = pc_tex_describe(&versions, 8, clut, 0, box);  /* 4-bit page at x 512 */
    pc_tex_written(&versions, 1020, 0, 8, 1);
    assert(!pc_tex_current(&versions, edge.page) && !pc_tex_current(&versions, left.page) && pc_tex_current(&versions, far.page));

    /* a resync moves everything */
    pc_tex_sampling all = pc_tex_describe(&versions, tpage, clut, 0, box);
    pc_tex_written_all(&versions);
    assert(!pc_tex_current(&versions, all.page) && !pc_tex_current(&versions, all.palette));
    pc_tex_handle none = { 0, 0 };
    assert(!pc_tex_current(&versions, none));
    puts("tex_provider_test: ok");
    return 0;
}
