/* Compare the renderer's stateless projection with the game's vertex
 * projection. From the repository root after a 64-bit battle build:
 * cc -std=gnu17 -O2 -Wl,--gc-sections -Ipc/src pc/tests/photo_projection_probe.c
 *    pc/build/boot64/gte.o pc/build/boot64/gte_value.o -o photo-projection-probe
 */
#include "photo_projection.h"
#include <stdio.h>
#include <string.h>

int pc_widescreen_layout = 1;
extern int pc_gte_centre;
static int narrowing;

int pc_view_n(void)
{
    return narrowing;
}

static uint32_t rng = 421;
static unsigned next(void)
{
    rng = rng * 1664525 + 1013904223;
    return rng >> 8;
}

int main(void)
{
    for (int i = 0; i < 200000; ++i) {
        photo_projection projection = {0};
        photo_matrix model_view = {0};
        short vertex[3];
        for (int row = 0; row < 3; ++row) {
            model_view.t[row] = (int)(next() % 67000) - 1000;
            vertex[row] = (short)((int)(next() % 4096) - 2048);
            for (int col = 0; col < 3; ++col)
                model_view.m[row][col] = (short)((int)(next() % 8193) - 4096);
        }
        projection.screen.h = i & 4 ? (int)(next() & 65535) : 320;
        projection.screen.ofx = (int)(next() % 20000000);
        projection.screen.ofy = (int)(next() % 10000000);
        narrowing = projection.narrowing = i & 1 ? 250000 : 0;
        pc_widescreen_layout = !(i & 2);
        projection.centre_x = pc_widescreen_layout ? pc_gte_centre * 65536 : projection.screen.ofx;
        vs_gte_view view = { .screen = projection.screen };
        memcpy(view.rot, model_view.m, sizeof view.rot);
        memcpy(view.t, model_view.t, sizeof view.t);
        vs_gte_result expected = vs_gte_run(VS_GTE_RTPS, &view, vertex, NULL);
        photo_projected_vertex actual = photo_project_vertex(&projection, &model_view, vertex);
        if (actual.xy != (unsigned)expected.sxy || actual.depth != expected.sz) {
            fprintf(stderr, "projection %d: xy %08x != %08x or depth %u != %u\n",
                i, actual.xy, (unsigned)expected.sxy, actual.depth, expected.sz);
            return 1;
        }
    }
    puts("200000 fixed-point vertex projections matched");
    return 0;
}
