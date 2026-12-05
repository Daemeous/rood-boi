// The material layer stack: evaluation (material_stack.cpp) and its file (material_stack_io.cpp), without the game.
#include "material_stack.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <filesystem>
#include <random>
#include <string>

using namespace mstack;
namespace fs = std::filesystem;

static const int W = 8, H = 4;

static Plane plane(int w, int h, uint8_t fill)
{
    Plane p;
    p.w = w, p.h = h, p.v.assign((size_t)w * h, fill);
    return p;
}
static Plane random_plane(int w, int h, int channels, std::mt19937& rng)
{
    Plane p;
    p.w = w, p.h = h, p.v.resize((size_t)w * h * channels);
    for (auto& b : p.v)
        b = (uint8_t)rng();
    return p;
}
/* A stack of one page with a random game layer. */
static Stack make_stack(int pages = 1, uint32_t seed = 1)
{
    std::mt19937 rng(seed);
    Stack s;
    s.model_key = "0123456789", s.model_legacy = "12";
    for (int p = 0; p < pages; p++) {
        Page pg;
        pg.label = "m0123456789_p" + std::to_string(17 + p) + "_c14517", pg.texture_key = "abcdef012" + std::to_string(p);
        pg.w = W, pg.h = H;
        for (int a = 0; a < ATTRS; a++)
            pg.base[a] = random_plane(W, H, 1, rng);
        pg.base_emissive_rgb = random_plane(W, H, 3, rng);
        s.pages.push_back(pg);
    }
    return s;
}
static Layer make_layer(const Stack& s, const char* name)
{
    Layer l;
    l.name = name, l.id_colour = 0xff8800;
    for (auto& pg : s.pages) {
        l.mask.push_back(plane(pg.w, pg.h, 0));
        for (auto& a : l.attr) {
            a.value.push_back(plane(pg.w, pg.h, 0));
            a.touched.push_back(plane(pg.w, pg.h, 0));
        }
    }
    return l;
}
static void set_attr(Layer& l, Attr a, float flat)
{
    l.attr[(int)a].set = true, l.attr[(int)a].flat = flat;
}
static void fill_mask(Layer& l, int page, int x0, int x1, uint8_t v)
{
    for (int y = 0; y < l.mask[page].h; y++)
        for (int x = x0; x < x1; x++)
            l.mask[page].v[(size_t)y * l.mask[page].w + x] = v;
}
static int near(int a, int b, int tol) { return abs(a - b) <= tol; }

static bool same_plane(const Plane& a, const Plane& b) { return a.w == b.w && a.h == b.h && a.v == b.v; }
static bool same_planes(const std::vector<Plane>& a, const std::vector<Plane>& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); i++)
        if (!same_plane(a[i], b[i]))
            return false;
    return true;
}
static bool same_stack(const Stack& a, const Stack& b)
{
    if (a.model_key != b.model_key || a.model_legacy != b.model_legacy || a.pages.size() != b.pages.size() ||
        a.layers.size() != b.layers.size())
        return false;
    for (size_t i = 0; i < a.pages.size(); i++) {
        auto &p = a.pages[i], &q = b.pages[i];
        if (p.label != q.label || p.texture_key != q.texture_key || p.w != q.w || p.h != q.h ||
            !same_plane(p.base_emissive_rgb, q.base_emissive_rgb))
            return false;
        for (int k = 0; k < ATTRS; k++)
            if (!same_plane(p.base[k], q.base[k]))
                return false;
    }
    for (size_t i = 0; i < a.layers.size(); i++) {
        auto &l = a.layers[i], &m = b.layers[i];
        if (l.name != m.name || l.id_colour != m.id_colour || l.visible != m.visible || l.opacity != m.opacity ||
            l.blend != m.blend || l.mask_mode != m.mask_mode || !same_planes(l.mask, m.mask) ||
            memcmp(l.emissive_rgb, m.emissive_rgb, sizeof l.emissive_rgb))
            return false;
        for (int k = 0; k < ATTRS; k++)
            if (l.attr[k].set != m.attr[k].set || l.attr[k].flat != m.attr[k].flat ||
                !same_planes(l.attr[k].value, m.attr[k].value) || !same_planes(l.attr[k].touched, m.attr[k].touched))
                return false;
    }
    return true;
}

static void expect_identity(const Stack& s)
{
    Result r = evaluate(s, 0);
    for (int a = 0; a < ATTRS; a++)
        assert(same_plane(r.attr[a], s.pages[0].base[a]));
    assert(same_plane(r.emissive_rgb, s.pages[0].base_emissive_rgb));
}

