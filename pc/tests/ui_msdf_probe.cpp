/* ui_text's multi-channel fields (pc/src/ui_msdf.cpp) against the outline, without the game.
 *
 *   ui_msdf_probe FONTS_DIR     (pc/third_party/fonts)
 *
 * For every digit of the shipped fonts, the field as ui_text.c reads it (the channels' bilinear interpolation, their median, the
 * exact field's single channel from PC_MSDF_NEAR out) is sampled at four times the field's resolution and its inside / outside is
 * compared with the glyph rasterised at that resolution (stb_truetype's scanline fill: the outline's winding decides). A sample
 * away from the edge that disagrees is a speck. Alegreya's 6 and 9 draw their bowl's end across the stem (one contour that crosses
 * itself): msdfgen has no sign there and printed a speck on the stroke; pc_msdf_glyph stores the exact field where the two
 * disagree. Checked: no digit of any font has a speck; and with that check switched off (agree 1000 pixels) Alegreya's 6 and 9
 * do, so a test that cannot see the fault cannot pass. */
#include "ui_msdf.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function" /* (the library, whole: this probe uses a few of its functions) */
#include "imstb_truetype.h"
#pragma GCC diagnostic pop

namespace {
const int SDF_EM = 64, SDF_PAD = 16, UP = 4;
const float SDF_SCALE = 127.0f / SDF_PAD;

struct Field {
    int w = 0, h = 0, xoff = 0, yoff = 0;
    unsigned char *sdf = nullptr, *msdf = nullptr;
};

/* ui_text.c distance_at, field pixels, positive inside */
float distance_at(const Field& g, float x, float y)
{
    float fx = x - g.xoff - 0.5f, fy = -y - g.yoff - 0.5f;
    if (fx < 0 || fy < 0 || fx >= g.w - 1 || fy >= g.h - 1)
        return -1e4f;
    int ix = (int)fx, iy = (int)fy;
    float ax = fx - ix, ay = fy - iy;
    const unsigned char* p = g.sdf + iy * g.w + ix;
    if (!(p[0] | p[1] | p[g.w] | p[g.w + 1]))
        return -1e4f;
    float top = p[0] + (p[1] - p[0]) * ax, bottom = p[g.w] + (p[g.w + 1] - p[g.w]) * ax;
    float plain = (top + (bottom - top) * ay - 128.0f) / SDF_SCALE;
    const unsigned char *m = g.msdf + (iy * g.w + ix) * 3, *n = m + g.w * 3;
    float c[3];
    for (int k = 0; k < 3; k++) {
        float t = m[k] + (m[3 + k] - m[k]) * ax, b = n[k] + (n[3 + k] - n[k]) * ax;
        c[k] = t + (b - t) * ay;
    }
    float lo = fminf(c[0], c[1]), hi = fmaxf(c[0], c[1]);
    float median = (fmaxf(lo, fminf(hi, c[2])) - 128.0f) / SDF_SCALE;
    float away = fminf(fmaxf((-median - PC_MSDF_NEAR) / PC_MSDF_NEAR, 0.0f), 1.0f);
    return median + (plain - median) * away;
}

/* Samples (at UP x) whose inside / outside differs from the outline's, away from its edge; -1: the glyph is missing. */
long specks(const stbtt_fontinfo& info, int codepoint, float agree)
{
    float scale = stbtt_ScaleForMappingEmToPixels(&info, SDF_EM);
    int index = stbtt_FindGlyphIndex(&info, codepoint);
    Field g;
    g.sdf = stbtt_GetGlyphSDF(&info, scale, index, SDF_PAD, 128, SDF_SCALE, &g.w, &g.h, &g.xoff, &g.yoff);
    if (!index || !g.sdf)
        return -1;
    int ix0, iy0, ix1, iy1;
    stbtt_GetGlyphBitmapBoxSubpixel(&info, index, scale, scale, 0, 0, &ix0, &iy0, &ix1, &iy1);
    ix0 -= SDF_PAD, iy0 -= SDF_PAD, ix1 += SDF_PAD, iy1 += SDF_PAD;
    stbtt_vertex* v = nullptr;
    int count = stbtt_GetGlyphShape(&info, index, &v);
    g.msdf = pc_msdf_glyph((const pc_msdf_vertex*)v, count, scale, ix0, iy0, ix1, iy1, SDF_PAD, 128, SDF_SCALE, g.sdf, agree,
        2.0f * PC_MSDF_NEAR);
    stbtt_FreeShape(&info, v);
    if (!g.msdf)
        return -1;
    int bw, bh, bx, by;
    unsigned char* ref = stbtt_GetGlyphBitmapSubpixel(&info, scale * UP, scale * UP, 0, 0, index, &bw, &bh, &bx, &by);
    long bad = 0;
    for (int y = 0; y < g.h * UP; y++)
        for (int x = 0; x < g.w * UP; x++) {
            float gx = g.xoff + (x + 0.5f) / UP, gy = -(g.yoff + (y + 0.5f) / UP);
            float m = distance_at(g, gx, gy), plain = (float)0;
            {   /* (the exact field alone: where it is near zero the sample is at the edge and the raster's rounding decides) */
                float fx = gx - g.xoff - 0.5f, fy = -gy - g.yoff - 0.5f;
                if (fx < 0 || fy < 0 || fx >= g.w - 1 || fy >= g.h - 1)
                    continue;
                int ix = (int)fx, iy = (int)fy;
                float ax = fx - ix, ay = fy - iy;
                const unsigned char* p = g.sdf + iy * g.w + ix;
                float top = p[0] + (p[1] - p[0]) * ax, bottom = p[g.w] + (p[g.w + 1] - p[g.w]) * ax;
                plain = (top + (bottom - top) * ay - 128.0f) / SDF_SCALE;
            }
            if (fabsf(plain) < 0.75f)
                continue;
            int rx = (int)floorf(gx * UP) - bx, ry = (int)floorf(-gy * UP) - by;
            bool inside = rx >= 0 && ry >= 0 && rx < bw && ry < bh && ref[ry * bw + rx] >= 128;
            bad += (m > 0) != inside;
        }
    stbtt_FreeBitmap(ref, nullptr);
    stbtt_FreeSDF(g.sdf, nullptr);
    free(g.msdf);
    return bad;
}
}

