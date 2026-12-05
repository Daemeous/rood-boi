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

static float sample_mask(const std::vector<Plane>& planes, int page, int x, int y)
{
    if (page < 0 || page >= (int)planes.size())
        return 0;
    const Plane& m = planes[page];
    if (x < 0 || y < 0 || x >= m.w || y >= m.h || m.v.size() < (size_t)m.w * m.h)
        return 0;
    return m.v[(size_t)y * m.w + x] / 255.0f;
}

static float own_mask(const Layer& l, const Page& pg, int page, int x, int y)
{
    float painted = sample_mask(l.mask, page, x, y);
    if (l.mask_source.type == prefab::Json::Null)
        return painted;
    return painted > 0 ? painted * (generated_coverage(l, pg, page, x, y) / 255.0f) : 0;
}

float effective_mask(const Stack& s, int layer, int page, int x, int y)
{
    if (layer < 0 || layer >= (int)s.layers.size() || page < 0 || page >= (int)s.pages.size())
        return 0;
    const Layer& l = s.layers[layer];
    if (l.mask_mode == MaskMode::subtract)
        return 0; /* a modifier of the layer below: it carries no coverage of its own */
    float m = own_mask(l, s.pages[page], page, x, y);
    if ((l.mask_mode == MaskMode::clip || l.mask_mode == MaskMode::intersect) && layer > 0)
        m *= effective_mask(s, layer - 1, page, x, y); /* the bottom layer has nothing to clip to: its mask stays */
    if (layer + 1 < (int)s.layers.size()) {
        const Layer& above = s.layers[layer + 1];
        if (above.mask_mode == MaskMode::subtract && above.visible)
            m *= 1 - clamp01(own_mask(above, s.pages[page], page, x, y) * above.opacity);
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

static uint32_t hash_text(const std::string& s)
{
    uint32_t h = 2166136261u; /* FNV-1a */
    for (unsigned char c : s)
        h = (h ^ c) * 16777619u;
    return h;
}
/* 0..1, the same for the same (seed, texel, attribute) on every machine. */
static float texel_hash(uint32_t seed, int x, int y, int a)
{
    uint32_t h = seed ^ (uint32_t)x * 0x9e3779b1u ^ (uint32_t)y * 0x85ebca6bu ^ (uint32_t)(a + 1) * 0xc2b2ae35u;
    h ^= h >> 16, h *= 0x7feb352du, h ^= h >> 15, h *= 0x846ca68bu, h ^= h >> 16;
    return (h >> 8) / 16777216.0f;
}

/* The layer's value of attribute `a` at texel (x, y) of the page: painted as painted; else the flat value, moved by the texture's
 * brightness and the noise where the attribute has a range (Layer::vary). */
static float layer_value(const Layer& l, int a, const Page& pg, int page, int x, int y, uint32_t seed)
{
    const AttrState& st = l.attr[a];
    const size_t i = (size_t)y * pg.w + x;
    if (page < (int)st.value.size() && page < (int)st.touched.size() && i < st.touched[page].v.size() &&
        i < st.value[page].v.size() && st.touched[page].v[i])
        return st.value[page].v[i] / 255.0f;
    float v = st.flat;
    if (!st.ranged || (l.vary <= 0 && l.noise <= 0))
        return v;
    if (l.vary > 0) {
        float t = pg.luma.v.size() > i ? pg.luma.v[i] / 255.0f : 0.5f;
        if (st.dir < 0)
            t = 1 - t;
        v += (st.lo + (st.hi - st.lo) * t - v) * clamp01(l.vary);
    }
    if (l.noise > 0)
        v += (texel_hash(seed, x, y, a) * 2 - 1) * clamp01(l.noise) * fabsf(st.hi - st.lo) * 0.5f;
    return v;
}

float blend_mask_source(Blend mode, float below, float value, float weight)
{
    // Use ordinary 0..1 arithmetic (height's add/subtract use a neutral offset).
    return below + weight * (blend(mode, Attr::roughness, below, value) - below);
}

uint8_t generated_coverage(const Layer& layer, const Page& pg, int page, int x, int y)
{
    if (x < 0 || y < 0 || x >= pg.w || y >= pg.h)
        return 0;
    constexpr int height_attr = (int)Attr::height;
    float height = -1;
    float value = 0;
    for (const auto& source : layer.generated_sources) {
        float sample = sample_mask(*source.planes, page, x, y);
        if (source.height != MaskHeight::none && layer.attr[height_attr].set) {
            if (height < 0)
                height = clamp01(layer_value(layer, height_attr, pg, page, x, y, hash_text(pg.texture_key)));
            sample *= source.height == MaskHeight::height ? height : 1-height;
        }
        const Blend mode = &source == layer.generated_sources.data() ? Blend::normal : source.blend;
        value = blend_mask_source(mode, value, sample, source.weight);
    }
    return to_byte(value);
}

void evaluate_rect(const Stack& s, int page, Rect r, Result& inout)
{
    if (page < 0 || page >= (int)s.pages.size())
        return;
    const Page& pg = s.pages[page];
    const uint32_t seed = hash_text(pg.texture_key);
    for (int a = 0; a < ATTRS; a++)
        if (!sized(inout.attr[a], pg.w, pg.h, 1))
            inout.attr[a] = pg.base[a];
    if (!sized(inout.emissive_rgb, pg.w, pg.h, 3))
        inout.emissive_rgb = pg.base_emissive_rgb;
    for (Plane* p : { &inout.detail, &inout.detail_cover })
        if (!sized(*p, pg.w, pg.h, 1))
            p->w = pg.w, p->h = pg.h, p->v.assign((size_t)pg.w * pg.h, 0);
    int x0 = std::max(r.x, 0), y0 = std::max(r.y, 0), x1 = std::min(r.x + r.w, pg.w), y1 = std::min(r.y + r.h, pg.h);
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            size_t i = (size_t)y * pg.w + x;
            float value[ATTRS], rgb[3];
            bool untouched[ATTRS], colour_moved = false;
            int detail_id = 0;
            float detail_cover = 0;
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
                if (l.detail_id > 0) {
                    if (cov >= detail_cover)
                        detail_id = l.detail_id, detail_cover = cov;
                } else if (detail_cover > 0 && (l.attr[(int)Attr::roughness].set || l.attr[(int)Attr::metal].set))
                    detail_cover *= 1 - cov;
                for (int a = 0; a < ATTRS; a++) {
                    if (!l.attr[a].set)
                        continue;
                    float v = clamp01(layer_value(l, a, pg, page, x, y, seed));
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
            {
                uint8_t cover = to_byte(detail_cover);
                inout.detail.v[i] = cover ? (uint8_t)detail_id : 0, inout.detail_cover.v[i] = cover ? cover : 0;
            }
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