static void empty_stack_is_identity()
{
    Stack s = make_stack();
    expect_identity(s);
    Layer hidden = make_layer(s, "hidden");
    hidden.visible = false;
    for (int a = 0; a < ATTRS; a++)
        set_attr(hidden, (Attr)a, 1);
    fill_mask(hidden, 0, 0, W, 255);
    s.layers.push_back(hidden);
    expect_identity(s);
    /* A visible layer that sets nothing, and one with no coverage, also change nothing. */
    s.layers.push_back(make_layer(s, "nothing"));
    s.layers.back().visible = true;
    fill_mask(s.layers.back(), 0, 0, W, 255);
    Layer uncovered = make_layer(s, "uncovered");
    for (int a = 0; a < ATTRS; a++)
        set_attr(uncovered, (Attr)a, 0.3f);
    s.layers.push_back(uncovered);
    expect_identity(s);
}

static void normal_full_coverage_sets_flat()
{
    Stack s = make_stack();
    Layer l = make_layer(s, "steel");
    fill_mask(l, 0, 0, W, 255);
    set_attr(l, Attr::metal, 1.0f);
    s.layers.push_back(l);
    Result r = evaluate(s, 0);
    for (size_t i = 0; i < r.attr[(int)Attr::metal].v.size(); i++) {
        assert(r.attr[(int)Attr::metal].v[i] == 255);
        assert(r.attr[(int)Attr::roughness].v[i] == s.pages[0].base[(int)Attr::roughness].v[i]);
        assert(r.attr[(int)Attr::height].v[i] == s.pages[0].base[(int)Attr::height].v[i]);
    }
    assert(same_plane(r.emissive_rgb, s.pages[0].base_emissive_rgb));
}

static void partial_coverage_clamps()
{
    const uint8_t bases[] = { 0, 128, 255 };
    const float values[] = { 0, 1 };
    const uint8_t masks[] = { 128, 1 };
    for (int a = 0; a < ATTRS; a++)
        for (int b = 0; b <= (int)Blend::min; b++)
            for (uint8_t base : bases)
                for (float value : values)
                    for (uint8_t mask : masks) {
                        Stack s = make_stack();
                        for (auto& pl : s.pages[0].base[a].v)
                            pl = base;
                        Layer l = make_layer(s, "x");
                        l.blend = (Blend)b;
                        set_attr(l, (Attr)a, value);
                        fill_mask(l, 0, 0, W, mask);
                        s.layers.push_back(l);
                        Result r = evaluate(s, 0);
                        for (uint8_t out : r.attr[a].v) {
                            /* In range, and never further from the base than full coverage would be. */
                            Stack full = s;
                            fill_mask(full.layers[0], 0, 0, W, 255);
                            uint8_t at_full = evaluate(full, 0).attr[a].v[0];
                            int lo = std::min<int>(base, at_full), hi = std::max<int>(base, at_full);
                            assert(out >= lo - 1 && out <= hi + 1);
                        }
                    }
    /* Normal at mask 128 of base 0 and value 1 is 128 (+-1). */
    Stack s = make_stack();
    for (auto& v : s.pages[0].base[(int)Attr::metal].v)
        v = 0;
    Layer l = make_layer(s, "x");
    set_attr(l, Attr::metal, 1);
    fill_mask(l, 0, 0, W, 128);
    s.layers.push_back(l);
    assert(near(evaluate(s, 0).attr[(int)Attr::metal].v[0], 128, 1));
    /* The blend function itself, out of range inputs and every mode, stays in 0..1. */
    for (int b = 0; b <= (int)Blend::min; b++)
        for (int a = 0; a < ATTRS; a++)
            for (float below : { 0.f, .5f, 1.f })
                for (float value : { 0.f, 1.f }) {
                    float r = blend((Blend)b, (Attr)a, below, value);
                    assert(r >= 0 && r <= 1);
                }
}

static void height_add_is_offset_from_flat()
{
    Stack s = make_stack();
    for (auto& v : s.pages[0].base[(int)Attr::height].v)
        v = 128;
    Layer l = make_layer(s, "bump");
    l.blend = Blend::add;
    set_attr(l, Attr::height, 0.6f);
    fill_mask(l, 0, 0, W, 255);
    s.layers.push_back(l);
    int expect = 128 + (int)lroundf(0.6f * 255 - 128);
    assert(near(evaluate(s, 0).attr[(int)Attr::height].v[0], expect, 1));
    /* A value of exactly flat adds nothing. */
    s.layers[0].attr[(int)Attr::height].flat = 128 / 255.f;
    assert(evaluate(s, 0).attr[(int)Attr::height].v[0] == 128);
    /* Subtract takes the offset away. */
    s.layers[0].blend = Blend::subtract, s.layers[0].attr[(int)Attr::height].flat = 0.6f;
    assert(near(evaluate(s, 0).attr[(int)Attr::height].v[0], 128 - (int)lroundf(0.6f * 255 - 128), 1));
    /* Multiply acts on the 0..1 value, not the offset. */
    s.layers[0].blend = Blend::multiply, s.layers[0].attr[(int)Attr::height].flat = 0.5f;
    assert(near(evaluate(s, 0).attr[(int)Attr::height].v[0], (int)lroundf(128 / 255.f * 0.5f * 255), 1));
}

