// The material layer stack's evaluation (material_stack.h).
#include "material_stack.h"

#include <math.h>
#include <algorithm>

namespace mstack {

static float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static const float FLAT_HEIGHT = 128 / 255.0f;

float blend(Blend b, Attr a, float below, float value)
{
    float r = value;
    switch (b) {
    case Blend::normal: r = value; break;
    case Blend::add: r = a == Attr::height ? below + (value - FLAT_HEIGHT) : below + value; break;
    case Blend::subtract: r = a == Attr::height ? below - (value - FLAT_HEIGHT) : below - value; break;
    case Blend::multiply: r = below * value; break;
    case Blend::screen: r = 1 - (1 - below) * (1 - value); break;
    case Blend::max: r = std::max(below, value); break;
    case Blend::min: r = std::min(below, value); break;
    }
    return clamp01(r);
}

static float own_mask(const Layer& l, int page, int x, int y)
{
    if (page < 0 || page >= (int)l.mask.size())
        return 0;
    const Plane& m = l.mask[page];
    if (x < 0 || y < 0 || x >= m.w || y >= m.h || m.v.size() < (size_t)m.w * m.h)
        return 0;
    return m.v[(size_t)y * m.w + x] / 255.0f;
}

float effective_mask(const Stack& s, int layer, int page, int x, int y)
{
    if (layer < 0 || layer >= (int)s.layers.size())
        return 0;
    const Layer& l = s.layers[layer];
    if (l.mask_mode == MaskMode::subtract)
        return 0; /* a modifier of the layer below: it carries no coverage of its own */
    float m = own_mask(l, page, x, y);
    if ((l.mask_mode == MaskMode::clip || l.mask_mode == MaskMode::intersect) && layer > 0)
        m *= effective_mask(s, layer - 1, page, x, y); /* the bottom layer has nothing to clip to: its mask stays */
    if (layer + 1 < (int)s.layers.size()) {
        const Layer& above = s.layers[layer + 1];
        if (above.mask_mode == MaskMode::subtract && above.visible)
            m *= 1 - clamp01(own_mask(above, page, x, y) * above.opacity);
    }
    return m;
}

static uint8_t to_byte(float v) { return (uint8_t)lroundf(clamp01(v) * 255); }

static void fill_from_game(const Page& pg, Result& r)
{
    for (int a = 0; a < ATTRS; a++)
        r.attr[a] = pg.base[a];
    r.emissive_rgb = pg.base_emissive_rgb;
}

static bool sized(const Plane& p, int w, int h, int channels)
{
    return p.w == w && p.h == h && p.v.size() == (size_t)w * h * channels;
}

static float layer_value(const AttrState& a, int page, size_t i)
{
    if (page < (int)a.value.size() && page < (int)a.touched.size() && i < a.touched[page].v.size() &&
        i < a.value[page].v.size() && a.touched[page].v[i])
        return a.value[page].v[i] / 255.0f;
    return a.flat;
}

void evaluate_rect(const Stack& s, int page, Rect r, Result& inout)
{
    if (page < 0 || page >= (int)s.pages.size())
        return;
    const Page& pg = s.pages[page];
    for (int a = 0; a < ATTRS; a++)
        if (!sized(inout.attr[a], pg.w, pg.h, 1))
            inout.attr[a] = pg.base[a];
    if (!sized(inout.emissive_rgb, pg.w, pg.h, 3))
        inout.emissive_rgb = pg.base_emissive_rgb;
    int x0 = std::max(r.x, 0), y0 = std::max(r.y, 0), x1 = std::min(r.x + r.w, pg.w), y1 = std::min(r.y + r.h, pg.h);
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            size_t i = (size_t)y * pg.w + x;
            float value[ATTRS], rgb[3];
            bool untouched[ATTRS], colour_moved = false;
            for (int a = 0; a < ATTRS; a++) {
                value[a] = pg.base[a].v.size() > i ? pg.base[a].v[i] / 255.0f : 0;
                untouched[a] = true;
            }
            for (int c = 0; c < 3; c++)
                rgb[c] = pg.base_emissive_rgb.v.size() > i * 3 + 2 ? pg.base_emissive_rgb.v[i * 3 + c] / 255.0f : 0;
            for (int li = 0; li < (int)s.layers.size(); li++) {
                const Layer& l = s.layers[li];
                if (!l.visible || l.mask_mode == MaskMode::subtract)
                    continue;
                float m = effective_mask(s, li, page, x, y);
                float cov = clamp01(m * l.opacity);
                if (cov <= 0)
                    continue;
                for (int a = 0; a < ATTRS; a++) {
                    if (!l.attr[a].set)
                        continue;
                    float v = clamp01(layer_value(l.attr[a], page, i));
                    value[a] += (blend(l.blend, (Attr)a, value[a], v) - value[a]) * cov;
                    untouched[a] = false;
                }
                if (l.attr[(int)Attr::emissive].set) {
                    for (int c = 0; c < 3; c++)
                        rgb[c] += (clamp01(l.emissive_rgb[c]) - rgb[c]) * cov;
                    colour_moved = true;
                }
            }
            for (int a = 0; a < ATTRS; a++)
                if (!untouched[a]) /* a texel no layer reached keeps the game's byte exactly */
                    inout.attr[a].v[i] = to_byte(value[a]);
                else
                    inout.attr[a].v[i] = pg.base[a].v.size() > i ? pg.base[a].v[i] : 0;
            for (int c = 0; c < 3; c++)
                inout.emissive_rgb.v[i * 3 + c] = colour_moved ? to_byte(rgb[c])
                    : pg.base_emissive_rgb.v.size() > i * 3 + 2 ? pg.base_emissive_rgb.v[i * 3 + c] : 0;
        }
}

Result evaluate(const Stack& s, int page)
{
    Result r;
    if (page < 0 || page >= (int)s.pages.size())
        return r;
    const Page& pg = s.pages[page];
    fill_from_game(pg, r);
    evaluate_rect(s, page, { 0, 0, pg.w, pg.h }, r);
    return r;
}

} // namespace mstack