int main(int argc, char** argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: ui_msdf_probe FONTS_DIR\n");
        return 2;
    }
    static const char* const fonts[] = { "Alegreya/Alegreya[wght].ttf", "AsapCondensed/AsapCondensed-Bold.ttf",
        "ChakraPetch/ChakraPetch-Bold.ttf", "PermanentMarker/PermanentMarker-Regular.ttf", "Marcellus/Marcellus-Regular.ttf" };
    int failures = 0;
    for (const char* name : fonts) {
        std::string path = std::string(argv[1]) + "/" + name;
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) {
            printf("FAIL: cannot open %s\n", path.c_str());
            return 1;
        }
        fseek(f, 0, SEEK_END);
        long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        std::vector<unsigned char> data((size_t)size);
        if (fread(data.data(), 1, data.size(), f) != data.size())
            return 1;
        fclose(f);
        stbtt_fontinfo info;
        if (!stbtt_InitFont(&info, data.data(), stbtt_GetFontOffsetForIndex(data.data(), 0))) {
            printf("FAIL: cannot read %s\n", name);
            return 1;
        }
        long worst = 0;
        int worst_digit = 0;
        for (int digit = 0; digit < 10; digit++) {
            long bad = specks(info, '0' + digit, PC_MSDF_AGREE);
            if (bad < 0 || bad > worst)
                worst = bad, worst_digit = digit;
        }
        bool ok = worst == 0;
        printf("%s %s: no digit has a speck (worst: %ld at %d)\n", ok ? "ok:  " : "FAIL:", name, worst, worst_digit);
        failures += !ok;
        if (name[0] == 'A' && name[1] == 'l') {  // Alegreya: the control
            for (int digit : { 6, 9 }) {
                long bad = specks(info, '0' + digit, 1000.0f);
                bool seen = bad > 20;
                printf("%s the check off, Alegreya's %d has a speck (%ld samples): the probe sees it\n", seen ? "ok:  " : "FAIL:", digit,
                    bad);
                failures += !seen;
            }
        }
    }
    printf("%s\n", failures ? "ui_msdf_probe: FAILED" : "ui_msdf_probe: all checks passed");
    return failures ? 1 : 0;
}