static void clip_limits_to_below()
{
    for (MaskMode mode : { MaskMode::clip, MaskMode::intersect }) {
        Stack s = make_stack();
        for (auto& v : s.pages[0].base[(int)Attr::metal].v)
            v = 0;
        Layer below = make_layer(s, "below");
        fill_mask(below, 0, 0, W / 2, 255);
        Layer scuffs = make_layer(s, "scuffs");
        scuffs.mask_mode = mode;
        fill_mask(scuffs, 0, 0, W, 255);
        set_attr(scuffs, Attr::metal, 1);
        s.layers = { below, scuffs };
        Result r = evaluate(s, 0);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                assert(r.attr[(int)Attr::metal].v[(size_t)y * W + x] == (x < W / 2 ? 255 : 0));
        assert(effective_mask(s, 1, 0, 0, 0) == 1.0f && effective_mask(s, 1, 0, W - 1, 0) == 0.0f);
    }
}

static void subtract_cuts_below()
{
    Stack s = make_stack();
    for (auto& v : s.pages[0].base[(int)Attr::metal].v)
        v = 0;
    for (auto& v : s.pages[0].base[(int)Attr::roughness].v)
        v = 255;
    Layer below = make_layer(s, "steel");
    fill_mask(below, 0, 0, W, 255);
    set_attr(below, Attr::metal, 1);
    Layer cut = make_layer(s, "cutout");
    cut.mask_mode = MaskMode::subtract;
    fill_mask(cut, 0, 0, W / 2, 255);
    set_attr(cut, Attr::metal, 0); /* its own values must never appear */
    set_attr(cut, Attr::roughness, 0);
    s.layers = { below, cut };
    assert(effective_mask(s, 0, 0, 0, 0) == 0.0f && effective_mask(s, 0, 0, W - 1, 0) == 1.0f);
    assert(effective_mask(s, 1, 0, 0, 0) == 0.0f && effective_mask(s, 1, 0, W - 1, 0) == 0.0f);
    Result r = evaluate(s, 0);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            assert(r.attr[(int)Attr::metal].v[(size_t)y * W + x] == (x < W / 2 ? 0 : 255));
            assert(r.attr[(int)Attr::roughness].v[(size_t)y * W + x] == 255);
        }
    /* A hidden cutout cuts nothing. */
    s.layers[1].visible = false;
    assert(effective_mask(s, 0, 0, 0, 0) == 1.0f);
}

static void painted_overrides_flat()
{
    Stack s = make_stack();
    Layer l = make_layer(s, "paint");
    fill_mask(l, 0, 0, W, 255);
    set_attr(l, Attr::roughness, 0.2f);
    auto& a = l.attr[(int)Attr::roughness];
    a.touched[0].v[1] = 255, a.value[0].v[1] = 230;
    a.touched[0].v[10] = 255, a.value[0].v[10] = 230;
    a.value[0].v[5] = 99; /* a value under an untouched texel is ignored */
    s.layers.push_back(l);
    Result r = evaluate(s, 0);
    for (size_t i = 0; i < r.attr[(int)Attr::roughness].v.size(); i++)
        assert(r.attr[(int)Attr::roughness].v[i] == (i == 1 || i == 10 ? 230 : 51));
}

