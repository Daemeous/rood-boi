/* texel_cover.h: a sprite's box narrowed to its drawing texels, as gpu_hw.c's overlay_bake_under asks before it bakes held text under a draw, read
 * through the texture provider; and whether a replayed draw's texels are the current ones. A synthetic store: a 16 x 16 sprite (4-bit page, its
 * CLUT's entry 0 clear) whose top rows are clear, beside a glyph's box. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "texel_cover.h"
#include "vram_texels.h"

static pc_tex_versions store;
static const pc_tex_view view = { NULL, &store };
enum { PAGE_X = 768, PAGE_Y = 0, CLUT_X = 896, CLUT_Y = 223, U0 = 0, V0 = 48 };
static const unsigned page = PAGE_X / 64, palette = CLUT_Y << 6 | CLUT_X / 16; /* (a 4-bit page's word and the CLUT word, as a primitive carries them) */

/* The sprite's texels: rows `clear_top` .. 15 of index `index` (a nonzero colour), the rest index 0 (clear), uploaded with the CLUT. */
static void sprite(int clear_top, int index)
{
    uint16_t colours[16] = { 0 }, words[16 * 4];
    for (int i = 1; i < 16; i++)
        colours[i] = (uint16_t)(0x8000 | i * 0x0421);
    pc_tex_uploaded(&store, CLUT_X, CLUT_Y, 16, 1, colours);
    for (int row = 0; row < 16; row++)
        for (int w = 0; w < 4; w++)
            words[row * 4 + w] = row >= clear_top ? (uint16_t)(index * 0x1111) : 0;
    pc_tex_uploaded(&store, PAGE_X + U0 / 4, PAGE_Y + V0, 4, 16, words);
}

static pc_tex_sampling sampling_now(void)
{
    const int box[4] = { U0, V0, U0 + 15, V0 + 15 };
    return pc_tex_describe(&store, page, palette, 0, box);
}

/* overlay_bake_under's test for the sprite drawn at (x, y): its box (a pixel past its far edges), narrowed when `narrow`, against a held glyph's
 * box (exclusive): 1 when the glyph is baked. */
static int bakes(float x, float y, const int glyph[4], int narrow)
{
    const pc_texel_corner t[3] = { { x, y, U0, V0 }, { x + 16, y, U0 + 16, V0 }, { x, y + 16, U0, V0 + 16 } };
    int b[4] = { (int)floorf(x), (int)floorf(y), (int)ceilf(x + 16) + 1, (int)ceilf(y + 16) + 1 };
    const pc_tex_sampling s = sampling_now();
    if (narrow && !pc_texel_cover_box(t, view, &s, b))
        return 0;
    return b[2] > b[0] && b[3] > b[1] && glyph[0] < b[2] && b[0] < glyph[2] && glyph[1] < b[3] && b[1] < glyph[3];
}

int main(void)
{
    pc_tex_init_store(&store);
    const int glyph[4] = { 182, 17, 197, 32 }; /* a heading's letter: its quad 18 .. 31 and a pixel around */
    /* the sprite's top four rows clear, drawn from line 29: its box meets the glyph's (lines 29 .. 31), its drawing texels start at line 33 */
    sprite(4, 5);
    assert(bakes(180, 29, glyph, 0)); /* (the box alone: baked) */
    assert(!bakes(180, 29, glyph, 1)); /* only its clear margin meets the glyph: not baked */
    /* negative control: the same sprite three lines higher, its drawing texels from line 30, over the glyph: baked */
    assert(bakes(180, 26, glyph, 1));
    /* and with no clear rows, at line 29: its first row is over the glyph's box */
    sprite(0, 5);
    assert(bakes(180, 29, glyph, 1));
    /* a sprite with no texel that draws covers nothing */
    sprite(16, 5);
    {
        const pc_texel_corner t[3] = { { 180, 29, U0, V0 }, { 196, 29, U0 + 16, V0 }, { 180, 45, U0, V0 + 16 } };
        int b[4] = { 180, 29, 197, 46 };
        const pc_tex_sampling s = sampling_now();
        assert(!pc_texel_cover_box(t, view, &s, b));
    }
    /* the drawing texels' rectangle, a texel around: rows 4 .. 15 of a sprite at (180, 29), columns 0 .. 15 */
    sprite(4, 5);
    {
        const pc_texel_corner t[3] = { { 180, 29, U0, V0 }, { 196, 29, U0 + 16, V0 }, { 180, 45, U0, V0 + 16 } };
        int b[4] = { 180, 29, 197, 46 };
        const pc_tex_sampling s = sampling_now();
        assert(pc_texel_cover_box(t, view, &s, b));
        assert(b[0] == 180 && b[1] == 32 && b[2] == 197 && b[3] == 46);
    }

    /* A replayed draw: it bound the page's layer 3 (physical 7) and the palette's slot 2 when it was recorded, at the versions of then. */
    {
        static int16_t layer_phys[96], slot_of[2 * 32768];
        static uint32_t layer_version[96], slot_version[64];
        const pc_tex_sampling then = sampling_now();
        const int layer = 3;
        const unsigned key = palette & 0x7fff;
        const pc_texel_bind binds[2] = { { (uint16_t)layer, 7, 0 }, { (uint16_t)key, 2, 1 } };
        const pc_texel_resources res = { layer_phys, layer_version, slot_of, slot_version };
        layer_phys[layer] = 8, layer_version[layer] = then.page.version, slot_of[key] = 3, slot_version[2] = then.palette.version;
        assert(pc_texel_cover_bound(binds, 2, layer, key, &res, &then)); /* the same resources, nothing written since: its texels are the current ones */
        assert(!pc_texel_cover_bound(binds, 1, layer, key, &res, &then)); /* its palette not among them: not known */
        assert(!pc_texel_cover_bound(NULL, 0, layer, key, &res, &then));
        /* the page written since (the sprite cleared in place; the renderer refills the layer for the draws after it): the replay still draws the
         * recorded texels, which the current ones are not */
        sprite(16, 5);
        const pc_tex_sampling now = sampling_now();
        assert(now.page.version != then.page.version);
        layer_phys[layer] = 9, layer_version[layer] = now.page.version;
        assert(!pc_texel_cover_bound(binds, 2, layer, key, &res, &now));
        layer_phys[layer] = 8, layer_version[layer] = then.page.version; /* (the layer not refilled yet: still the recorded one, older than the texels) */
        assert(!pc_texel_cover_bound(binds, 2, layer, key, &res, &now));
        /* a palette replaced since */
        sprite(4, 5);
        const pc_tex_sampling again = sampling_now();
        layer_phys[layer] = 8, layer_version[layer] = again.page.version, slot_version[2] = then.palette.version;
        assert(pc_texel_cover_bound(binds, 2, layer, key, &res, &again) == (again.palette.version == then.palette.version));
        slot_of[key] = 4;
        assert(!pc_texel_cover_bound(binds, 2, layer, key, &res, &again));
    }
    puts("texel_cover: ok");
    return 0;
}
