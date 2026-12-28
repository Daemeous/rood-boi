/* The glyph worker (pc/src/glyph_worker.c) under ThreadSanitizer (glyph_worker_tsan.py): real fields (stb_truetype's
 * single channel and ui_msdf's three) made from one font by the worker while this thread takes them, makes fields of
 * its own from the same font at the same time, and replaces the list part-way. Every field taken must be the bytes this
 * thread makes for that glyph, a replaced list's fields must never come back, a list left alone must come back whole,
 * and a stop must come within a glyph's time.
 *
 *     glyph_worker_tsan <font.ttf> */
#define _POSIX_C_SOURCE 200809L
#include "glyph_worker.h"
#include "ui_msdf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "imstb_truetype.h"

#define EM 64
#define PAD 16
#define SCALE (127.0f / PAD)
#define FIRST 0x21
#define GLYPHS (0x7f - FIRST)

typedef struct {
    stbtt_fontinfo info;
    float scale;
} font;
typedef struct {
    unsigned char *sdf, *msdf;
    int w, h, xoff, yoff;
} field;

static field* make_field(const font* f, unsigned codepoint, int msdf)
{
    field* g = calloc(1, sizeof *g);
    int index = stbtt_FindGlyphIndex(&f->info, (int)codepoint);
    if (!g || !index)
        return g;
    g->sdf = stbtt_GetGlyphSDF(&f->info, f->scale, index, PAD, 128, SCALE, &g->w, &g->h, &g->xoff, &g->yoff);
    if (g->sdf && msdf) {
        stbtt_vertex* v = NULL;
        int n = stbtt_GetGlyphShape(&f->info, index, &v);
        if (n > 0)
            g->msdf = pc_msdf_glyph((const pc_msdf_vertex*)v, n, f->scale, g->xoff, g->yoff, g->xoff + g->w, g->yoff + g->h, PAD, 128,
                SCALE, g->sdf, PC_MSDF_AGREE, 2.0f * PC_MSDF_NEAR);
        stbtt_FreeShape(&f->info, v);
    }
    return g;
}
static void drop(void* made)
{
    field* g = made;
    stbtt_FreeSDF(g->sdf, NULL);
    free(g->msdf);
    free(g);
}
static void* make(const pc_glyph_item* item, double* ms)
{
    *ms = 0;
    return make_field(item->font, item->codepoint, item->msdf);
}
static int same(const field* a, const field* b)
{
    return a->w == b->w && a->h == b->h && a->xoff == b->xoff && a->yoff == b->yoff && !a->sdf == !b->sdf && !a->msdf == !b->msdf
        && (!a->sdf || !memcmp(a->sdf, b->sdf, (size_t)a->w * (size_t)a->h))
        && (!a->msdf || !memcmp(a->msdf, b->msdf, (size_t)a->w * (size_t)a->h * 3));
}
static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

int main(int argc, char** argv)
{
    if (argc < 2)
        return 2;
    FILE* file = fopen(argv[1], "rb");
    if (!file)
        return 2;
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    unsigned char* data = malloc((size_t)size);
    if (fread(data, 1, (size_t)size, file) != (size_t)size)
        return 2;
    fclose(file);
    font f;
    if (!stbtt_InitFont(&f.info, data, stbtt_GetFontOffsetForIndex(data, 0)))
        return 2;
    f.scale = stbtt_ScaleForMappingEmToPixels(&f.info, EM);

    field* want[GLYPHS];
    double slowest = 0;
    for (int i = 0; i < GLYPHS; i++) {
        double t0 = now_ms();
        want[i] = make_field(&f, FIRST + (unsigned)i, 1);
        double took = now_ms() - t0;
        slowest = took > slowest ? took : slowest;
    }
    pc_glyph_item items[GLYPHS];
    for (int i = 0; i < GLYPHS; i++)
        items[i] = (pc_glyph_item) { &f, (unsigned)i, FIRST + (unsigned)i, 1 };

    long taken = 0, wrong = 0, stale = 0, short_lists = 0, own = 0;
    unsigned serial = 1;
    srand(7);
    for (int round = 0; round < 24; round++, serial++) {
        int replace = round % 3 == 1; /* a list replaced part-way: what it made must not come back under the new serial */
        pc_glyph_worker_post(items, GLYPHS, serial, make, drop);
        int got[GLYPHS] = { 0 }, count = 0;
        for (int spin = 0; count < GLYPHS; spin++) {
            pc_glyph_made made[16];
            int n = pc_glyph_worker_take(made, 16, serial);
            for (int k = 0; k < n; k++) {
                unsigned key = made[k].key;
                field* g = made[k].made;
                wrong += key >= GLYPHS || !g || !same(g, want[key]);
                if (key < GLYPHS && got[key]++)
                    ++wrong; /* (twice in one list) */
                ++count, ++taken;
                if (g)
                    drop(g);
            }
            if (spin % 7 == 0) { /* this thread's own field meanwhile, as a first use makes one */
                int i = rand() % GLYPHS;
                field* g = make_field(&f, FIRST + (unsigned)i, 1);
                wrong += !same(g, want[i]);
                drop(g), ++own;
            }
            if (replace && count >= GLYPHS / 3) {
                unsigned old = serial++;
                pc_glyph_worker_post(items, GLYPHS, serial, make, drop);
                stale += pc_glyph_worker_take(made, 16, old); /* (nothing of the old list is handed out any more) */
                memset(got, 0, sizeof got), count = 0, replace = 0;
            }
            if (!n && !pc_glyph_worker_busy() && count < GLYPHS) {
                n = pc_glyph_worker_take(made, 16, serial);
                if (!n) {
                    ++short_lists;
                    break;
                }
                for (int k = 0; k < n; k++)
                    drop(made[k].made);
                count += n, taken += n;
            }
        }
    }
    /* A stop with a list under way comes within a glyph's time (the one being made). */
    pc_glyph_worker_post(items, GLYPHS, serial, make, drop);
    double t0 = now_ms();
    pc_glyph_worker_stop();
    double stop_ms = now_ms() - t0;
    pc_glyph_worker_post(items, GLYPHS, serial + 1, make, drop); /* (after a stop: refused) */
    int after = pc_glyph_worker_busy();
    for (int i = 0; i < GLYPHS; i++)
        drop(want[i]);
    free(data);
    printf("taken %ld, wrong %ld, stale %ld, short lists %ld, own fields %ld, stop %.1f ms (slowest glyph %.1f ms), busy after stop %d\n",
        taken, wrong, stale, short_lists, own, stop_ms, slowest, after);
    return wrong || stale || short_lists || after || stop_ms > 4 * slowest + 50 ? 1 : 0;
}