static void emissive_colours_blend_by_coverage()
{
    Stack s = make_stack();
    Layer blue = make_layer(s, "gem"), red = make_layer(s, "rune");
    fill_mask(blue, 0, 0, W * 3 / 4, 255);
    fill_mask(red, 0, W / 4, W, 255);
    red.opacity = 0.5f;
    blue.emissive_rgb[0] = 0, blue.emissive_rgb[1] = 0, blue.emissive_rgb[2] = 1;
    red.emissive_rgb[0] = 1, red.emissive_rgb[1] = 0, red.emissive_rgb[2] = 0;
    set_attr(blue, Attr::emissive, 1), set_attr(red, Attr::emissive, 1);
    s.layers = { blue, red };
    Result r = evaluate(s, 0);
    const Page& pg = s.pages[0];
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            size_t i = (size_t)y * W + x;
            const uint8_t* got = &r.emissive_rgb.v[i * 3];
            const uint8_t* base = &pg.base_emissive_rgb.v[i * 3];
            bool in_blue = x < W * 3 / 4, in_red = x >= W / 4;
            if (!in_blue && !in_red) {
                assert(!memcmp(got, base, 3));
                assert(r.attr[(int)Attr::emissive].v[i] == pg.base[(int)Attr::emissive].v[i]);
            } else if (in_blue && in_red) { /* mix(blue, red, 0.5) */
                assert(near(got[0], 128, 1) && got[1] == 0 && near(got[2], 128, 1));
                assert(r.attr[(int)Attr::emissive].v[i] == (uint8_t)lroundf(pg.base[(int)Attr::emissive].v[i] +
                           (255 - pg.base[(int)Attr::emissive].v[i]) * 0.5f) ||
                    r.attr[(int)Attr::emissive].v[i] == 255);
            } else if (in_blue) {
                assert(got[0] == 0 && got[1] == 0 && got[2] == 255 && r.attr[(int)Attr::emissive].v[i] == 255);
            } else {
                assert(near(got[0], (int)lroundf(base[0] + (255 - base[0]) * 0.5f), 1));
                assert(near(got[1], (int)lroundf(base[1] * 0.5f), 1));
            }
        }
}

static void evaluate_rect_matches_full()
{
    Stack s = make_stack();
    Layer l = make_layer(s, "a");
    fill_mask(l, 0, 0, W, 200);
    set_attr(l, Attr::metal, 0.9f), set_attr(l, Attr::emissive, 0.7f);
    l.blend = Blend::screen;
    s.layers.push_back(l);
    Result full = evaluate(s, 0);
    Result part = evaluate(make_stack(), 0); /* the game layer */
    evaluate_rect(s, 0, { 2, 1, 3, 2 }, part);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            bool inside = x >= 2 && x < 5 && y >= 1 && y < 3;
            for (int a = 0; a < ATTRS; a++)
                assert((part.attr[a].v[(size_t)y * W + x] == full.attr[a].v[(size_t)y * W + x]) == (inside || a == (int)Attr::roughness ||
                           a == (int)Attr::height));
        }
}

/* ---- the file ---- */

static Stack rich_stack()
{
    Stack s = make_stack(2, 7);
    std::mt19937 rng(3);
    for (int i = 0; i < 3; i++) {
        Layer l = make_layer(s, i == 1 ? "worn \"steel\" \xc3\xa9" : "layer");
        l.id_colour = 0x102030u * (i + 1) & 0xffffff;
        l.visible = i != 2, l.opacity = i == 0 ? 1.0f : 0.37f;
        l.blend = (Blend)(i * 2), l.mask_mode = (MaskMode)i;
        l.emissive_rgb[0] = 0.25f, l.emissive_rgb[1] = 0.5f, l.emissive_rgb[2] = 0.75f;
        for (size_t p = 0; p < s.pages.size(); p++) {
            l.mask[p] = random_plane(W, H, 1, rng);
            for (int a = 0; a < ATTRS; a++) {
                l.attr[a].value[p] = random_plane(W, H, 1, rng);
                l.attr[a].touched[p] = random_plane(W, H, 1, rng);
                for (auto& t : l.attr[a].touched[p].v)
                    t = t & 1 ? 255 : 0;
            }
        }
        set_attr(l, Attr::metal, 0.5f), set_attr(l, Attr::roughness, 0.25f);
        l.attr[(int)Attr::height].set = i > 0;
        s.layers.push_back(l);
    }
    return s;
}

static std::string temp_root()
{
    static std::string root;
    if (root.empty()) {
        root = (fs::temp_directory_path() / ("material_stack_test_" + std::to_string(rand()) + "_" + std::to_string((long)&root))).string();
        fs::create_directories(root);
        setenv("ROOD_PAINT_STACKS", (root + "/user").c_str(), 1);
        setenv("ROOD_SHIPPED_STACKS", (root + "/shipped").c_str(), 1); /* (shipped stacks: <that>/<id>/) */
    }
    return root;
}

static void save_load_round_trip()
{
    temp_root();
    Stack s = rich_stack();
    std::string error;
    assert(save(s, &error));
    assert(stack_dir(s.model_key).find(s.model_key) != std::string::npos);
    assert(fs::exists(stack_dir(s.model_key) + "/stack.json"));
    Stack back;
    assert(load(s.model_key, &back, &error));
    assert(same_stack(s, back));
    auto keys = list_stacks();
    assert(keys.size() == 1 && keys[0] == s.model_key);
    /* Saving fewer layers leaves no stale layer images behind. */
    s.layers.pop_back();
    assert(save(s, &error));
    Stack fewer;
    assert(load(s.model_key, &fewer, &error));
    assert(same_stack(s, fewer));
    for (auto& e : fs::directory_iterator(stack_dir(s.model_key)))
        assert(e.path().filename().string().rfind("L2_", 0) != 0);
    Stack none;
    assert(!load("ffffffffff", &none, &error) && !error.empty());
}

/* Vary by texture: a flat layer with a range follows the page's brightness, the noise is fixed per texel, and a layer without a range is flat. */
static void vary_by_texture()
{
    Stack s = make_stack();
    Page& pg = s.pages[0];
    pg.luma = plane(W, H, 0);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            pg.luma.v[(size_t)y * W + x] = (uint8_t)(x * 255 / (W - 1)); /* dark on the left, bright on the right */
    Layer l = make_layer(s, "worn");
    fill_mask(l, 0, 0, W, 255);
    set_attr(l, Attr::metal, 0.8f), set_attr(l, Attr::roughness, 0.5f);
    s.layers.push_back(l);
    Result flat = evaluate(s, 0);
    for (size_t i = 0; i < (size_t)W * H; i++)
        assert(near(flat.attr[(int)Attr::metal].v[i], 204, 1) && near(flat.attr[(int)Attr::roughness].v[i], 128, 1)); /* no range: flat as ever */
    Layer& w = s.layers[0];
    w.attr[(int)Attr::metal].ranged = true, w.attr[(int)Attr::metal].lo = 0.5f, w.attr[(int)Attr::metal].hi = 0.9f;
    w.attr[(int)Attr::roughness].ranged = true, w.attr[(int)Attr::roughness].lo = 0.3f, w.attr[(int)Attr::roughness].hi = 0.7f;
    w.attr[(int)Attr::roughness].dir = -1;
    Result same = evaluate(s, 0);
    assert(same_plane(same.attr[(int)Attr::metal], flat.attr[(int)Attr::metal])); /* vary 0, noise 0: still flat */
    w.vary = 1;
    Result v = evaluate(s, 0);
    const Plane& m = v.attr[(int)Attr::metal];
    const Plane& r = v.attr[(int)Attr::roughness];
    assert(near(m.v[0], 128, 1) && near(m.v[W - 1], 230, 1));       /* dark -> lo, bright -> hi */
    assert(near(r.v[0], 179, 1) && near(r.v[W - 1], 77, 1));        /* dir -1: dark -> rougher */
    assert(m.v[2] < m.v[5] && r.v[2] > r.v[5]);
    w.vary = 0.5f;
    assert(near(evaluate(s, 0).attr[(int)Attr::metal].v[0], (204 + 128) / 2, 1));
    w.vary = 0, w.noise = 1;
    Result n1 = evaluate(s, 0), n2 = evaluate(s, 0);
    assert(same_plane(n1.attr[(int)Attr::metal], n2.attr[(int)Attr::metal]));
    assert(!same_plane(n1.attr[(int)Attr::metal], flat.attr[(int)Attr::metal]));
    for (size_t i = 0; i < (size_t)W * H; i++)
        assert(near(n1.attr[(int)Attr::metal].v[i], 204, 51)); /* +- noise x width / 2 = 0.2 */
    /* the same texture key gives the same scatter; another one does not */
    s.pages[0].texture_key = "other";
    assert(!same_plane(evaluate(s, 0).attr[(int)Attr::metal], n1.attr[(int)Attr::metal]));
    /* the file: a layer with variation round-trips; a format 1 file (no variation) loads and stays flat */
    temp_root();
    w.vary = 0.7f, w.noise = 0.2f;
    std::string error;
    assert(save(s, &error));
    Stack back;
    assert(load(s.model_key, &back, &error));
    const Layer& b = back.layers[0];
    assert(b.vary == w.vary && b.noise == w.noise && b.attr[(int)Attr::metal].ranged && b.attr[(int)Attr::metal].lo == 0.5f &&
           b.attr[(int)Attr::metal].hi == 0.9f && b.attr[(int)Attr::roughness].dir == -1 && !b.attr[(int)Attr::height].ranged);
    s.layers[0] = make_layer(s, "plain");
    set_attr(s.layers[0], Attr::metal, 0.4f);
    assert(save(s, &error));
    Stack plain;
    assert(load(s.model_key, &plain, &error));
    assert(plain.layers[0].vary == 0 && !plain.layers[0].attr[(int)Attr::metal].ranged);
}

static void save_is_atomic()
{
    temp_root();
    Stack s = rich_stack();
    s.model_key = "00000000aa";
    std::string error;
    assert(save(s, &error));
    std::string json_before;
    {
        FILE* f = fopen((stack_dir(s.model_key) + "/stack.json").c_str(), "rb");
        assert(f);
        char buf[65536];
        json_before.assign(buf, fread(buf, 1, sizeof buf, f));
        fclose(f);
    }
    /* Make the folder unwritable; a changed stack then fails to save and the old one stays whole. */
    fs::permissions(stack_dir(s.model_key), fs::perms::owner_read | fs::perms::owner_exec, fs::perm_options::replace);
    Stack changed = s;
    changed.layers[0].name = "changed";
    changed.layers[0].mask[0].v[0] ^= 0xff;
    std::string failure;
    bool wrote = save(changed, &failure);
    fs::permissions(stack_dir(s.model_key), fs::perms::owner_all, fs::perm_options::replace);
    if (wrote) {
        printf("save_is_atomic: the folder was writable anyway (running with all rights); skipped\n");
        return;
    }
    assert(!failure.empty());
    Stack back;
    assert(load(s.model_key, &back, &error));
    assert(same_stack(s, back));
    FILE* f = fopen((stack_dir(s.model_key) + "/stack.json").c_str(), "rb");
    char buf[65536];
    std::string json_after(buf, fread(buf, 1, sizeof buf, f));
    fclose(f);
    assert(json_after == json_before);
    for (auto& e : fs::directory_iterator(stack_dir(s.model_key)))
        assert(e.path().extension() != ".tmp");
}

/* A zlib PNG made elsewhere (dynamic Huffman blocks, 32 x 16 grey): the reader is not limited to this file's own stored blocks. */
static const uint8_t ZLIB_PNG[] = {
    0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,
    0x00,0x00,0x00,0x20,0x00,0x00,0x00,0x10,0x08,0x00,0x00,0x00,0x00,0x52,0x6b,0x22,
    0x85,0x00,0x00,0x01,0x17,0x49,0x44,0x41,0x54,0x78,0xda,0x2d,0x51,0x5f,0x67,0x03,
    0x71,0x10,0x9c,0xa7,0xd0,0x11,0x42,0xc8,0x53,0x29,0x21,0xab,0x94,0x12,0x4a,0x09,
    0x47,0x9e,0x42,0x28,0xa1,0xaf,0xa5,0xdf,0x77,0xbf,0xd5,0x74,0x66,0xaf,0xe7,0xee,
    0xdc,0x6f,0x77,0x76,0xe7,0xcf,0x81,0xbd,0x41,0x11,0x40,0x17,0xf5,0x0a,0x82,0x22,
    0xe4,0x73,0xf9,0x01,0xd3,0x61,0x73,0xb7,0xd6,0xdb,0x0d,0xbf,0x7d,0xa7,0x58,0x8d,
    0x0a,0x6a,0xea,0x7b,0xf9,0x55,0x39,0xb8,0x7e,0xe9,0x2b,0x2b,0x38,0x19,0xe7,0xd5,
    0xfe,0xdc,0x65,0x22,0xe0,0x4c,0x7c,0x6a,0xe6,0x87,0x66,0xaa,0xfe,0x92,0x81,0xa6,
    0x28,0xbc,0x55,0x59,0xcb,0x74,0xf5,0x70,0x3f,0x20,0x6e,0x9e,0xb6,0x3d,0xac,0x47,
    0xba,0xe7,0x5a,0x2d,0xd9,0xc0,0x47,0x37,0x4d,0x6c,0x25,0xdd,0x3b,0x1c,0x0c,0xa8,
    0xb0,0x9e,0xc5,0x8b,0x95,0x78,0x1b,0xb1,0xda,0x8b,0x8a,0xe2,0x01,0x2a,0xc3,0xb3,
    0xa1,0x45,0xe1,0xd6,0x78,0x18,0xf7,0xf3,0x6b,0x85,0x0d,0x69,0xdf,0x96,0xa7,0x0c,
    0xf8,0x84,0xbe,0x1a,0x25,0x99,0xc6,0x62,0x32,0xe5,0x88,0x10,0xd6,0x18,0xad,0x64,
    0x63,0xcb,0xf7,0x2f,0xd7,0x63,0x8b,0x01,0xd4,0x7e,0x52,0x3b,0x35,0xdf,0x23,0x29,
    0x87,0x7b,0xe1,0xdb,0x9a,0x0c,0x55,0x69,0xb0,0xc8,0x4a,0x6f,0xf8,0xa8,0x5e,0xa0,
    0xdb,0x7f,0xcc,0x61,0xd4,0x9a,0xe7,0x9a,0xd2,0x84,0xbd,0x84,0x78,0x0d,0x28,0xff,
    0x68,0x76,0x12,0xcf,0x3c,0x9e,0x3c,0x74,0x26,0xb9,0xc4,0xb3,0x66,0x3e,0xd7,0xc6,
    0x1a,0x8d,0xc2,0x0b,0x4e,0x9a,0x40,0x63,0x5f,0x6d,0xc7,0xb6,0x62,0x10,0xd5,0x5b,
    0xac,0x7f,0x78,0x78,0x83,0xb5,0x61,0x79,0x75,0x78,0xfe,0x00,0x61,0x5a,0x80,0x36,
    0x4d,0xf6,0xf6,0xb1,0x00,0x00,0x00,0x00,0x49,0x45,0x4e,0x44,0xae,0x42,0x60,0x82
};
static const uint64_t ZLIB_PNG_FNV = 0x94bb7c225c54b4ccull; /* of the 512 texels */

static void reads_png_made_elsewhere()
{
    temp_root();
    Stack s;
    s.model_key = "00000000bb", s.model_legacy = "7";
    Page pg;
    pg.label = "m00000000bb_p1_c1", pg.texture_key = "0000000001", pg.w = 32, pg.h = 16;
    for (int a = 0; a < ATTRS; a++)
        pg.base[a] = plane(32, 16, 9);
    pg.base_emissive_rgb = plane(32, 16 * 3, 0), pg.base_emissive_rgb.h = 16;
    s.pages.push_back(pg);
    std::string error;
    assert(save(s, &error));
    std::string path = stack_dir(s.model_key) + "base_" + pg.label + "_metal.png";
    FILE* f = fopen(path.c_str(), "wb");
    assert(f && fwrite(ZLIB_PNG, 1, sizeof ZLIB_PNG, f) == sizeof ZLIB_PNG);
    fclose(f);
    Stack back;
    assert(load(s.model_key, &back, &error));
    const Plane& metal = back.pages[0].base[(int)Attr::metal];
    assert(metal.w == 32 && metal.h == 16 && metal.v.size() == 512);
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint8_t b : metal.v)
        h = (h ^ b) * 0x100000001b3ull;
    assert(h == ZLIB_PNG_FNV);
}

/* Material detail: the strongest visible detail layer owns the texel; a plain roughness layer above takes coverage off; no blending of two bindings. */
static void detail_ownership()
{
    Stack s = make_stack();
    Layer a = make_layer(s, "a"), b = make_layer(s, "b"), plain = make_layer(s, "plain");
    a.detail_id = 3, b.detail_id = 7;
    fill_mask(a, 0, 0, W, 255);          /* a everywhere at full */
    fill_mask(b, 0, 0, W / 2, 128);      /* b on the left half at half: weaker than a, so a keeps the texel */
    b.opacity = 1;
    fill_mask(plain, 0, W - 2, W, 255);  /* a plain roughness layer over the last two columns */
    set_attr(plain, Attr::roughness, 0.5f);
    plain.opacity = 0.5f;
    s.layers = { a, b, plain };
    Result r = evaluate(s, 0);
    assert(r.detail.v.size() == (size_t)W * H && r.detail_cover.v.size() == (size_t)W * H);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            size_t i = (size_t)y * W + x;
            assert(r.detail.v[i] == 3);
            assert(r.detail_cover.v[i] == (x >= W - 2 ? 128 : 255));
        }
    s.layers[1].mask[0].v.assign(s.layers[1].mask[0].v.size(), 0);
    fill_mask(s.layers[1], 0, 0, 2, 255); /* b at full equals a's cover: the higher layer wins the tie */
    r = evaluate(s, 0);
    assert(r.detail.v[0] == 7 && r.detail.v[2] == 3);
    s.layers[0].visible = false;
    r = evaluate(s, 0);
    assert(r.detail.v[0] == 7 && r.detail.v[2] == 0 && r.detail_cover.v[2] == 0);
    /* attributes are untouched by the detail layers (a layer that sets nothing leaves the game's bytes) */
    Stack game = make_stack();
    Result g = evaluate(game, 0);
    assert(same_plane(r.attr[(int)Attr::metal], g.attr[(int)Attr::metal]));
}

static void generated_mask_multiplies_paint_and_keeps_the_recipe()
{
    temp_root();
    Stack stack = make_stack();
    stack.model_key = "00000000a0";
    stack.pages[0].base[(int)Attr::roughness] = plane(W, H, 0);
    Layer layer = make_layer(stack, "AO");
    fill_mask(layer, 0, 0, W / 2, 128);
    set_attr(layer, Attr::roughness, 1);
    assert(prefab::json_parse(R"({"kind":"ao","params":{"rays":32},"adjust":{"invert":true}})", layer.mask_source));
    layer.generated_sources = {{std::make_shared<const std::vector<Plane>>(std::vector<Plane>{plane(W, H, 128)})}};
    stack.layers.push_back(layer);

    const Result before = evaluate(stack, 0);
    assert(before.attr[(int)Attr::roughness].v[0] == 64);
    assert(before.attr[(int)Attr::roughness].v[W / 2] == 0);

    std::string error;
    Stack restored;
    assert(save(stack, &error) && load(stack.model_key, &restored, &error));
    assert(same_stack(stack, restored));
    assert(prefab::json_write(restored.layers[0].mask_source) == prefab::json_write(layer.mask_source));
    assert(restored.layers[0].generated_sources.empty());
    restored.layers[0].generated_sources = layer.generated_sources;
    assert(same_plane(evaluate(restored, 0).attr[(int)Attr::roughness], before.attr[(int)Attr::roughness]));
    puts("generated mask: paint multiplies source; save/load preserves paint and recipe");
}

/* A shipped stack opens when the user has none; the user's wins; save writes the user's folder only; revert removes the user's copy. */
static void shipped_stacks_load_order()
{
    temp_root();
    Stack shipped = rich_stack();
    shipped.model_key = "aaaaaaaaaa", shipped.palette_key = "bbbbbbbbbb";
    const std::string id = stack_id(shipped.model_key, shipped.palette_key);
    /* (the shipped file is a stack saved into the shipped tree: the same files) */
    const std::string user_root = getenv("ROOD_PAINT_STACKS");
    setenv("ROOD_PAINT_STACKS", (std::string(getenv("ROOD_SHIPPED_STACKS"))).c_str(), 1);
    std::string error;
    assert(save(shipped, &error));
    setenv("ROOD_PAINT_STACKS", user_root.c_str(), 1);
    assert(shipped_stack_dir(id) == std::string(getenv("ROOD_SHIPPED_STACKS")) + "/" + id + "/");
    assert(stack_origin(id) == Origin::Shipped);
    auto keys = list_stacks();
    assert(std::find(keys.begin(), keys.end(), id) != keys.end());
    Stack got;
    assert(load(id, &got, &error) && same_stack(shipped, got));
    assert(!revert_to_shipped(id, &error) && !error.empty()); /* (no user copy: nothing to go back to) */
    assert(stack_origin("cccccccccc") == Origin::None);

    /* an edit saves into the user's folder; the shipped files are what they were */
    std::string before;
    {
        FILE* f = fopen((shipped_stack_dir(id) + "stack.json").c_str(), "rb");
        assert(f);
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0)
            before.append(buf, n);
        fclose(f);
    }
    Stack edited = got;
    edited.layers.pop_back();
    assert(save(edited, &error));
    assert(fs::exists(stack_dir(id) + "stack.json") && stack_origin(id) == Origin::YoursOverShipped);
    std::string after;
    {
        FILE* f = fopen((shipped_stack_dir(id) + "stack.json").c_str(), "rb");
        assert(f);
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0)
            after.append(buf, n);
        fclose(f);
    }
    assert(before == after);
    Stack again;
    assert(load(id, &again, &error) && same_stack(edited, again) && !same_stack(shipped, again));
    keys = list_stacks();
    assert(std::count(keys.begin(), keys.end(), id) == 1);

    /* revert: the user's copy goes, the shipped stack opens again */
    assert(revert_to_shipped(id, &error));
    assert(!fs::exists(stack_dir(id)) && stack_origin(id) == Origin::Shipped);
    Stack reverted;
    assert(load(id, &reverted, &error) && same_stack(shipped, reverted));
    fs::remove_all(std::string(getenv("ROOD_SHIPPED_STACKS")));
}

int main()
{
    detail_ownership();
    empty_stack_is_identity();
    normal_full_coverage_sets_flat();
    partial_coverage_clamps();
    height_add_is_offset_from_flat();
    clip_limits_to_below();
    subtract_cuts_below();
    painted_overrides_flat();
    emissive_colours_blend_by_coverage();
    evaluate_rect_matches_full();
    save_load_round_trip();
    vary_by_texture();
    save_is_atomic();
    reads_png_made_elsewhere();
    generated_mask_multiplies_paint_and_keeps_the_recipe();
    shipped_stacks_load_order();
    if (!temp_root().empty())
        fs::remove_all(temp_root());
    printf("material_stack_test: ok\n");
    return 0;
}
