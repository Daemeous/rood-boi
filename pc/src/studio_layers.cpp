// The material layer stack in the studio (studio_layers.h).
#include "studio_layers.h"
#include "emissive.h"
#include <sys/stat.h>
#include <time.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <deque>
#include <cmath>
#include <map>
#include <future>
#include <set>

#include "emissive.h"
#include "emissive_internal.h"
#include "imgui.h"
#include "material_detail.h"
#include "material_stack.h"
#include "studio_mask_bake.h"
#include "materials.h"

using prefab::Json;
using namespace mstack;

namespace studio_layers {
namespace {

const int PAGE = 256; /* a texture page is 256 x 256 texels */

bool presets_loaded;
bool g_redraw; /* an edit was made through the panel or a stroke: the studio draws the picture again (take_redraw) */

/* One undo entry. It keeps only what the edit touched: a whole layer (add, duplicate, delete, set, preset: before and after) or,
 * for a stroke or fill, the rectangle of the one plane (or the value and painted planes of one attribute) it changed. */
struct Edit {
    enum Kind { insert, remove, move, replace, rect, group } kind = replace;
    std::string label;
    int layer = 0, to = 0; /* the layer's index (move: from, to) */
    Layer before, after;   /* insert: after; remove: before; replace: both */
    int page = 0, attr = -1; /* rect: the page; the attribute (-1: the mask) */
    Rect r = { 0, 0, 0, 0 };
    std::vector<uint8_t> b_main, a_main, b_touched, a_touched; /* rect: the plane's bytes in r (an attribute: value / painted) */
    bool b_set = false, a_set = false;                         /* rect: the attribute's `set` */
    std::vector<Edit> parts;                                   /* group: the rect edits of one stroke on several pages */
};

/* What the studio shows and paints with (the panel's and RPC `view`'s): not part of the stack, not saved. */
struct ViewState {
    enum { model, texture, split } view = model;
    int page = 0;
    int display = 0;  /* 0 lit; 1 ID colours; 2 Channel (the attribute `channel`): drawn by the studio over the picture, never written */
    int channel = (int)Attr::roughness; /* the attribute the Channel display shows */
    enum { off, brush, fill, rect, line } tool = off;
    enum { region, island, polygon, colour } fill_by = region; /* what the Fill tool fills */
    int colour_tolerance = 0; /* Colour fill: how far a colour channel of a texel may be from the clicked texel's (0..255) */
    bool contiguous = false;  /* Colour fill: only the texels joined to the clicked one (within the UV islands) */
    int tolerance = 0;      /* Region fill: how far a texel's value may be from the clicked one (0..255) */
    bool outline = false;   /* the Rectangle tool: its outline (width = Size) instead of the filled box */
    bool polygons = false;  /* the polygon overlay: the model's UV polygons as lines over the texture */
    bool shapes_set = false;
    int target = -1;  /* what the brush paints: -1 the mask, else an attribute */
    bool erase = false;
    bool mask_overlay = false; /* the selected layer's effective mask tinted in its ID colour over the model (model_display) */
    bool generated_preview = false;
    float radius = 14; /* the brush on the Model view: pixels */
    float size = 3, hardness = 0.8f, flow = 1, value = 0.5f; /* the brush (value: an attribute's painted value, 0..1) */
    bool brush_set = false, radius_set = false;
    int layer = 0;    /* the selected layer */
    float zoom = 1, pan[2] = { 0, 0 }; /* the texture view: 1 fits the page; pan in window pixels */
    std::string message;
} V;

/* The pointer's texel as the last frame saw it (hover_sync; RPC `view` reports it), and the texture view as it was drawn. */
struct HoverState {
    bool on = false, from_model = false;
    int region = 0;          /* where the pointer is: 0 neither, 1 the model, 2 the texture view */
    int page = 0;            /* the stack's page */
    int gpu_page = 0, clut = 0, x = 0, y = 0;
    int places = 0, visible = 0; /* the places that texel lands on the model, the ones in view */
} H;
/* Fill by Colour's preview: the texels the click under the pointer would take (page `page`, 255 each), recomputed when the pointer moves to another texel. */
struct ColourPreview {
    int page = -1;
    std::string sig;
    std::vector<uint8_t> sel;
    int count = 0;
} P;
struct TextureView {
    bool valid = false;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0, scale = 1, ox = 0, oy = 0;
} TV;
float g_name_rect[4]; /* the selected layer's Name field (window pixels x, y, w, h; zero when not drawn): tests click it to type */
float g_delete_rect[4]; /* the layer list's Delete button (window pixels x, y, w, h; zero when not drawn): tests click it */

struct State {
    bool open = false;
    ModelSource src;
    Stack stack;
    std::string id;    /* the stack's id (stack_id): the model's key, or with its palette */
    std::string scope; /* the palette (content key) the stack is for; empty: every palette of the model */
    std::vector<int> source_page;            /* stack page -> src.pages index */
    std::vector<Result> evaluated;           /* per page: the stack's maps now */
    std::vector<std::array<bool, ATTRS>> pushed; /* per page and attribute: a live map is set for its slices */
    std::vector<char> pushed_rgb;            /* per page: a live emissive_rgb map is set for its slices */
    std::vector<char> pushed_detail;         /* per page: live detail and detail_cover maps are set for its slices (material detail) */
    std::map<std::string, materials::Surface> base_value; /* a live entry's value by id: the texture's own, read once (before the entry stands in for it) */
    bool dirty = false;                       /* edits since the last bake (no bake yet: since the stack was made) */
    std::string save_error;
    bool stroke_open = false; /* the newest history entry is a stroke whose later dabs join it */
    int last_changed = 0;     /* the texels the latest paint or fill reached */
    unsigned serial = 0;      /* grows with every change of a layer's data (the panel's cached numbers follow it) */
    std::shared_ptr<const std::vector<generated_mask::Triangle>> mask_mesh;
    generated_mask::Sizes mask_sizes;
    uint64_t mask_mesh_hash = 0;
    std::map<std::string, studio_mask_bake::Result> mask_results;
    std::deque<Edit> undo, redo; /* the edit history (oldest first in undo; the newest undone edit last in redo) */
} S;

/* The object the stack's maps and entries are for: the model, and for a stack of one palette that palette too ("m<model>-c<palette>": the folder the
 * maps are in, after the texture's key, and what a catalog entry of the object and palette reads its maps from, materials::entry_maps_object). */
std::string object_text() { return "m" + S.src.key + (S.scope.empty() ? "" : "-c" + S.scope); }
std::string page_label(const std::string& key, int page, int clut)
{
    char text[64];
    snprintf(text, sizeof text, "m%s_p%d_c%04x", key.c_str(), page, clut);
    return text;
}
std::string hex_colour(uint32_t c)
{
    char text[16];
    snprintf(text, sizeof text, "#%06x", c & 0xffffff);
    return text;
}
bool parse_colour(const std::string& s, uint32_t* out)
{
    if (s.size() != 7 || s[0] != '#' || s.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos)
        return false;
    return *out = (uint32_t)strtoul(s.c_str() + 1, nullptr, 16), true;
}
/* json_write breaks lines; an RPC reply is one line (a raw newline only occurs between tokens: strings escape theirs). */
std::string compact(const Json& j)
{
    std::string in = prefab::json_write(j), out;
    for (size_t i = 0; i < in.size(); i++) {
        if (in[i] == '\n') {
            while (i + 1 < in.size() && in[i + 1] == ' ')
                i++;
            continue;
        }
        out += in[i];
    }
    return out;
}
std::string base64(const uint8_t* data, size_t n)
{
    static const char* abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string s;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)data[i] << 16 | (i + 1 < n ? (uint32_t)data[i + 1] << 8 : 0) | (i + 2 < n ? data[i + 2] : 0);
        s += abc[v >> 18 & 63];
        s += abc[v >> 12 & 63];
        s += i + 1 < n ? abc[v >> 6 & 63] : '=';
        s += i + 2 < n ? abc[v & 63] : '=';
    }
    return s;
}

/* ------------------------------------------------------------------ the game layer */

Plane blank_plane(int channels, uint8_t fill)
{
    Plane p;
    p.w = p.h = PAGE;
    p.v.assign((size_t)PAGE * PAGE * channels, fill);
    return p;
}

/* What the game draws this texture of the model with now: the object entry that matches it, else the texture's, else the standard surface. */
materials::Surface slice_surface(const Slice& s)
{
    int bw = s.box[2] - s.box[0] + 1, bh = s.box[3] - s.box[1] + 1;
    materials::ObjectId obj;
    obj.model = S.src.key, obj.legacy = S.src.legacy;
    std::vector<std::string> cluts; /* (a stack of one palette sees the entries of that palette over the all-palette ones) */
    if (!S.scope.empty())
        cluts.push_back(S.scope);
    const materials::Entry* e = materials::find_object_match(obj, s.key, bw, bh, cluts, -1, -1);
    if (!e)
        e = materials::find_match(s.key, bw, bh, "", -1, -1);
    return e ? e->value : materials::Surface();
}

/* The maps the model has now (the object's own over the texture's, shipped, user, baked), laid on the page by each slice; the
 * smallest box last, as the export assigns a texel to the smallest texture that holds it. Where a texture has no map the
 * channel's neutral value stands. The glow colour is the texture's own (its painted emissive_rgb, else its entry's colour) where it glows. */
Page snapshot_page(const PageSource& ps)
{
    Page pg;
    pg.label = page_label(S.src.key, ps.page, ps.clut);
    pg.texture_key = ps.slices.front().key; /* the page's first texture; the bake works per slice */
    pg.w = pg.h = PAGE;
    for (int a = 0; a < ATTRS; a++)
        pg.base[a] = blank_plane(1, materials::blank_value(attr_name((Attr)a)));
    pg.base_emissive_rgb = blank_plane(3, 0);
    std::vector<Slice> slices = ps.slices;
    std::stable_sort(slices.begin(), slices.end(), [](const Slice& a, const Slice& b) {
        return (a.box[2] - a.box[0]) * (a.box[3] - a.box[1]) > (b.box[2] - b.box[0]) * (b.box[3] - b.box[1]);
    });
    for (const Slice& s : slices) {
        int bw = s.box[2] - s.box[0] + 1, bh = s.box[3] - s.box[1] + 1;
        materials::Surface surface = slice_surface(s);
        for (int a = 0; a < ATTRS; a++) {
            const materials::Channel* c = materials::channel(s.key, attr_name((Attr)a), object_text());
            if (!c || c->w <= 0 || c->h <= 0 || c->values.size() < (size_t)c->w * c->h) {
                /* No map: the game uses the entry's own value over the texture (roughness, metal), so that is the game layer here;
                 * a changed channel then overwrites only what the layers change, not the whole texture with the blank value. */
                if (a == (int)Attr::roughness || a == (int)Attr::metal) {
                    float v = a == (int)Attr::roughness ? surface.roughness : surface.metal;
                    uint8_t u = (uint8_t)(std::min(std::max(v, 0.0f), 1.0f) * 255 + 0.5f);
                    for (int y = 0; y < bh; y++)
                        for (int x = 0; x < bw; x++)
                            if (s.box[0] + x < PAGE && s.box[1] + y < PAGE)
                                pg.base[a].v[(size_t)(s.box[1] + y) * PAGE + s.box[0] + x] = u;
                }
                continue;
            }
            for (int y = 0; y < bh; y++)
                for (int x = 0; x < bw; x++) {
                    int px = s.box[0] + x, py = s.box[1] + y;
                    if (px < PAGE && py < PAGE)
                        pg.base[a].v[(size_t)py * PAGE + px] = c->values[(size_t)(y * c->h / bh) * c->w + x * c->w / bw];
                }
        }
        for (int y = 0; y < bh; y++)
            for (int x = 0; x < bw; x++) {
                float rgb[3];
                int px = s.box[0] + x, py = s.box[1] + y;
                if (px < PAGE && py < PAGE && pc_emissive_key_tint(s.key.c_str(), (x + 0.5f) / bw, (y + 0.5f) / bh, rgb))
                    for (int k = 0; k < 3; k++)
                        pg.base_emissive_rgb.v[((size_t)py * PAGE + px) * 3 + k] = (uint8_t)(std::min(std::max(rgb[k], 0.0f), 1.0f) * 255 + 0.5f);
            }
    }
    return pg;
}


/* ------------------------------------------------------------------ display (ID colours, Channel) */

/* The Texture view paints a page's picture itself; the Model view's ID colours, Channel and Show mask are the renderer's own tint of the model's
 * texels (model_tint: emissive.h pc_tint_*, display only, never written), so Lit is always the renderer's picture. */

/* A signature of what the ID picture depends on besides the evaluated maps (the layers' colours, visibility and count). */
unsigned stack_signature()
{
    unsigned h = (unsigned)S.stack.layers.size() * 2654435761u;
    for (const Layer& l : S.stack.layers)
        h = h * 31 + l.id_colour + (l.visible ? 7u : 3u);
    return h;
}

/* The page's picture for the display now: RGB8, PAGE x PAGE (cached until the stack changes). */
const std::vector<uint8_t>& display_rgb(int p)
{
    static struct {
        unsigned serial = ~0u, signature = 0;
        int display = -1, channel = -1;
        std::string key;
        std::vector<std::vector<uint8_t>> pages;
    } C;
    const unsigned sig = stack_signature();
    if (C.serial != S.serial || C.signature != sig || C.display != V.display || C.channel != V.channel || C.key != S.id
        || C.pages.size() != S.stack.pages.size()) {
        C.serial = S.serial, C.signature = sig, C.display = V.display, C.channel = V.channel, C.key = S.id;
        C.pages.assign(S.stack.pages.size(), {});
    }
    std::vector<uint8_t>& out = C.pages[p];
    if (!out.empty())
        return out;
    out.assign((size_t)PAGE * PAGE * 3, 0);
    if (V.display == 1) {
        const uint8_t grey[3] = { (uint8_t)(S.src.view_id_grey[0] + 0.5f), (uint8_t)(S.src.view_id_grey[1] + 0.5f), (uint8_t)(S.src.view_id_grey[2] + 0.5f) };
        for (int y = 0; y < PAGE; y++)
            for (int x = 0; x < PAGE; x++) {
                uint8_t* c = &out[((size_t)y * PAGE + x) * 3];
                memcpy(c, grey, 3);
                for (int li = (int)S.stack.layers.size() - 1; li >= 0; li--) {
                    const Layer& l = S.stack.layers[li];
                    if (!l.visible || p >= (int)l.mask.size() || l.mask[p].v.empty() || !l.mask[p].v[(size_t)y * PAGE + x])
                        continue;
                    if (effective_mask(S.stack, li, p, x, y) >= S.src.view_id_threshold) {
                        c[0] = (uint8_t)(l.id_colour >> 16), c[1] = (uint8_t)(l.id_colour >> 8), c[2] = (uint8_t)l.id_colour;
                        break;
                    }
                }
            }
    } else if (p < (int)S.evaluated.size()) {
        const Result& r = S.evaluated[p];
        const int a = std::min(std::max(V.channel, 0), ATTRS - 1);
        for (size_t i = 0; i < (size_t)PAGE * PAGE; i++) {
            uint8_t v = r.attr[a].v.size() > i ? r.attr[a].v[i] : 0;
            if (a == (int)Attr::emissive && r.emissive_rgb.v.size() > i * 3 + 2) { /* the strength times the glow colour (white where none is known) */
                const uint8_t* g = &r.emissive_rgb.v[i * 3];
                bool none = !(g[0] | g[1] | g[2]);
                for (int k = 0; k < 3; k++)
                    out[i * 3 + k] = (uint8_t)((none ? 255 : g[k]) * v / 255.0f + 0.5f);
            } else
                out[i * 3] = out[i * 3 + 1] = out[i * 3 + 2] = v;
        }
    }
    return out;
}

Plane generated_plane(const Layer& layer, int page)
{
    if (layer.generated_sources.empty())
        return {};
    const Page& pg = S.stack.pages[page];
    Plane plane = {pg.w, pg.h, std::vector<uint8_t>((size_t)pg.w*pg.h)};
    for (int y = 0; y < pg.h; ++y)
        for (int x = 0; x < pg.w; ++x)
            plane.v[(size_t)y*pg.w+x] = generated_coverage(layer, pg, page, x, y);
    return plane;
}

/* The selected layer's mask on page p (0..255), cached until the stack changes. */
const std::vector<uint8_t>& overlay_plane(int p)
{
    static struct {
        unsigned serial = ~0u, signature = 0;
        int layer = -1;
        bool generated = false;
        std::string key;
        std::vector<std::vector<uint8_t>> pages;
    } C;
    const unsigned sig = stack_signature();
    if (C.generated != V.generated_preview || C.serial != S.serial || C.signature != sig || C.layer != V.layer || C.key != S.id || C.pages.size() != S.stack.pages.size()) {
        C.serial = S.serial, C.signature = sig, C.layer = V.layer, C.key = S.id, C.generated = V.generated_preview;
        C.pages.assign(S.stack.pages.size(), {});
    }
    std::vector<uint8_t>& out = C.pages[p];
    if (!out.empty())
        return out;
    out.assign((size_t)PAGE * PAGE, 0);
    const Layer& l = S.stack.layers[V.layer];
    if (V.generated_preview && l.mask_source.type != Json::Null) {
        Plane generated = generated_plane(l, p);
        if (!generated.v.empty())
            out = std::move(generated.v);
        return out;
    }
    if (p < (int)l.mask.size() && !l.mask[p].v.empty())
        for (int y = 0; y < PAGE; y++)
            for (int x = 0; x < PAGE; x++)
                if (l.mask[p].v[(size_t)y * PAGE + x])
                    out[(size_t)y * PAGE + x] = (uint8_t)std::min(255.0f, std::max(0.0f, effective_mask(S.stack, V.layer, p, x, y) * 255.0f + 0.5f));
    return out;
}

/* ------------------------------------------------------------------ live preview */

/* A model's texture with no catalog entry of its own has nothing for the renderer to hang a live map on (maps are read through an object's
 * entry): while a page has live maps, each of its slices gets a temporary entry in memory (the bake's own, with the texture's value), never
 * saved; gone with the last live map (and replaced by the file's entry at Save). */
std::string live_entry_id(const Slice& s) { return "LIVE-PT-" + s.key + "-" + object_text(); }
bool page_has_live(int p)
{
    for (int a = 0; a < ATTRS; a++)
        if (S.pushed[p][a])
            return true;
    return S.pushed_rgb[p] != 0 || S.pushed_detail[p] != 0;
}
void set_live_entries(int p, bool any)
{
    for (const Slice& s : S.src.pages[S.source_page[p]].slices) {
        if (!any) {
            materials::clear_live_entry(live_entry_id(s));
            continue;
        }
        int bw = s.box[2] - s.box[0] + 1, bh = s.box[3] - s.box[1] + 1;
        materials::Entry e;
        e.id = live_entry_id(s);
        e.name = "live " + s.key + " on " + object_text();
        e.where = "material_layers";
        e.key = s.key, e.clut = S.scope, e.w = bw, e.h = bh;
        e.object.models.push_back(S.src.key);
        e.value = S.base_value.count(e.id) ? S.base_value[e.id] : (S.base_value[e.id] = slice_surface(s));
        e.explicit_fields = 31;
        if (e.value.bump <= 0)
            e.value.bump = 1.0f;
        materials::set_live_entry(e);
    }
}

std::string map_path(const std::string& key, const char* name);
void push_page(int p)
{
    const Page& pg = S.stack.pages[p];
    const Result& r = S.evaluated[p];
    const PageSource& ps = S.src.pages[S.source_page[p]];
    for (int a = 0; a < ATTRS; a++) {
        bool differs = r.attr[a].v != pg.base[a].v;
        if (!differs && !S.pushed[p][a])
            continue;
        for (const Slice& s : ps.slices) {
            std::string error;
            if (!differs) {
                materials::clear_live(s.key, object_text(), attr_name((Attr)a), &error);
                continue;
            }
            int bw = s.box[2] - s.box[0] + 1, bh = s.box[3] - s.box[1] + 1;
            std::vector<uint8_t> crop((size_t)bw * bh);
            for (int y = 0; y < bh; y++)
                for (int x = 0; x < bw; x++) {
                    int px = std::min(s.box[0] + x, PAGE - 1), py = std::min(s.box[1] + y, PAGE - 1);
                    crop[(size_t)y * bw + x] = r.attr[a].v[(size_t)py * PAGE + px];
                }
            materials::set_live(s.key, object_text(), attr_name((Attr)a), bw, bh, crop.data(), &error);
        }
        S.pushed[p][a] = differs;
    }
    /* Material detail: the binding and its coverage (detail, detail_cover, 8 bits each), live where any layer carries a binding. */
    {
        bool any = false;
        for (uint8_t b : r.detail.v)
            any |= b != 0;
        /* No layer carries a binding but an earlier bake's detail map is on disk (or was pushed): zeros are pushed over it, so the
         * picture is the stack's, not the old file's (clearing a live map would show the file). */
        bool stale = false;
        for (const Slice& s : ps.slices)
            stale |= S.pushed_detail[p] || std::filesystem::exists(map_path(s.key, "detail"));
        if (any || stale)
            for (const Slice& s : ps.slices) {
                std::string error;
                int bw = s.box[2] - s.box[0] + 1, bh = s.box[3] - s.box[1] + 1;
                for (const char* name : { "detail", "detail_cover" }) {
                    const Plane& src = name[6] ? r.detail_cover : r.detail;
                    std::vector<uint8_t> crop((size_t)bw * bh);
                    for (int y = 0; y < bh; y++)
                        for (int x = 0; x < bw; x++)
                            crop[(size_t)y * bw + x] = src.v[(size_t)std::min(s.box[1] + y, PAGE - 1) * PAGE + std::min(s.box[0] + x, PAGE - 1)];
                    materials::set_live(s.key, object_text(), name, bw, bh, crop.data(), &error);
                }
            }
        S.pushed_detail[p] = any || stale;
    }
    /* The glow colour (emissive_rgb, RGB8 per texel): where the stack's colour differs from the game layer's. */
    bool differs = r.emissive_rgb.v != pg.base_emissive_rgb.v;
    if (!differs && !S.pushed_rgb[p]) {
        set_live_entries(p, page_has_live(p));
        return;
    }
    for (const Slice& s : ps.slices) {
        std::string error;
        if (!differs) {
            materials::clear_live(s.key, object_text(), "emissive_rgb", &error);
            continue;
        }
        int bw = s.box[2] - s.box[0] + 1, bh = s.box[3] - s.box[1] + 1;
        std::vector<uint8_t> crop((size_t)bw * bh * 3);
        for (int y = 0; y < bh; y++)
            for (int x = 0; x < bw; x++) {
                int px = std::min(s.box[0] + x, PAGE - 1), py = std::min(s.box[1] + y, PAGE - 1);
                for (int k = 0; k < 3; k++)
                    crop[((size_t)y * bw + x) * 3 + k] = r.emissive_rgb.v[((size_t)py * PAGE + px) * 3 + k];
            }
        materials::set_live(s.key, object_text(), "emissive_rgb", bw, bh, crop.data(), &error);
    }
    S.pushed_rgb[p] = differs;
    set_live_entries(p, page_has_live(p));
}

constexpr uint32_t TEXEL_CLEAR = 0x01000000u; /* (see build_texels) */
bool build_texels(int pi, std::vector<uint32_t>* out);

/* The page's texture brightness for Vary by texture (Page::luma), made when a layer of the stack needs it and the game's texels are there. */
void ensure_luma(int p)
{
    Page& pg = S.stack.pages[p];
    if (!pg.luma.v.empty())
        return;
    bool used = false;
    for (const Layer& l : S.stack.layers)
        used |= l.vary > 0;
    if (!used)
        return;
    std::vector<uint32_t> tex;
    if (!build_texels(p, &tex))
        return;
    std::vector<uint8_t> y(tex.size(), 128);
    int hist[256] = {};
    size_t opaque = 0;
    for (size_t i = 0; i < tex.size(); i++) {
        const uint32_t c = tex[i];
        if (c == 0 || c == TEXEL_CLEAR)
            continue;
        y[i] = (uint8_t)(((c & 255) * 299 + (c >> 8 & 255) * 587 + (c >> 16 & 255) * 114 + 500) / 1000);
        hist[y[i]]++, opaque++;
    }
    int lo = 0, hi = 255;
    for (size_t acc = 0; lo < 255 && (acc += hist[lo]) < opaque / 20; lo++) {}
    for (size_t acc = 0; hi > 0 && (acc += hist[hi]) < opaque / 20; hi--) {}
    const int span = std::max(hi - lo, 40);
    for (size_t i = 0; i < tex.size(); i++)
        if (tex[i] != 0 && tex[i] != TEXEL_CLEAR)
            y[i] = (uint8_t)std::min(std::max((y[i] - lo) * 255 / span, 0), 255);
    pg.luma.w = pg.w, pg.luma.h = pg.h, pg.luma.v = std::move(y);
}

/* The layers' detail binding ids from the bindings' data (names are what the stack file keeps). */
void resolve_detail_ids()
{
    for (Layer& l : S.stack.layers)
        l.detail_id = l.detail.empty() ? 0 : detail::binding_id(l.detail);
}
void refresh(int p, Rect r)
{
    S.serial++;
    resolve_detail_ids();
    ensure_luma(p);
    evaluate_rect(S.stack, p, r, S.evaluated[p]);
    push_page(p);
}
void refresh_all()
{
    S.serial++;
    for (int p = 0; p < (int)S.stack.pages.size(); p++)
        refresh(p, { 0, 0, PAGE, PAGE });
}
// One active job across stacks. The worker owns an immutable geometry snapshot,
// and results are matched by stack folder, mesh and recipe, never layer index.
struct MaskJob {
    std::string folder, key;
    std::shared_ptr<std::atomic<float>> progress;
    std::future<studio_mask_bake::Result> future;
} mask_job;

bool prepare_mask_mesh()
{
    if (S.mask_mesh)
        return true;
    auto triangles = studio_layers_bind_triangles(S.src.key);
    if (triangles.empty())
        return false;
    auto mesh = std::make_shared<std::vector<generated_mask::Triangle>>();
    mesh->reserve(triangles.size());
    S.mask_sizes.clear();
    for (const Page& page : S.stack.pages)
        S.mask_sizes.emplace_back(page.w, page.h);
    for (const auto& tri : triangles) {
        generated_mask::Triangle t;
        t.page = -1;
        for (size_t p = 0; p < S.source_page.size(); ++p) {
            const auto& page = S.src.pages[S.source_page[p]];
            if ((tri.tpage & 31) == page.page && tri.clut == page.clut && tri.tpage != UINT16_MAX) {
                t.page = (int)p;
                break;
            }
        }
        // PS1 NCLIP keeps positive projected winding. Its cross product
        // points away from the visible side in the renderer's model frame.
        const int front_order[] = {0, 2, 1};
        for (int c = 0; c < 3; ++c) {
            int corner = front_order[c];
            std::copy_n(tri.position[corner], 3, t.position[c].begin());
            t.uv[c] = {(float)tri.uv[corner][0], (float)tri.uv[corner][1]};
        }
        mesh->push_back(t);
    }
    S.mask_mesh_hash = studio_mask_bake::mesh_hash(*mesh, S.mask_sizes);
    S.mask_mesh = std::move(mesh);
    return true;
}

std::string mask_result_key(const Json& recipe)
{
    return studio_mask_bake::raw_key(S.mask_mesh_hash, recipe) + prefab::json_write(*recipe.get("adjust"));
}

void mask_tick()
{
    const std::string folder = S.open ? stack_dir(S.id) : "";
    if (mask_job.future.valid() &&
        mask_job.future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        studio_mask_bake::Result result;
        try {
            result = mask_job.future.get();
        } catch (const std::exception& e) {
            result.error = e.what();
        }
        if (folder == mask_job.folder)
            S.mask_results[mask_job.key] = std::move(result);
    }
    if (!S.open)
        return;
    std::set<std::string> wanted;
    bool changed = false;
    for (Layer& layer : S.stack.layers) {
        if (layer.mask_source.type == Json::Null)
            continue;
        std::vector<Json> recipes;
        std::vector<GeneratedSource> sources;
        std::string error;
        if (studio_mask_bake::resolve_sources(layer.mask_source, recipes, error) && prepare_mask_mesh()) {
            const Json& defaults = *studio_mask_bake::schema().get("$entry");
            for (const Json& recipe : recipes) {
                std::string key = mask_result_key(recipe);
                wanted.insert(key);
                auto found = S.mask_results.find(key);
                if (found == S.mask_results.end() && !mask_job.future.valid()) {
                    std::string file = folder + "mask-" + recipe.get("kind")->string + "-" +
                        studio_mask_bake::raw_key(S.mask_mesh_hash, recipe) + ".bin";
                    mask_job.folder = folder;
                    mask_job.key = key;
                    mask_job.progress = std::make_shared<std::atomic<float>>(0);
                    try {
                        mask_job.future = std::async(std::launch::async,
                            [file, mesh = S.mask_mesh, sizes = S.mask_sizes, recipe, progress = mask_job.progress] {
                                return studio_mask_bake::run(file, *mesh, sizes, recipe, *progress);
                            });
                    } catch (const std::exception& e) {
                        S.mask_results[key].error = e.what();
                    }
                }
                if (found == S.mask_results.end() || !found->second.planes)
                    continue;
                GeneratedSource source;
                source.planes = found->second.planes;
                const Json* blend = recipe.get("blend");
                const Json* weight = recipe.get("weight");
                blend_from_name(blend ? blend->string : defaults.get("blend")->get("default")->string, &source.blend);
                source.weight = (float)(weight ? weight->number : defaults.get("weight")->get("default")->number);
                const std::string& height = recipe.get("params")->get("height_from")->string;
                source.height = height == "height" ? MaskHeight::height :
                                height == "inverse" ? MaskHeight::inverse : MaskHeight::none;
                sources.push_back(std::move(source));
            }
        }
        if (sources.size() != recipes.size())
            sources.clear();
        if (layer.generated_sources != sources) {
            layer.generated_sources = std::move(sources);
            changed = true;
        }
    }
    for (auto it = S.mask_results.begin(); it != S.mask_results.end();) {
        if (!wanted.count(it->first))
            it = S.mask_results.erase(it);
        else
            ++it;
    }
    if (changed) {
        refresh_all();
        g_redraw = true;
    }
}

/* Takes every live map this stack set away (the game's own maps show again). */
void clear_live_all()
{
    for (int p = 0; p < (int)S.pushed.size(); p++)
        for (int a = 0; a < ATTRS; a++)
            if (S.pushed[p][a])
                for (const Slice& s : S.src.pages[S.source_page[p]].slices) {
                    std::string error;
                    materials::clear_live(s.key, object_text(), attr_name((Attr)a), &error);
                }
    for (int p = 0; p < (int)S.pushed_rgb.size(); p++)
        if (S.pushed_rgb[p])
            for (const Slice& s : S.src.pages[S.source_page[p]].slices) {
                std::string error;
                materials::clear_live(s.key, object_text(), "emissive_rgb", &error);
            }
    for (int p = 0; p < (int)S.pushed_detail.size(); p++)
        if (S.pushed_detail[p])
            for (const Slice& s : S.src.pages[S.source_page[p]].slices) {
                std::string error;
                materials::clear_live(s.key, object_text(), "detail", &error);
                materials::clear_live(s.key, object_text(), "detail_cover", &error);
            }
    for (int p = 0; p < (int)S.pushed.size() && p < (int)S.source_page.size(); p++)
        set_live_entries(p, false);
}

/* ------------------------------------------------------------------ undo */

void record(Edit e)
{
    S.redo.clear();
    if (S.src.undo_limit <= 0) {
        S.undo.clear();
        return;
    }
    S.undo.push_back(std::move(e));
    while ((int)S.undo.size() > S.src.undo_limit)
        S.undo.pop_front();
}

void crop(const Plane& p, Rect r, std::vector<uint8_t>* out)
{
    out->resize((size_t)r.w * r.h);
    for (int y = 0; y < r.h; y++)
        memcpy(out->data() + (size_t)y * r.w, p.v.data() + (size_t)(r.y + y) * PAGE + r.x, (size_t)r.w);
}
void paste(Plane& p, Rect r, const std::vector<uint8_t>& in)
{
    for (int y = 0; y < r.h; y++)
        memcpy(p.v.data() + (size_t)(r.y + y) * PAGE + r.x, in.data() + (size_t)y * r.w, (size_t)r.w);
}

/* Puts the edit's before (or after) state back. */
void apply(const Edit& e, bool use_after) /* (a group applies its parts) */
{
    auto& layers = S.stack.layers;
    switch (e.kind) {
    case Edit::insert:
    case Edit::remove:
        if ((e.kind == Edit::insert) == use_after)
            layers.insert(layers.begin() + e.layer, e.kind == Edit::insert ? e.after : e.before);
        else
            layers.erase(layers.begin() + e.layer);
        break;
    case Edit::move: {
        int from = use_after ? e.layer : e.to, to = use_after ? e.to : e.layer;
        Layer l = layers[from];
        layers.erase(layers.begin() + from);
        layers.insert(layers.begin() + to, l);
        break;
    }
    case Edit::replace:
        layers[e.layer] = use_after ? e.after : e.before;
        break;
    case Edit::group:
        for (size_t i = 0; i < e.parts.size(); i++)
            apply(e.parts[use_after ? i : e.parts.size() - 1 - i], use_after);
        return;
    case Edit::rect: {
        Layer& l = layers[e.layer];
        if (e.attr < 0) {
            paste(l.mask[e.page], e.r, use_after ? e.a_main : e.b_main);
        } else {
            paste(l.attr[e.attr].value[e.page], e.r, use_after ? e.a_main : e.b_main);
            paste(l.attr[e.attr].touched[e.page], e.r, use_after ? e.a_touched : e.b_touched);
            l.attr[e.attr].set = use_after ? e.a_set : e.b_set;
        }
        break;
    }
    }
    if (e.kind == Edit::rect)
        refresh(e.page, e.r);
    else
        refresh_all();
}

/* ------------------------------------------------------------------ the stack */

void size_layer(Layer& l)
{
    size_t pages = S.stack.pages.size();
    l.mask.assign(pages, blank_plane(1, 0));
    for (auto& a : l.attr)
        a.value.assign(pages, blank_plane(1, 0)), a.touched.assign(pages, blank_plane(1, 0));
}
uint32_t next_colour()
{
    const std::vector<uint32_t>& pal = S.src.palette;
    if (pal.empty())
        return 0xff8800;
    for (uint32_t c : pal) {
        bool used = false;
        for (const Layer& l : S.stack.layers)
            used |= l.id_colour == c;
        if (!used)
            return c;
    }
    return pal[S.stack.layers.size() % pal.size()];
}

/* How many texels of all pages the layer's mask covers at all; whether an attribute has painted texels. */
int mask_texels(const Layer& l)
{
    long n = 0;
    for (const Plane& m : l.mask)
        n += std::count_if(m.v.begin(), m.v.end(), [](uint8_t v) { return v != 0; });
    return (int)n;
}
bool painted(const AttrState& st)
{
    for (const Plane& t : st.touched)
        if (std::any_of(t.v.begin(), t.v.end(), [](uint8_t v) { return v != 0; }))
            return true;
    return false;
}

/* What the open stack is for: "All materials" (made before palettes, or for a model with no one palette), or "This material: Iron" (a weapon's game
 * material, from layers.material_names; else the palette's key). */
std::string scope_label()
{
    if (S.scope.empty())
        return "All materials";
    if (S.scope == S.src.palette_key && !S.src.palette_name.empty())
        return "This material: " + S.src.palette_name;
    return "This material: palette " + S.scope;
}
/* An all-materials stack can be copied to one for the picture's palette while that one has none. */
bool can_copy_scope()
{
    if (!S.open || !S.scope.empty() || S.src.palette_key.empty())
        return false;
    auto existing = list_stacks();
    return std::find(existing.begin(), existing.end(), stack_id(S.src.key, S.src.palette_key)) == existing.end();
}
/* Copy: the open all-materials stack, saved as the stack of the picture's palette (the old one stays exactly as it is) and opened; its layers show on
 * this material alone from now on, and a bake writes this material's own maps and entry. */
std::string copy_scope()
{
    if (!S.open)
        return "no stack is open";
    if (!S.scope.empty())
        return "the open stack is for one material already";
    if (S.src.palette_key.empty())
        return "the picture shows no single palette to make the copy for";
    if (!can_copy_scope())
        return "a stack for this material exists already (it opens with layers open)";
    Stack copy = S.stack;
    copy.palette_key = S.src.palette_key;
    for (size_t p = 0; p < copy.pages.size(); p++) {
        const PageSource& ps = S.src.pages[S.source_page[p]];
        copy.pages[p].label = page_label(S.src.key, ps.page, ps.clut);
    }
    std::string error;
    if (!save(copy, &error))
        return "cannot save the copy: " + error;
    clear_live_all(); /* (the all-materials stack's live maps, under its own object) */
    S.stack = std::move(copy);
    S.scope = S.src.palette_key, S.id = stack_id(S.src.key, S.scope);
    S.mask_results.clear();
    S.mask_mesh.reset();
    S.pushed.assign(S.stack.pages.size(), std::array<bool, ATTRS>{ false, false, false, false });
    S.pushed_rgb.assign(S.stack.pages.size(), 0);
    S.pushed_detail.assign(S.stack.pages.size(), 0);
    S.base_value.clear();
    S.dirty = true; /* (nothing of this material is baked yet) */
    refresh_all();
    return "";
}

const char* origin_name(Origin o)
{
    return o == Origin::Shipped ? "shipped" : o == Origin::Yours ? "yours" : o == Origin::YoursOverShipped ? "yours_over_shipped" : "none";
}

std::string summary()
{
    Json j = Json::object();
    j.set("model_key", Json::str(S.src.key));
    j.set("model_legacy", Json::str(S.stack.model_legacy));
    j.set("placed", Json::boolean_(true));
    {
        Json sc = Json::object();
        sc.set("kind", Json::str(S.scope.empty() ? "all" : "palette"));
        sc.set("id", Json::str(S.id));
        sc.set("palette_key", Json::str(S.scope));
        sc.set("label", Json::str(scope_label()));
        sc.set("picture_palette_key", Json::str(S.src.palette_key));
        sc.set("can_copy", Json::boolean_(can_copy_scope()));
        sc.set("origin", Json::str(origin_name(stack_origin(S.id)))); /* shipped: the repo's stack (an edit makes yours); yours; yours_over_shipped: revert_shipped goes back */
        j.set("scope", sc);
    }
    Json pages = Json::array();
    for (size_t p = 0; p < S.stack.pages.size(); p++) {
        const Page& pg = S.stack.pages[p];
        Json o = Json::object();
        o.set("label", Json::str(pg.label));
        o.set("texture_key", Json::str(pg.texture_key));
        o.set("w", Json::num(pg.w));
        o.set("h", Json::num(pg.h));
        o.set("textures", Json::num((double)S.src.pages[S.source_page[p]].slices.size()));
        Json slices = Json::array(); /* (the textures on the page and their boxes: an external painter's colour reference is made from them) */
        for (const Slice& sl : S.src.pages[S.source_page[p]].slices) {
            Json t = Json::object();
            t.set("key", Json::str(sl.key));
            Json box = Json::array();
            for (int b : sl.box)
                box.items.push_back(Json::num(b));
            t.set("box", box);
            slices.items.push_back(t);
        }
        o.set("slices", slices);
        pages.items.push_back(o);
    }
    j.set("pages", pages);
    Json layers = Json::array();
    for (const Layer& l : S.stack.layers) {
        Json o = Json::object();
        o.set("name", Json::str(l.name));
        o.set("id_colour", Json::str(hex_colour(l.id_colour)));
        o.set("visible", Json::boolean_(l.visible));
        o.set("opacity", Json::num(l.opacity));
        o.set("blend", Json::str(blend_name(l.blend)));
        o.set("mask_mode", Json::str(mask_mode_name(l.mask_mode)));
        o.set("mask_texels", Json::num(mask_texels(l)));
        Json attrs = Json::object();
        for (int a = 0; a < ATTRS; a++) {
            Json st = Json::object();
            st.set("set", Json::boolean_(l.attr[a].set));
            st.set("flat", Json::num(l.attr[a].flat));
            st.set("painted", Json::boolean_(painted(l.attr[a])));
            if (l.attr[a].ranged) {
                Json range = Json::array();
                range.items.push_back(Json::num(l.attr[a].lo)), range.items.push_back(Json::num(l.attr[a].hi));
                st.set("range", range);
                st.set("dir", Json::num(l.attr[a].dir));
            }
            attrs.set(attr_name((Attr)a), st);
        }
        o.set("attrs", attrs);
        o.set("vary", Json::num(l.vary));
        o.set("noise", Json::num(l.noise));
        o.set("detail", Json::str(l.detail));
        o.set("detail_id", Json::num(l.detail_id));
        Json rgb = Json::array();
        for (float c : l.emissive_rgb)
            rgb.items.push_back(Json::num(c));
        o.set("emissive_rgb", rgb);
        layers.items.push_back(o);
    }
    j.set("layers", layers);
    j.set("dirty", Json::boolean_(S.dirty));
    j.set("last_changed", Json::num(S.last_changed));
    j.set("undo_depth", Json::num((double)S.undo.size()));
    j.set("redo_depth", Json::num((double)S.redo.size()));
    if (!S.undo.empty())
        j.set("undo_label", Json::str(S.undo.back().label));
    if (!S.redo.empty())
        j.set("redo_label", Json::str(S.redo.back().label));
    if (!S.save_error.empty())
        j.set("save_error", Json::str(S.save_error));
    return compact(j);
}

/* Autosave after an edit; a failed save is reported and the edit stays in memory. */
std::string commit()
{
    S.dirty = true;
    S.save_error.clear();
    std::string error;
    if (!save(S.stack, &error)) {
        S.save_error = error;
        return "the edit is made but the stack could not be saved: " + error;
    }
    return "";
}

/* The page number a label names (m<key>_p<page>_c<clut>), -1 when it names none. */
int label_page(const std::string& label)
{
    size_t at = label.find("_p");
    int page = -1;
    return at != std::string::npos && sscanf(label.c_str() + at + 2, "%d", &page) == 1 ? page : -1;
}
/* Which stack the picture opens: the one for its palette when there is one, else the model's own (made for every palette), else, for a new one,
 * the picture's palette (or the model's, when the picture has no single palette). */
void choose_stack(const ModelSource& src, std::string* id, std::string* scope)
{
    auto existing = list_stacks();
    auto has = [&](const std::string& what) { return std::find(existing.begin(), existing.end(), what) != existing.end(); };
    if (!src.palette_key.empty() && has(stack_id(src.key, src.palette_key)))
        *scope = src.palette_key;
    else if (has(src.key))
        scope->clear();
    else
        *scope = src.palette_key;
    *id = stack_id(src.key, *scope);
}

std::string open_stack()
{
    ModelSource src;
    std::string why;
    if (!studio_layers_source(&src, &why))
        return S.open ? "" : why; /* (an open stack stays open while a new picture is on its way) */
    std::string id, scope;
    choose_stack(src, &id, &scope);
    if (S.open && S.src.key == src.key && S.id == id) {
        S.src.pages = src.pages; /* (the textures the picture has now) */
        S.src.palette_key = src.palette_key, S.src.palette_name = src.palette_name;
        return "";
    }
    if (S.open)
        clear_live_all();
    S = State();
    S.src = src;
    S.id = id, S.scope = scope; /* (the stack's own scope: the live maps, the entries and the bake follow it) */
    Stack stack;
    std::string error;
    std::vector<int> map;
    std::vector<PageSource> usable;
    for (const PageSource& ps : src.pages)
        if (!ps.slices.empty())
            usable.push_back(ps);
    S.src.pages = usable;
    auto fail = [&](const std::string& why_not) {
        S.id.clear(), S.scope.clear();
        return why_not;
    };
    if (usable.empty())
        return fail("the model has no textures to put layers on");
    auto existing = list_stacks();
    if (std::find(existing.begin(), existing.end(), id) != existing.end()) {
        if (!load(id, &stack, &error))
            return fail("the stack of model " + id + " exists but cannot be read (left as it is): " + error);
        std::vector<char> taken(usable.size(), 0);
        for (const Page& pg : stack.pages) {
            int found = -1;
            for (size_t i = 0; i < usable.size(); i++)
                if (!taken[i] && page_label(src.key, usable[i].page, usable[i].clut) == pg.label)
                    found = (int)i;
            /* (a stack made for every palette names the palette its picture had; another palette of the model's texture is the same page) */
            if (found < 0 && stack.palette_key.empty()) {
                int same = 0;
                for (size_t i = 0; i < usable.size(); i++)
                    if (!taken[i] && usable[i].page == label_page(pg.label))
                        found = (int)i, same++;
                if (same != 1)
                    found = -1;
            }
            if (found < 0)
                return fail("the stack of model " + id + " has a page (" + pg.label + ") this model does not show now; the stack is left as it is");
            taken[(size_t)found] = 1;
            map.push_back(found);
        }
    } else {
        stack.model_key = src.key, stack.model_legacy = src.legacy, stack.palette_key = scope;
        for (size_t i = 0; i < usable.size(); i++) {
            stack.pages.push_back(snapshot_page(usable[i]));
            map.push_back((int)i);
        }
        if (!save(stack, &error))
            return fail("cannot save the new stack: " + error);
    }
    S.stack = std::move(stack);
    S.source_page = map;
    S.evaluated.assign(S.stack.pages.size(), Result());
    S.pushed.assign(S.stack.pages.size(), std::array<bool, ATTRS>{ false, false, false, false });
    S.pushed_rgb.assign(S.stack.pages.size(), 0);
    S.pushed_detail.assign(S.stack.pages.size(), 0);
    S.open = true;
    presets_loaded = false;
    if (!V.radius_set)
        V.radius = S.src.screen_radius, V.radius_set = true;
    if (!V.shapes_set) {
        V.fill_by = S.src.fill_by == "island" ? ViewState::island : S.src.fill_by == "polygon" ? ViewState::polygon : S.src.fill_by == "colour" ? ViewState::colour : ViewState::region;
        V.colour_tolerance = std::min(std::max(S.src.fill_colour_tolerance, 0), 255), V.contiguous = S.src.fill_contiguous;
        V.tolerance = std::min(std::max(S.src.fill_tolerance, 0), 255), V.outline = S.src.shape_outline, V.polygons = S.src.polygons_on, V.shapes_set = true;
    }
    if (!V.brush_set)
        V.size = S.src.brush_size, V.hardness = S.src.brush_hardness, V.flow = S.src.brush_flow, V.brush_set = true;
    V.page = std::min(V.page, (int)S.stack.pages.size() - 1);
    V.layer = std::min(V.layer, std::max((int)S.stack.layers.size() - 1, 0));
    mask_tick();
    refresh_all();
    return "";
}

/* Back to the shipped stack: the user's copy is removed and the shipped one opens (the history of the open one goes with the copy). */
std::string revert_stack()
{
    if (!S.open)
        return "no stack is open";
    std::string error;
    if (!revert_to_shipped(S.id, &error))
        return error;
    clear_live_all();
    S = State();
    return open_stack();
}

/* Autoload (layers.autoload in studio.json): the summoned model's saved stack opens by itself once its picture has landed; a model without one
 * closes the open stack (no stack is ever made here: that is the button's). A stack that cannot be opened keeps its error here and in the panel. */
std::string autoload_error;
std::string autoload_seen;  /* the summoned key and palette the last pass resolved (opened, closed, or failed: not retried until the model changes) */

void autoload_tick()
{
    std::string key, palette;
    bool enabled = true;
    if (!studio_layers_summoned_key(&key, &palette, &enabled) || !enabled || key.empty() || key + "/" + palette == autoload_seen)
        return;
    ModelSource src;
    std::string why;
    if (!studio_layers_source(&src, &why))
        return; /* (the picture is on its way: try again next frame) */
    const std::string seen = key + "/" + palette;
    std::string id, scope;
    choose_stack(src, &id, &scope);
    if (S.open && S.id == id) {
        autoload_seen = seen;
        return;
    }
    auto existing = list_stacks();
    if (std::find(existing.begin(), existing.end(), id) == existing.end()) {
        if (S.open)
            clear_live_all(), S = State();
        autoload_seen = seen, autoload_error.clear(), V.message.clear(), g_redraw = true;
        return;
    }
    autoload_seen = seen;
    autoload_error = open_stack();
    V.message = autoload_error;
    g_redraw = true;
}

/* ------------------------------------------------------------------ presets */

struct Preset {
    std::string id;
    bool has[ATTRS] = { false, false, false, false };
    float value[ATTRS] = { 0, 0, 0, 0 };
    bool has_rgb = false;
    float rgb[3] = { 1, 1, 1 };
    bool ranged[ATTRS] = { false, false, false, false }; /* <attr>_range [lo, hi]: Vary by texture moves the flat value inside it */
    float lo[ATTRS] = { 0, 0, 0, 0 }, hi[ATTRS] = { 0, 0, 0, 0 };
    float dir[ATTRS] = { -1, 1, 1, 1 }; /* vary_dir: a bright texel goes to hi (+1) or lo (-1); roughness defaults to -1 (bright is smoother) */
    float vary = 0, noise = 0;
    std::string detail; /* the detail binding the preset carries (material detail), "" none */
};
bool read_json(const std::string& path, Json& out)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    std::string text;
    char buf[8192];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        text.append(buf, n);
    fclose(f);
    return prefab::json_parse(text.c_str(), out);
}
std::vector<Preset> presets()
{
    const char* shipped = getenv("ROOD_PAINT_PRESETS");
    const char* user = getenv("ROOD_PAINT_PRESETS_USER");
    const char* lights = getenv("ROOD_LIGHTS");
    std::vector<std::string> files = { shipped && *shipped ? shipped : "pc/assets/materials/paint-presets.json",
        user && *user ? user : std::string(lights && *lights ? lights : "pc/user/lighting") + "/paint-presets.json" };
    std::vector<Preset> out;
    for (const std::string& file : files) {
        Json j;
        if (!read_json(file, j) || j.type != Json::Object)
            continue;
        const Json* list = j.get("presets");
        if (!list || list->type != Json::Array)
            continue;
        for (const Json& e : list->items) {
            const Json* id = e.get("id");
            if (!id || id->type != Json::String)
                continue;
            out.erase(std::remove_if(out.begin(), out.end(), [&](const Preset& p) { return p.id == id->string; }), out.end());
            const Json* off = e.get("disabled");
            if (off && off->type == Json::Bool && off->boolean)
                continue;
            Preset p;
            p.id = id->string;
            for (int a = 0; a < ATTRS; a++)
                if (const Json* v = e.get(attr_name((Attr)a)); v && v->type == Json::Number)
                    p.has[a] = true, p.value[a] = (float)v->number;
            auto clamp01f = [](double v) { return (float)std::min(std::max(v, 0.0), 1.0); };
            for (int a = 0; a < ATTRS; a++) {
                const std::string name = attr_name((Attr)a);
                if (const Json* r = e.get((name + "_range").c_str()); r && r->type == Json::Array && r->items.size() == 2 && p.has[a]) {
                    p.ranged[a] = true;
                    p.lo[a] = clamp01f(std::min(r->items[0].number, r->items[1].number));
                    p.hi[a] = clamp01f(std::max(r->items[0].number, r->items[1].number));
                }
                if (const Json* d = e.get("vary_dir"); d && d->type == Json::Object)
                    if (const Json* v = d->get(name.c_str()); v && v->type == Json::Number && v->number != 0)
                        p.dir[a] = v->number < 0 ? -1.0f : 1.0f;
            }
            if (const Json* v = e.get("vary"); v && v->type == Json::Number)
                p.vary = clamp01f(v->number);
            if (const Json* v = e.get("noise"); v && v->type == Json::Number)
                p.noise = clamp01f(v->number);
            if (const Json* d = e.get("detail_binding"); d && d->type == Json::String)
                p.detail = d->string;
            if (const Json* c = e.get("emissive_rgb"); c && c->type == Json::Array && c->items.size() == 3) {
                p.has_rgb = true;
                for (int k = 0; k < 3; k++)
                    p.rgb[k] = (float)c->items[k].number;
            }
            out.push_back(p);
        }
    }
    return out;
}

/* ------------------------------------------------------------------ the ops */

bool flag(const Json& p, const char* key, bool fallback)
{
    const Json* j = p.get(key);
    return j ? (j->type == Json::Bool ? j->boolean : j->number != 0) : fallback;
}
bool number(const Json& p, const char* key, double* out)
{
    const Json* j = p.get(key);
    return j && j->type == Json::Number ? (*out = j->number, true) : false;
}
std::string text(const Json& p, const char* key)
{
    const Json* j = p.get(key);
    return j && j->type == Json::String ? j->string : "";
}
bool attr_of(const std::string& name, int* out)
{
    for (int a = 0; a < ATTRS; a++)
        if (name == attr_name((Attr)a))
            return *out = a, true;
    return false;
}

std::string layer_index(const Json& p, int* out)
{
    double v;
    if (!number(p, "layer", &v) || v < 0 || v >= (double)S.stack.layers.size())
        return "layer: a layer index (0 is the bottom, " + std::to_string(S.stack.layers.size()) + " layers)";
    *out = (int)v;
    return "";
}
std::string page_index(const Json& p, int* out)
{
    double v = 0;
    number(p, "page", &v);
    if (v < 0 || v >= (double)S.stack.pages.size())
        return "page: an index below " + std::to_string(S.stack.pages.size());
    *out = (int)v;
    return "";
}

Json mask_entry_status(const Json& recipe)
{
    Json status = Json::object();
    if (!S.mask_mesh) {
        status.set("state", Json::str("waiting_for_mesh"));
        return status;
    }
    const std::string key = mask_result_key(recipe);
    auto found = S.mask_results.find(key);
    if (found == S.mask_results.end()) {
        bool running = mask_job.future.valid() && mask_job.folder == stack_dir(S.id) && mask_job.key == key;
        status.set("state", Json::str(running ? "baking" : "queued"));
        status.set("progress", Json::num(running ? mask_job.progress->load() : 0));
        return status;
    }
    const auto& result = found->second;
    status.set("state", Json::str(result.error.empty() ? "ready" : "error"));
    if (!result.error.empty())
        status.set("error", Json::str(result.error));
    if (!result.warning.empty())
        status.set("warning", Json::str(result.warning));
    status.set("cache_key", Json::str(studio_mask_bake::raw_key(S.mask_mesh_hash, recipe)));
    status.set("cached", Json::boolean_(result.cached));
    Json stats = Json::object();
    stats.set("texels_covered", Json::num(result.stats.covered));
    stats.set("mean", Json::num(result.stats.mean));
    stats.set("min", Json::num(result.stats.min));
    stats.set("max", Json::num(result.stats.max));
    stats.set("ms", Json::num(result.ms));
    status.set("stats", stats);
    return status;
}

Json mask_status(const Layer& layer)
{
    Json status = Json::object();
    std::vector<Json> recipes;
    std::string error;
    if (!studio_mask_bake::resolve_sources(layer.mask_source, recipes, error)) {
        status.set("state", Json::str("error"));
        status.set("error", Json::str(error));
    } else if (recipes.empty()) {
        status.set("state", Json::str("none"));
    } else if (recipes.size() == 1) {
        status = mask_entry_status(recipes.front());
    } else {
        Json entries = Json::array();
        std::string state = "ready";
        double progress = 0;
        for (const Json& recipe : recipes) {
            Json entry = mask_entry_status(recipe);
            const std::string current = text(entry, "state");
            if (current == "error") {
                state = current;
                status.set("error", *entry.get("error"));
            } else if (state != "error" && (state == "ready" || current == "baking")) {
                state = current;
            }
            if (current == "ready")
                progress += 1;
            else if (const Json* p = entry.get("progress"))
                progress += p->number;
            entries.items.push_back(std::move(entry));
        }
        status.set("state", Json::str(state));
        status.set("progress", Json::num(progress / recipes.size()));
        status.set("entries", entries);
    }
    status.set("source", layer.mask_source);
    return status;
}

std::string mask_source_rpc(const Json& params, int li, std::string* result)
{
    Layer& layer = S.stack.layers[li];
    std::string action = text(params, "mode");
    bool no_op = false;
    if (action == "set") {
        Json recipe = layer.mask_source;
        const Json* source = params.get("source");
        const Json* sources = params.get("sources");
        if (source && sources)
            return "set either source or sources";
        if (sources) {
            if (sources->type != Json::Array)
                return "sources must be an array";
            recipe = sources->items.empty() ? Json() : *sources;
        } else if (source) {
            if (source->type != Json::Null && source->type != Json::Object)
                return "source must be an object or null";
            recipe = *source;
        } else {
            if (recipe.type == Json::Array)
                return "use sources to edit a multi-source layer";
            if (recipe.type == Json::Null)
                recipe = Json::object();
            if (const Json* kind = params.get("kind")) {
                if (kind->type == Json::String && kind->string != text(recipe, "kind"))
                    recipe = Json::object();
                recipe.set("kind", *kind);
            }
            for (const char* group : {"params", "adjust"}) {
                if (const Json* patch = params.get(group)) {
                    if (patch->type != Json::Object)
                        return std::string(group) + " must be an object";
                    const Json* existing = recipe.get(group);
                    Json merged = existing ? *existing : Json::object();
                    for (const auto& [key, value] : patch->members)
                        merged.set(key.c_str(), value);
                    recipe.set(group, merged);
                }
            }
        }
        if (text(recipe, "kind") == "none")
            recipe = Json();
        if (recipe.type != Json::Null) {
            std::vector<Json> normalized;
            std::string error;
            if (!studio_mask_bake::resolve_sources(recipe, normalized, error))
                return error;
            if (normalized.size() == 1)
                recipe = std::move(normalized.front());
            else
                recipe.items = std::move(normalized);
        }
        bool fill = flag(params, "fill_mask", false);
        if (fill && recipe.type == Json::Null)
            return "a generated source is required to fill the painted mask";
        if (fill || compact(recipe) != compact(layer.mask_source)) {
            Edit edit;
            edit.layer = li;
            edit.before = layer;
            edit.label = "Mask source of " + layer.name;
            layer.mask_source = std::move(recipe);
            layer.generated_sources.clear();
            g_redraw = true;
            if (fill) {
                layer.mask.clear();
                for (const Page& page : S.stack.pages)
                    layer.mask.push_back({page.w, page.h, std::vector<uint8_t>((size_t)page.w*page.h, 255)});
            }
            edit.after = layer;
            record(std::move(edit));
            refresh_all();
            if (std::string error = commit(); !error.empty())
                return error;
        }
    } else if (action == "rebuild") {
        if (layer.mask_source.type == Json::Null)
            return "this layer has no generated mask source";
        std::vector<Json> recipes;
        std::string error;
        if (!studio_mask_bake::resolve_sources(layer.mask_source, recipes, error))
            return error;
        if (prepare_mask_mesh()) {
            no_op = true;
            for (const Json& recipe : recipes) {
                auto it = S.mask_results.find(mask_result_key(recipe));
                if (it == S.mask_results.end()) {
                    no_op = false;
                } else if (!it->second.error.empty() || !it->second.warning.empty()) {
                    S.mask_results.erase(it);
                    no_op = false;
                }
            }
        }
    } else if (!action.empty() && action != "get") {
        return "mask_source mode: set, get or rebuild";
    }
    mask_tick();
    Json status = mask_status(layer);
    if (action == "rebuild")
        status.set("no_op", Json::boolean_(no_op));
    *result = ",\"mask_source\":" + compact(status);
    return "";
}

/* A plane (or a rect of it: params `rect` [x, y, w, h]) as one RPC value; a reply is one line of at most 64 KB, so at most 30000 texels. */
std::string plane_reply(const Json& params, const uint8_t* data, int w, int h, const std::string& extra, std::string* result, int comp = 1)
{
    int rx = 0, ry = 0, rw = w, rh = h;
    if (const Json* r = params.get("rect")) {
        if (r->type != Json::Array || r->items.size() != 4)
            return "rect: [x, y, w, h]";
        rx = (int)r->items[0].number, ry = (int)r->items[1].number, rw = (int)r->items[2].number, rh = (int)r->items[3].number;
    }
    if (rx < 0 || ry < 0 || rw < 1 || rh < 1 || rx + rw > w || ry + rh > h)
        return "rect: inside the " + std::to_string(w) + " x " + std::to_string(h) + " plane";
    if ((long)rw * rh > 30000)
        return "the plane is too big for one reply: ask a rect of at most 30000 texels (rect: [x, y, w, h])";
    std::vector<uint8_t> crop((size_t)rw * rh * comp);
    for (int y = 0; y < rh; y++)
        memcpy(&crop[(size_t)y * rw * comp], data + ((size_t)(ry + y) * w + rx) * comp, (size_t)rw * comp);
    *result = ",\"plane\":{\"w\":" + std::to_string(rw) + ",\"h\":" + std::to_string(rh) + ",\"x\":" + std::to_string(rx) + ",\"y\":"
        + std::to_string(ry) + extra + ",\"data\":\"" + base64(crop.data(), crop.size()) + "\"}";
    return "";
}

void texel_samples(Json& j); /* (below: the view's report of a texel of each kind) */
void used_area(int page, float out[4]); /* (below: the texels the model's textures use on a page) */

std::string view_rpc(const Json& p, std::string* result)
{
    if (std::string v = text(p, "view"); !v.empty()) {
        if (v == "model")
            V.view = ViewState::model;
        else if (v == "texture")
            V.view = ViewState::texture;
        else if (v == "split")
            V.view = ViewState::split;
        else
            return "view: model, texture or split";
    }
    if (std::string m = text(p, "show"); !m.empty() || !(m = text(p, "mode")).empty()) {
        if (m == "lit")
            V.display = 0;
        else if (m == "id")
            V.display = 1;
        else if (m == "channel")
            V.display = 2;
        else
            return "show: lit, id or channel";
    }
    if (std::string a = text(p, "attr"); !a.empty() && !attr_of(a, &V.channel))
        return "attr: roughness, metal, height or emissive";
    if (std::string t = text(p, "tool"); !t.empty()) {
        if (t == "off" || t == "none")
            V.tool = ViewState::off;
        else if (t == "brush")
            V.tool = ViewState::brush;
        else if (t == "fill" || t == "island")
            V.tool = ViewState::fill;
        else if (t == "rect")
            V.tool = ViewState::rect;
        else if (t == "line")
            V.tool = ViewState::line;
        else
            return "tool: off, brush, fill, rect or line";
    }
    if (std::string b = text(p, "by"); !b.empty() || !(b = text(p, "fill_by")).empty()) {
        if (b == "region")
            V.fill_by = ViewState::region;
        else if (b == "island")
            V.fill_by = ViewState::island;
        else if (b == "polygon")
            V.fill_by = ViewState::polygon;
        else if (b == "colour" || b == "color")
            V.fill_by = ViewState::colour;
        else
            return "by: region, island, polygon or colour";
        V.shapes_set = true;
    }
    if (std::string t = text(p, "target"); !t.empty()) {
        if (t == "mask")
            V.target = -1;
        else if (!attr_of(t, &V.target))
            return "target: mask, roughness, metal, height or emissive";
    }
    double v;
    if (number(p, "page", &v))
        V.page = std::max(0, S.open ? std::min((int)v, (int)S.stack.pages.size() - 1) : (int)v);
    if (number(p, "layer", &v))
        V.layer = std::max(0, S.open ? std::min((int)v, std::max((int)S.stack.layers.size() - 1, 0)) : (int)v);
    if (number(p, "size", &v))
        V.size = (float)std::max(v, 0.0), V.brush_set = true;
    if (number(p, "radius", &v))
        V.radius = (float)std::max(v, 0.0), V.radius_set = true;
    if (number(p, "hardness", &v))
        V.hardness = (float)std::min(std::max(v, 0.0), 1.0), V.brush_set = true;
    if (number(p, "flow", &v))
        V.flow = (float)std::min(std::max(v, 0.0), 1.0), V.brush_set = true;
    if (number(p, "value", &v))
        V.value = (float)std::min(std::max(v, 0.0), 1.0);
    if (number(p, "zoom", &v))
        V.zoom = (float)std::max(v, 0.01);
    if (const Json* pan = p.get("pan"); pan && pan->type == Json::Array && pan->items.size() == 2)
        V.pan[0] = (float)pan->items[0].number, V.pan[1] = (float)pan->items[1].number;
    if (number(p, "tolerance", &v))
        V.tolerance = (int)std::min(std::max(v, 0.0), 255.0), V.shapes_set = true;
    if (p.get("outline"))
        V.outline = flag(p, "outline", false), V.shapes_set = true;
    if (number(p, "colour_tolerance", &v))
        V.colour_tolerance = (int)std::min(std::max(v, 0.0), 255.0), V.shapes_set = true;
    if (p.get("contiguous"))
        V.contiguous = flag(p, "contiguous", false), V.shapes_set = true;
    if (p.get("polygons"))
        V.polygons = flag(p, "polygons", false), V.shapes_set = true;
    if (p.get("erase"))
        V.erase = flag(p, "erase", false);
    if (p.get("mask_overlay"))
        V.mask_overlay = flag(p, "mask_overlay", false);
    if (p.get("generated_preview"))
        V.generated_preview = flag(p, "generated_preview", false);
    if (std::string b = text(p, "backdrop"); !b.empty()) {
        if (b != "dark" && b != "light" && b != "checker")
            return "backdrop: dark, light or checker";
        S.src.view_backdrop = b == "light" ? 1 : b == "checker" ? 2 : 0;
        studio_layers_user_set_text("layers.view.backdrop", b);
    }
    if (std::string b = text(p, "split_layout"); !b.empty()) {
        if (b != "below" && b != "right")
            return "split_layout: below or right";
        S.src.view_split_below = b == "below";
        studio_layers_user_set_text("layers.view.split_layout", b);
    }
    if (p.get("transparency")) {
        S.src.view_transparency = flag(p, "transparency", true);
        studio_layers_user_set("layers.view.transparency", S.src.view_transparency ? 1 : 0);
    }
    static const char* const views[] = { "model", "texture", "split" };
    static const char* const tools[] = { "off", "brush", "fill", "rect", "line" };
    static const char* const bys[] = { "region", "island", "polygon", "colour" };
    Json j = Json::object();
    j.set("view", Json::str(views[V.view]));
    j.set("show", Json::str(V.display == 0 ? "lit" : V.display == 1 ? "id" : "channel"));
    j.set("attr", Json::str(attr_name((Attr)V.channel)));
    j.set("tool", Json::str(tools[V.tool]));
    j.set("by", Json::str(bys[V.fill_by]));
    j.set("tolerance", Json::num(V.tolerance));
    j.set("colour_tolerance", Json::num(V.colour_tolerance));
    j.set("contiguous", Json::boolean_(V.contiguous));
    j.set("colour_preview", Json::num(P.page >= 0 ? P.count : -1)); /* the texels Fill by Colour's hover shows (-1: no preview) */
    j.set("outline", Json::boolean_(V.outline));
    j.set("polygons", Json::boolean_(V.polygons));
    j.set("target", Json::str(V.target < 0 ? "mask" : attr_name((Attr)V.target)));
    j.set("page", Json::num(V.page));
    j.set("layer", Json::num(V.layer));
    j.set("erase", Json::boolean_(V.erase));
    j.set("mask_overlay", Json::boolean_(V.mask_overlay));
    j.set("generated_preview", Json::boolean_(V.generated_preview));
    j.set("backdrop", Json::str(S.src.view_backdrop == 1 ? "light" : S.src.view_backdrop == 2 ? "checker" : "dark"));
    j.set("transparency", Json::boolean_(S.src.view_transparency));
    j.set("size", Json::num(V.size));
    j.set("radius", Json::num(V.radius));
    j.set("hardness", Json::num(V.hardness));
    j.set("flow", Json::num(V.flow));
    j.set("value", Json::num(V.value));
    j.set("zoom", Json::num(V.zoom));
    j.set("split", Json::num(S.src.view_split));
    j.set("split_layout", Json::str(S.src.view_split_below ? "below" : "right"));
    {
        Json h = Json::object();
        h.set("on", Json::boolean_(H.on));
        if (H.on) {
            h.set("from", Json::str(H.from_model ? "model" : "texture"));
            h.set("page", Json::num(H.page)), h.set("gpu_page", Json::num(H.gpu_page)), h.set("clut", Json::num(H.clut));
            h.set("x", Json::num(H.x)), h.set("y", Json::num(H.y));
            h.set("places", Json::num(H.places)), h.set("visible", Json::num(H.visible));
        }
        j.set("hover", h);
        Json t = Json::object();
        t.set("valid", Json::boolean_(TV.valid));
        if (TV.valid) {
            for (const char* k : { "x0", "y0", "x1", "y1", "scale", "ox", "oy" }) {
                const float v = !strcmp(k, "x0") ? TV.x0 : !strcmp(k, "y0") ? TV.y0 : !strcmp(k, "x1") ? TV.x1 : !strcmp(k, "y1") ? TV.y1 : !strcmp(k, "scale") ? TV.scale : !strcmp(k, "ox") ? TV.ox : TV.oy;
                t.set(k, Json::num(v));
            }
        }
        j.set("texture", t);
        Json n = Json::array();
        for (float v : g_name_rect)
            n.items.push_back(Json::num(v));
        j.set("name_field", n);
        Json del = Json::array();
        for (float v : g_delete_rect)
            del.items.push_back(Json::num(v));
        j.set("delete_button", del);
        j.set("typing", Json::boolean_(ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput));
    }
    texel_samples(j);
    if (S.open) { /* the part of the page the texture view frames at zoom 1 */
        float area[4];
        used_area(V.page, area);
        Json a = Json::array();
        for (float v : area)
            a.items.push_back(Json::num(v));
        j.set("area", a);
    }
    *result = ",\"view\":" + compact(j);
    return "";
}

std::string op_set(const Json& p, int li)
{
    Layer& l = S.stack.layers[li];
    if (const Json* v = p.get("name"); v && v->type == Json::String)
        l.name = v->string;
    if (std::string c = text(p, "id_colour"); !c.empty() && !parse_colour(c, &l.id_colour))
        return "id_colour: #rrggbb";
    if (p.get("visible"))
        l.visible = flag(p, "visible", true);
    double v;
    if (number(p, "opacity", &v))
        l.opacity = (float)std::min(std::max(v, 0.0), 1.0);
    if (std::string b = text(p, "blend"); !b.empty() && !blend_from_name(b, &l.blend))
        return "blend: normal, add, subtract, multiply, screen, max or min";
    if (std::string m = text(p, "mask_mode"); !m.empty() && !mask_mode_from_name(m, &l.mask_mode))
        return "mask_mode: own, clip, subtract or intersect";
    if (const Json* c = p.get("emissive_rgb")) {
        if (c->type != Json::Array || c->items.size() != 3)
            return "emissive_rgb: [r, g, b] 0..1";
        for (int k = 0; k < 3; k++)
            l.emissive_rgb[k] = (float)std::min(std::max(c->items[k].number, 0.0), 1.0);
    }
    if (const Json* d = p.get("detail")) { /* a binding of material-detail.json by name; "" or null: none */
        if (d->type == Json::Null || (d->type == Json::String && d->string.empty()))
            l.detail.clear();
        else if (d->type == Json::String && detail::binding_id(d->string) > 0)
            l.detail = d->string;
        else
            return "detail: the name of a binding in material-detail.json, or \"\" for none";
    }
    if (number(p, "vary", &v))
        l.vary = (float)std::min(std::max(v, 0.0), 1.0);
    if (number(p, "noise", &v))
        l.noise = (float)std::min(std::max(v, 0.0), 1.0);
    if (std::string an = text(p, "attr"); !an.empty()) {
        int a;
        if (!attr_of(an, &a))
            return "attr: roughness, metal, height or emissive";
        if (number(p, "flat", &v))
            l.attr[a].flat = (float)std::min(std::max(v, 0.0), 1.0), l.attr[a].set = true;
        if (const Json* r = p.get("range")) { /* [lo, hi]: Vary by texture moves the flat value inside it; null or [] takes the range away */
            if (r->type == Json::Array && r->items.size() == 2) {
                l.attr[a].ranged = true;
                l.attr[a].lo = (float)std::min(std::max(std::min(r->items[0].number, r->items[1].number), 0.0), 1.0);
                l.attr[a].hi = (float)std::min(std::max(std::max(r->items[0].number, r->items[1].number), 0.0), 1.0);
                l.attr[a].set = true;
            } else if (r->type == Json::Null || (r->type == Json::Array && r->items.empty()))
                l.attr[a].ranged = false;
            else
                return "range: [lo, hi] 0..1, or null for none";
        }
        if (number(p, "dir", &v))
            l.attr[a].dir = v < 0 ? -1.0f : 1.0f;
        if (p.get("set"))
            l.attr[a].set = flag(p, "set", true);
        if (flag(p, "clear_painted", false))
            for (Plane& t : l.attr[a].touched)
                std::fill(t.v.begin(), t.v.end(), 0);
    }
    return "";
}

/* The texels of a stroke or fill: (x, y, coverage) from `texels` ([[x, y, value]]: the value is the coverage), `dabs` ([[u, v], ...] with size,
 * hardness, flow: the round brush of studio_brush, the strongest coverage where dabs overlap), `island` ([x, y]: the UV island at the texel) or
 * `rect`; fill without them is the whole page. */
std::string brush_texels(const Json& p, int page, bool fill, double value, std::vector<std::array<int, 3>>* out, bool* soft)
{
    auto clamp255 = [](double v) { return (int)std::min(std::max(v, 0.0), 255.0); };
    *soft = false;
    if (const Json* dabs = p.get("dabs")) {
        if (dabs->type != Json::Array)
            return "dabs: [[u, v], ...] in texels";
        double size = S.src.brush_size, hard = S.src.brush_hardness, flow = S.src.brush_flow;
        number(p, "size", &size), number(p, "hardness", &hard), number(p, "flow", &flow);
        std::map<std::pair<int, int>, int> best;
        for (const Json& d : dabs->items) {
            if (d.type != Json::Array || d.items.size() < 2)
                return "dabs: [[u, v], ...] in texels";
            for (const studio_brush::Texel& t : studio_brush::dab_2d((float)d.items[0].number, (float)d.items[1].number, (float)size, (float)hard, (float)flow)) {
                int& c = best[{ t.x, t.y }];
                c = std::max(c, t.cover);
            }
        }
        for (const auto& kv : best)
            out->push_back({ kv.first.first, kv.first.second, kv.second });
        *soft = true;
        return "";
    }
    if (!fill && p.get("rect")) { /* rect: [x0, y0, x1, y1], the two corner texels (both inside the box); outline: its border of `width` texels */
        const Json* r = p.get("rect");
        if (r->type != Json::Array || r->items.size() != 4)
            return "rect: [x0, y0, x1, y1], the corner texels";
        int xa = (int)r->items[0].number, ya = (int)r->items[1].number, xb = (int)r->items[2].number, yb = (int)r->items[3].number;
        if (xa > xb)
            std::swap(xa, xb);
        if (ya > yb)
            std::swap(ya, yb);
        double width = std::max(1.0, (double)std::round(S.src.brush_size)); /* (the outline's width in texels) */
        number(p, "size", &width), number(p, "width", &width);
        const int w = std::max(1, (int)std::lround(width));
        const bool outline = flag(p, "outline", false);
        for (int y = std::max(ya, 0); y <= std::min(yb, PAGE - 1); y++)
            for (int x = std::max(xa, 0); x <= std::min(xb, PAGE - 1); x++)
                if (!outline || x < xa + w || x > xb - w || y < ya + w || y > yb - w)
                    out->push_back({ x, y, clamp255(value) });
        return "";
    }
    if (!fill && p.get("line")) { /* line: [x0, y0, x1, y1], the end texels; width, hardness, flow as the brush's (round dabs along the line) */
        const Json* l = p.get("line");
        if (l->type != Json::Array || l->items.size() != 4)
            return "line: [x0, y0, x1, y1], the end texels";
        double size = S.src.brush_size, hard = S.src.brush_hardness, flow = S.src.brush_flow;
        number(p, "width", &size), number(p, "size", &size), number(p, "hardness", &hard), number(p, "flow", &flow);
        const float x0 = (float)l->items[0].number + 0.5f, y0 = (float)l->items[1].number + 0.5f, x1 = (float)l->items[2].number + 0.5f, y1 = (float)l->items[3].number + 0.5f;
        const float step = std::max(0.25f, (float)size * 0.1f), len = hypotf(x1 - x0, y1 - y0);
        const int n = std::min(4096, (int)std::ceil(len / step));
        std::map<std::pair<int, int>, int> best;
        for (int i = 0; i <= n; i++) {
            const float t = n ? (float)i / n : 0.0f;
            for (const studio_brush::Texel& tx : studio_brush::dab_2d(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, (float)size, (float)hard, (float)flow)) {
                int& c = best[{ tx.x, tx.y }];
                c = std::max(c, tx.cover);
            }
        }
        for (const auto& kv : best)
            out->push_back({ kv.first.first, kv.first.second, kv.second });
        *soft = true;
        return "";
    }
    if (!fill) {
        const Json* texels = p.get("texels");
        if (!texels || texels->type != Json::Array)
            return "texels: [[x, y, value 0..255], ...] (or dabs: [[u, v], ...])";
        for (const Json& t : texels->items) {
            if (t.type != Json::Array || t.items.size() < 2)
                return "texels: [[x, y, value 0..255], ...]";
            int x = (int)t.items[0].number, y = (int)t.items[1].number;
            if (x >= 0 && y >= 0 && x < PAGE && y < PAGE)
                out->push_back({ x, y, t.items.size() > 2 ? clamp255(t.items[2].number) : 255 });
        }
        return "";
    }
    if (const Json* isl = p.get("island")) {
        if (isl->type != Json::Array || isl->items.size() != 2)
            return "island: [x, y], a texel of the page";
        for (const auto& t : studio_brush::island(S.src.pages[S.source_page[page]].tris, (int)isl->items[0].number, (int)isl->items[1].number))
            out->push_back({ t.first, t.second, clamp255(value) });
        if (out->empty())
            return "island: no triangle of the model is at that texel of the page";
        return "";
    }
    int rx = 0, ry = 0, rw = PAGE, rh = PAGE;
    if (const Json* r = p.get("rect")) {
        if (r->type != Json::Array || r->items.size() != 4)
            return "rect: [x, y, w, h]";
        rx = (int)r->items[0].number, ry = (int)r->items[1].number, rw = (int)r->items[2].number, rh = (int)r->items[3].number;
    }
    for (int y = std::max(ry, 0); y < std::min(ry + rh, PAGE); y++)
        for (int x = std::max(rx, 0); x < std::min(rx + rw, PAGE); x++)
            out->push_back({ x, y, clamp255(value) });
    return "";
}

/* Paints `list` ((x, y, coverage) on page pi) into layer li's mask (a < 0) or attribute a, refreshes the maps and describes the change in *rec
 * (rec->label empty: no texel changed, or the change joined *join, the earlier edit of the same stroke on the same layer, page and plane). */
void paint_page(int li, int pi, int a, bool erase, double value, const std::vector<std::array<int, 3>>& list, bool soft, bool fill, Edit* join, Edit* rec,
    bool assign = false /* a mask texel takes exactly the value, up or down: an external painter's strokes */)
{
    Layer& l = S.stack.layers[li];
    Plane& mask = l.mask[pi];
    const Plane b_main = a < 0 ? mask : l.attr[a].value[pi], b_touched = a < 0 ? Plane() : l.attr[a].touched[pi];
    const bool b_set = a < 0 ? false : l.attr[a].set;
    int x0 = PAGE, y0 = PAGE, x1 = -1, y1 = -1;
    auto touch = [&](int x, int y, int v) {
        size_t i = (size_t)y * PAGE + x;
        if (a < 0) {
            int old = mask.v[i];
            mask.v[i] = (uint8_t)(assign && !erase ? v : erase ? old * (255 - v) / 255 : std::max(old, v));
        } else {
            AttrState& st = l.attr[a];
            st.touched[pi].v[i] = erase ? 0 : 255;
            if (!erase)
                st.value[pi].v[i] = (uint8_t)v;
        }
        x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
    };
    for (const auto& t : list) {
        if (a >= 0 && soft) { /* a brush moves a painted attribute toward the brush's value by its coverage; erasing takes the paint off where it is half or more */
            const AttrState& st = l.attr[a];
            double old = st.touched[pi].v[(size_t)t[1] * PAGE + t[0]] ? st.value[pi].v[(size_t)t[1] * PAGE + t[0]] : st.flat * 255.0;
            if (erase && t[2] < 128)
                continue;
            touch(t[0], t[1], (int)lround(old + (std::min(std::max(value, 0.0), 255.0) - old) * t[2] / 255.0));
        } else {
            touch(t[0], t[1], t[2]);
        }
    }
    S.last_changed += x1 < 0 ? 0 : (int)list.size();
    if (a >= 0 && x1 >= 0 && !erase)
        l.attr[a].set = true;
    if (x1 < 0) {
        rec->label.clear(); /* (no texel changed: no entry) */
        return;
    }
    Rect r = { x0, y0, x1 - x0 + 1, y1 - y0 + 1 };
    refresh(pi, r);
    rec->kind = Edit::rect, rec->layer = li, rec->page = pi, rec->attr = a, rec->r = r, rec->b_set = b_set;
    crop(b_main, r, &rec->b_main);
    crop(a < 0 ? mask : l.attr[a].value[pi], r, &rec->a_main);
    if (a >= 0) {
        crop(b_touched, r, &rec->b_touched);
        crop(l.attr[a].touched[pi], r, &rec->a_touched);
        rec->a_set = l.attr[a].set;
    }
    rec->label = std::string(fill ? "Fill " : "Paint ") + (a < 0 ? "mask" : attr_name((Attr)a)) + " of " + l.name;
    /* a stroke's later dabs join its first edit: one undo entry for the whole drag */
    if (join && join->kind == Edit::rect && join->layer == li && join->page == pi && join->attr == a) {
        Edit& prev = *join;
        Rect u = { std::min(prev.r.x, r.x), std::min(prev.r.y, r.y), 0, 0 };
        u.w = std::max(prev.r.x + prev.r.w, r.x + r.w) - u.x, u.h = std::max(prev.r.y + prev.r.h, r.y + r.h) - u.y;
        Edit merged = *rec;
        merged.label = prev.label, merged.r = u, merged.b_set = prev.b_set;
        Plane before = b_main;
        paste(before, prev.r, prev.b_main);
        crop(before, u, &merged.b_main);
        crop(a < 0 ? mask : l.attr[a].value[pi], u, &merged.a_main);
        if (a >= 0) {
            Plane before_t = b_touched;
            paste(before_t, prev.r, prev.b_touched);
            crop(before_t, u, &merged.b_touched);
            crop(l.attr[a].touched[pi], u, &merged.a_touched);
        }
        prev = std::move(merged);
        rec->label.clear(); /* (already in the history) */
    }
}

/* The page's texture as colours (ABGR) for the texture view: alpha 255 an opaque texel, TEXEL_CLEAR a texel inside a texture of the model that the game
 * leaves clear (PS1 colour 0), 0 a texel no texture of the model covers. (The game's semi-transparency bit is not in texture_rgba_box: not told apart.)
 * The colours are the game's own 15-bit PS1 colours widened to 8 bits, so two texels have one colour exactly when their PS1 colours are equal, whatever
 * palette entries they come from: Fill by Colour compares these (the palette index is not in the texture cache, and two entries of one colour are one
 * colour to the eye and to a mask). */

/* Page pi's texture colours into *out (PAGE * PAGE); false when the game has no texels for it yet. */
bool build_texels(int pi, std::vector<uint32_t>* out)
{
    const PageSource& ps = S.src.pages[S.source_page[pi]];
    out->assign((size_t)PAGE * PAGE, 0);
    std::vector<Slice> slices = ps.slices;
    std::stable_sort(slices.begin(), slices.end(), [](const Slice& a, const Slice& b) {
        return (a.box[2] - a.box[0]) * (a.box[3] - a.box[1]) > (b.box[2] - b.box[0]) * (b.box[3] - b.box[1]);
    });
    bool any = false;
    for (const Slice& s : slices) {
        uint8_t box[4] = { (uint8_t)s.box[0], (uint8_t)s.box[1], (uint8_t)s.box[2], (uint8_t)s.box[3] };
        int bw = s.box[2] - s.box[0] + 1, bh = s.box[3] - s.box[1] + 1;
        std::vector<uint8_t> rgba = emissive::texture_rgba_box(s.tpage, (unsigned)ps.clut, box);
        if (rgba.size() < (size_t)bw * bh * 4)
            continue;
        any = true;
        for (int y = 0; y < bh; y++)
            for (int x = 0; x < bw; x++) {
                int px = s.box[0] + x, py = s.box[1] + y;
                const uint8_t* c = &rgba[((size_t)y * bw + x) * 4];
                if (px < PAGE && py < PAGE)
                    (*out)[(size_t)py * PAGE + px] = c[3] ? IM_COL32(c[0], c[1], c[2], 255) : TEXEL_CLEAR;
            }
    }
    if (!any)
        out->clear();
    return any;
}

/* Fill by Colour's selection: the texels of page pi whose texture colour is within `tolerance` (0..255: the largest difference of a colour channel;
 * 0 is the same colour) of the colour of texel (x, y); on the whole page, or with `contiguous` the 4-connected ones from that texel that the model's
 * triangles cover (it stops at the edge of the UV islands). Only texels of the model's textures count: a clear texel selects the clear texels, a
 * texel outside every texture selects nothing (the reason is returned). *sel gets 255 for each selected texel. */
std::string colour_select(int pi, int x, int y, int tolerance, bool contiguous, std::vector<uint8_t>* sel, int* count)
{
    static std::string key; /* (the page's texture as of the last call: it only changes with the model's textures) */
    static int page = -1;
    static size_t slices = 0;
    static std::vector<uint32_t> tex;
    const size_t n = S.src.pages[S.source_page[pi]].slices.size();
    if (key != S.id || page != pi || slices != n || tex.empty()) {
        if (!build_texels(pi, &tex))
            return "the page's texture is not ready yet";
        key = S.id, page = pi, slices = n;
    }
    if (x < 0 || y < 0 || x >= PAGE || y >= PAGE)
        return "at: a texel of the page";
    const uint32_t want = tex[(size_t)y * PAGE + x];
    if (!want)
        return "at: no texture of the model is at that texel";
    tolerance = std::min(std::max(tolerance, 0), 255);
    auto match = [&](uint32_t c) {
        if (!c)
            return false;
        if (want == TEXEL_CLEAR || c == TEXEL_CLEAR)
            return c == want;
        for (int k = 0; k < 3; k++)
            if (std::abs((int)(c >> (8 * k) & 255) - (int)(want >> (8 * k) & 255)) > tolerance)
                return false;
        return true;
    };
    sel->assign((size_t)PAGE * PAGE, 0);
    *count = 0;
    if (!contiguous) {
        for (size_t i = 0; i < tex.size(); i++)
            if (match(tex[i]))
                (*sel)[i] = 255, ++*count;
        return "";
    }
    const std::vector<uint8_t> cov = studio_brush::covered(S.src.pages[S.source_page[pi]].tris);
    std::vector<int> queue = { y * PAGE + x };
    (*sel)[(size_t)y * PAGE + x] = 255;
    for (size_t head = 0; head < queue.size(); head++) {
        const int cx = queue[head] % PAGE, cy = queue[head] / PAGE;
        ++*count;
        const int nx[4] = { cx - 1, cx + 1, cx, cx }, ny[4] = { cy, cy, cy - 1, cy + 1 };
        for (int k = 0; k < 4; k++) {
            if (nx[k] < 0 || ny[k] < 0 || nx[k] >= PAGE || ny[k] >= PAGE)
                continue;
            const size_t i = (size_t)ny[k] * PAGE + nx[k];
            if ((*sel)[i] || !cov[i] || !match(tex[i]))
                continue;
            (*sel)[i] = 255;
            queue.push_back(ny[k] * PAGE + nx[k]);
        }
    }
    return "";
}

/* Fill's Region, Island and Polygon (params `by` and `at: [x, y]`; `island: [x, y]` is by island): the texels from the texel `at` of page pi.
 * Region: the 4-connected texels the model's triangles cover whose value in the plane being painted (layer li's mask, or attribute a: where it is
 * painted its value, else "unpainted") is within `tolerance` (0..255, layers.fill.tolerance) of the clicked texel's; it stops at a texel no triangle covers. */
std::string fill_texels(const Json& p, int li, int pi, int a, double value, std::vector<std::array<int, 3>>* out)
{
    const Json* at = p.get("at");
    std::string by = text(p, "by");
    if (!at && p.get("island"))
        at = p.get("island"), by = by.empty() ? "island" : by;
    if (!at || at->type != Json::Array || at->items.size() != 2)
        return "at: [x, y], a texel of the page";
    if (by.empty())
        by = "region";
    if (by != "region" && by != "island" && by != "polygon" && by != "colour" && by != "color")
        return "by: region, island, polygon or colour";
    const int x = (int)std::floor(at->items[0].number), y = (int)std::floor(at->items[1].number);
    const std::vector<studio_brush::UvTri>& tris = S.src.pages[S.source_page[pi]].tris;
    const int v = (int)std::min(std::max(value, 0.0), 255.0);
    std::vector<std::pair<int, int>> list;
    if (by == "colour" || by == "color") {
        double tol = V.colour_tolerance;
        number(p, "colour_tolerance", &tol);
        bool contiguous = V.contiguous;
        if (p.get("contiguous"))
            contiguous = flag(p, "contiguous", contiguous);
        std::vector<uint8_t> sel;
        int count = 0;
        if (std::string e = colour_select(pi, x, y, (int)tol, contiguous, &sel, &count); !e.empty())
            return e;
        for (size_t i = 0; i < sel.size(); i++)
            if (sel[i])
                list.push_back({ (int)(i % PAGE), (int)(i / PAGE) });
    } else if (by == "island") {
        list = studio_brush::island(tris, x, y);
    } else if (by == "polygon") {
        list = studio_brush::raster_tris(tris, studio_brush::polygon_tris(tris, x, y));
    } else {
        const std::vector<uint8_t> cov = studio_brush::covered(tris);
        int sx = -1, sy = -1; /* the seed: the texel, else the nearest covered one beside it (a pick on a triangle's edge) */
        for (int r = 0; r <= 1 && sx < 0; r++)
            for (int dy = -r; dy <= r && sx < 0; dy++)
                for (int dx = -r; dx <= r && sx < 0; dx++)
                    if (x + dx >= 0 && y + dy >= 0 && x + dx < PAGE && y + dy < PAGE && cov[(size_t)(y + dy) * PAGE + x + dx])
                        sx = x + dx, sy = y + dy;
        if (sx < 0)
            return "at: no triangle of the model is at that texel of the page";
        double tol = S.src.fill_tolerance;
        number(p, "tolerance", &tol);
        const int tolerance = (int)std::min(std::max(tol, 0.0), 255.0);
        const Layer& l = S.stack.layers[li];
        auto key = [&](size_t i) { /* the texel's value in the plane; unpainted attribute texels are -1 */
            if (a < 0)
                return (int)l.mask[pi].v[i];
            return l.attr[a].touched[pi].v[i] ? (int)l.attr[a].value[pi].v[i] : -1;
        };
        const int want = key((size_t)sy * PAGE + sx);
        std::vector<uint8_t> seen((size_t)PAGE * PAGE, 0);
        std::vector<int> queue = { sy * PAGE + sx };
        seen[(size_t)sy * PAGE + sx] = 1;
        for (size_t head = 0; head < queue.size(); head++) {
            const int cx = queue[head] % PAGE, cy = queue[head] / PAGE;
            list.push_back({ cx, cy });
            const int nx[4] = { cx - 1, cx + 1, cx, cx }, ny[4] = { cy, cy, cy - 1, cy + 1 };
            for (int k = 0; k < 4; k++) {
                if (nx[k] < 0 || ny[k] < 0 || nx[k] >= PAGE || ny[k] >= PAGE)
                    continue;
                const size_t i = (size_t)ny[k] * PAGE + nx[k];
                if (seen[i] || !cov[i])
                    continue;
                const int got = key(i);
                if (want < 0 || got < 0 ? got != want : std::abs(got - want) > tolerance)
                    continue;
                seen[i] = 1;
                queue.push_back(ny[k] * PAGE + nx[k]);
            }
        }
    }
    if (list.empty())
        return "at: no triangle of the model is at that texel of the page";
    for (const auto& t : list)
        out->push_back({ t.first, t.second, v });
    return "";
}

std::string op_paint(const Json& p, bool fill, Edit* rec)
{
    int li, pi;
    if (std::string e = layer_index(p, &li); !e.empty())
        return e;
    if (std::string e = page_index(p, &pi); !e.empty())
        return e;
    std::string target = text(p, "target");
    int a = -1;
    if (target != "mask" && !attr_of(target, &a))
        return "target: mask, roughness, metal, height or emissive";
    bool erase = flag(p, "erase", false);
    double value = 255;
    number(p, "value", &value);
    std::vector<std::array<int, 3>> list;
    bool soft = false;
    if (fill && (p.get("at") || p.get("by"))) {
        if (std::string e = fill_texels(p, li, pi, a, value, &list); !e.empty())
            return e;
    } else if (std::string e = brush_texels(p, pi, fill, value, &list, &soft); !e.empty()) {
        return e;
    }
    S.last_changed = 0;
    Edit* join = text(p, "stroke") == "continue" && S.stroke_open && !S.undo.empty() ? &S.undo.back() : nullptr;
    paint_page(li, pi, a, erase, value, list, soft, fill, join, rec, flag(p, "set", false));
    return "";
}

/* RPC paint_screen {layer, target, x, y, radius, [points: [[x, y], ...]], hardness, flow, value, erase, stroke}: the brush disc on the Model view,
 * its texels (studio_locate::texels_in_disc: what the pointer sees, occlusion-aware, each texel once) on every page they lie on; a stroke's
 * pages share one undo entry (a group). */
std::string op_paint_screen(const Json& p, bool continuing, Edit* rec)
{
    int li;
    if (std::string e = layer_index(p, &li); !e.empty())
        return e;
    std::string target = text(p, "target");
    int a = -1;
    if (target != "mask" && !attr_of(target, &a))
        return "target: mask, roughness, metal, height or emissive";
    bool erase = flag(p, "erase", false);
    double value = 255, radius = V.radius, hard = V.hardness, flow = V.flow;
    number(p, "value", &value), number(p, "radius", &radius), number(p, "hardness", &hard), number(p, "flow", &flow);
    std::vector<std::array<double, 2>> points;
    if (const Json* pts = p.get("points")) {
        if (pts->type != Json::Array)
            return "points: [[x, y], ...] in window pixels";
        for (const Json& q : pts->items) {
            if (q.type != Json::Array || q.items.size() < 2)
                return "points: [[x, y], ...] in window pixels";
            points.push_back({ q.items[0].number, q.items[1].number });
        }
    } else {
        double x, y;
        if (!number(p, "x", &x) || !number(p, "y", &y))
            return "paint_screen needs x and y (window pixels of the picture), or points";
        points.push_back({ x, y });
    }
    /* texels by stack page: (x, y) -> strongest coverage over the points */
    std::map<int, std::map<std::pair<int, int>, int>> by_page;
    for (const auto& pt : points) {
        std::vector<studio_locate::DiscTexel> texels;
        std::string why;
        if (!studio_layers_screen_texels(S.src.key, (float)pt[0], (float)pt[1], (float)radius, (float)hard, &texels, &why))
            return why;
        for (const studio_locate::DiscTexel& t : texels)
            for (int sp = 0; sp < (int)S.source_page.size(); sp++) {
                const PageSource& ps = S.src.pages[S.source_page[sp]];
                if (ps.page == t.page && ps.clut == t.clut) {
                    int& c = by_page[sp][{ t.x, t.y }];
                    c = std::max(c, t.cover);
                }
            }
    }
    S.last_changed = 0;
    Edit group;
    group.kind = Edit::group;
    Edit* prev = continuing && S.stroke_open && !S.undo.empty() && S.undo.back().kind == Edit::group ? &S.undo.back() : nullptr;
    for (const auto& pg : by_page) {
        std::vector<std::array<int, 3>> list;
        for (const auto& kv : pg.second)
            list.push_back({ kv.first.first, kv.first.second, (int)lround(kv.second * std::min(std::max(flow, 0.0), 1.0)) });
        Edit* join = nullptr;
        if (prev)
            for (Edit& part : prev->parts)
                if (part.page == pg.first && part.layer == li && part.attr == a)
                    join = &part;
        Edit part;
        paint_page(li, pg.first, a, erase, value, list, true, false, join, &part);
        if (part.label.empty())
            continue;
        if (prev)
            prev->parts.push_back(std::move(part));
        else
            group.parts.push_back(std::move(part));
    }
    if (!group.parts.empty())
        group.label = group.parts.front().label, *rec = std::move(group);
    else
        rec->label.clear();
    return "";
}


/* ------------------------------------------------------------------ the bake */

std::string map_path(const std::string& key, const char* name)
{
    return materials::user_dir() + "/" + key + "/@" + object_text() + "/" + name + ".png";
}

/* Save: writes the stack's maps as ordinary maps of the user layer (<materials>/<texture key>/@m<model key>/<channel>.png, as the import of a
 * painter's file writes them) with a catalog entry per texture that has one, so the game, paint packs and the census see nothing new.
 * Per page and texture of the model's picture (the textures a page shows now: a texture with frame swaps is baked for the frame the
 * picture shows), per attribute: written where the stack's result differs from the game layer, or where an earlier bake's map is there
 * and no longer equals the result (a map is always whole: the result's texels over the texture, the game layer's where no layer
 * reaches). Nothing else is written; an empty stack writes nothing. */
std::string bake(std::string* result)
{
    for (const Layer& layer : S.stack.layers)
        if (layer.visible && layer.mask_source.type != Json::Null && layer.generated_sources.empty())
            return "the generated mask for '" + layer.name + "' is not ready (see Mask source)";
    Json maps = Json::array(), entries = Json::array();
    std::vector<std::string> keys_written;
    for (int p = 0; p < (int)S.source_page.size(); p++)
        set_live_entries(p, false); /* (the live entries stand in for the texture's own: the bake reads that, and the entry it writes takes over) */
    for (size_t p = 0; p < S.stack.pages.size(); p++) {
        const Page& pg = S.stack.pages[p];
        const Result& r = S.evaluated[p];
        for (const Slice& s : S.src.pages[S.source_page[p]].slices) {
            int bw = s.box[2] - s.box[0] + 1, bh = s.box[3] - s.box[1] + 1;
            if (s.box[0] < 0 || s.box[1] < 0 || s.box[2] >= PAGE || s.box[3] >= PAGE || bw < 1 || bh < 1)
                continue;
            bool wrote = false;
            for (int a = 0; a < ATTRS; a++) {
                std::vector<uint8_t> now((size_t)bw * bh);
                bool differs = false;
                for (int y = 0; y < bh; y++)
                    for (int x = 0; x < bw; x++) {
                        size_t i = (size_t)(s.box[1] + y) * PAGE + s.box[0] + x;
                        now[(size_t)y * bw + x] = r.attr[a].v[i];
                        differs |= r.attr[a].v[i] != pg.base[a].v[i];
                    }
                std::string path = map_path(s.key, attr_name((Attr)a));
                if (!differs) {
                    int w, h;
                    std::vector<uint8_t> have;
                    std::string why;
                    if (!std::filesystem::exists(path) || !materials::read_png_gray(path, &w, &h, have, &why) || (w == bw && h == bh && have == now))
                        continue; /* (no earlier map, or it is the result already) */
                }
                std::string error;
                if (!materials::write_png(path, bw, bh, 1, now.data(), &error))
                    return "bake: " + error;
                materials::clear_live(s.key, object_text(), attr_name((Attr)a), &error); /* (the file is the map now) */
                S.pushed[p][a] = false;
                wrote = true;
                maps.items.push_back(Json::str(s.key + "/@" + object_text() + "/" + attr_name((Attr)a) + ".png"));
            }
            {
                std::vector<uint8_t> now((size_t)bw * bh * 3);
                bool differs = false;
                for (int y = 0; y < bh; y++)
                    for (int x = 0; x < bw; x++) {
                        size_t i = (size_t)(s.box[1] + y) * PAGE + s.box[0] + x;
                        for (int k = 0; k < 3; k++) {
                            now[((size_t)y * bw + x) * 3 + k] = r.emissive_rgb.v[i * 3 + k];
                            differs |= r.emissive_rgb.v[i * 3 + k] != pg.base_emissive_rgb.v[i * 3 + k];
                        }
                    }
                std::string path = map_path(s.key, "emissive_rgb");
                bool write = differs;
                if (!differs) {
                    int w, h;
                    std::vector<uint8_t> have;
                    std::string why;
                    write = std::filesystem::exists(path) && materials::read_png_rgb(path, &w, &h, have, &why) && !(w == bw && h == bh && have == now);
                }
                if (write) {
                    std::string error;
                    if (!materials::write_png(path, bw, bh, 3, now.data(), &error))
                        return "bake: " + error;
                    materials::clear_live(s.key, object_text(), "emissive_rgb", &error);
                    S.pushed_rgb[p] = 0;
                    wrote = true;
                    maps.items.push_back(Json::str(s.key + "/@" + object_text() + "/emissive_rgb.png"));
                }
            }
            for (const char* name : { "detail", "detail_cover" }) { /* material detail: written where a layer carries a binding */
                const Plane& src = name[6] ? r.detail_cover : r.detail;
                std::vector<uint8_t> now((size_t)bw * bh);
                bool differs = false;
                for (int y = 0; y < bh; y++)
                    for (int x = 0; x < bw; x++) {
                        uint8_t v = src.v[(size_t)(s.box[1] + y) * PAGE + s.box[0] + x];
                        now[(size_t)y * bw + x] = v;
                        differs |= v != 0;
                    }
                std::string path = map_path(s.key, name);
                if (!differs) {
                    int w, h;
                    std::vector<uint8_t> have;
                    std::string why;
                    if (!std::filesystem::exists(path) || !materials::read_png_gray(path, &w, &h, have, &why) || (w == bw && h == bh && have == now))
                        continue;
                }
                std::string error;
                if (!materials::write_png(path, bw, bh, 1, now.data(), &error))
                    return "bake: " + error;
                materials::clear_live(s.key, object_text(), name, &error);
                S.pushed_detail[p] = 0;
                wrote = true;
                maps.items.push_back(Json::str(s.key + "/@" + object_text() + "/" + name + ".png"));
            }
            if (!wrote)
                continue;
            std::string id = "PT-" + s.key + "-" + object_text();
            bool have_entry = false;
            for (const materials::Entry& e : materials::catalog_entries())
                have_entry |= e.user && e.id == id;
            if (have_entry)
                continue;
            materials::Entry e;
            e.id = id;
            e.name = "painted " + s.key + " on " + object_text();
            e.where = "material_layers";
            e.key = s.key, e.clut = S.scope, e.w = bw, e.h = bh;
            e.object.models.push_back(S.src.key);
            e.value = slice_surface(s);
            e.explicit_fields = 31;
            if (e.value.bump <= 0 && r.attr[(int)Attr::height].v != pg.base[(int)Attr::height].v)
                e.value.bump = 1.0f; /* (a painted height shows through bump: an entry that had none gets the standard 1) */
            e.user = true;
            std::string error;
            if (!materials::put_user_entry(e, &error))
                return "bake: the maps are written, the catalog entry is not: " + error;
            entries.items.push_back(Json::str(id));
        }
    }
    materials::reload();
    for (int p = 0; p < (int)S.source_page.size(); p++)
        if (page_has_live(p))
            set_live_entries(p, true); /* (a map the bake did not write stays live) */
    S.dirty = false;
    *result = ",\"baked\":{\"maps\":" + compact(maps) + ",\"entries\":" + compact(entries) + "},\"layers\":" + summary();
    return "";
}

} // namespace

std::string step(bool redo, std::string* label)
{
    if (!S.open)
        return "no stack is open: layers {op: open} first (the summoned model's stack)";
    std::deque<Edit>& from = redo ? S.redo : S.undo;
    if (from.empty())
        return redo ? "nothing to redo" : "nothing to undo";
    S.stroke_open = false;
    Edit e = std::move(from.back());
    from.pop_back();
    apply(e, redo);
    *label = e.label;
    (redo ? S.undo : S.redo).push_back(std::move(e));
    commit(); /* (a failed save is in save_error, as after any edit) */
    return "";
}

std::string rpc(const Json& params, std::string* result)
{
    autoload_tick();
    mask_tick();
    std::string op = text(params, "op");
    if (op.empty())
        op = "list";
    if (op == "list") {
        Json stacks = Json::array();
        std::vector<std::string> keys = list_stacks(params.get("shipped") && params.get("shipped")->type == Json::Bool && params.get("shipped")->boolean); /* (the shipped ones, hundreds, only when asked) */
        if (S.open && std::find(keys.begin(), keys.end(), S.id) == keys.end())
            keys.push_back(S.id);
        for (const std::string& id : keys) {
            Json o = Json::object();
            size_t at = id.find("-c"); /* (a stack of one palette: <model key>-c<palette key>) */
            const std::string key = at == std::string::npos ? id : id.substr(0, at);
            o.set("id", Json::str(id));
            o.set("model_key", Json::str(key));
            if (at != std::string::npos)
                o.set("palette_key", Json::str(id.substr(at + 2)));
            o.set("placed", Json::boolean_((S.open && S.id == id) || studio_layers_key_known(key)));
            if (S.open && S.id == id)
                o.set("open", Json::boolean_(true));
            stacks.items.push_back(o);
        }
        *result = ",\"stacks\":" + compact(stacks);
        if (!autoload_error.empty())
            *result += ",\"load_error\":" + compact(Json::str(autoload_error));
        if (S.open)
            *result += ",\"layers\":" + summary();
        return "";
    }
    if (op == "open") {
        if (std::string e = open_stack(); !e.empty())
            return e;
        *result = ",\"layers\":" + summary();
        return "";
    }
    if (op == "view") /* the studio's view and brush state: the panel's own (it needs no open stack) */
        return view_rpc(params, result);
    if (!S.open)
        return "no stack is open: layers {op: open} first (the summoned model's stack)";
    if (op != "paint" && op != "fill" && op != "paint_screen")
        S.stroke_open = false;
    if (op != "get" && op != "summary" && op != "get_plane" && op != "uv_tris" && op != "mask_source")
        g_redraw = true;
    std::string error;
    int li = -1;
    if (op == "mask_source") {
        if (std::string e = layer_index(params, &li); !e.empty())
            return e;
        return mask_source_rpc(params, li, result);
    }
    if (op == "get" || op == "summary") {
        // the summary only
    } else if (op == "add" || op == "duplicate") {
        Layer l;
        if (op == "duplicate") {
            if (std::string e = layer_index(params, &li); !e.empty())
                return e;
            l = S.stack.layers[li];
            l.name += " copy";
        } else {
            l.name = text(params, "name").empty() ? "Layer " + std::to_string(S.stack.layers.size() + 1) : text(params, "name");
            size_layer(l);
        }
        l.id_colour = next_colour();
        if (op == "add" && !text(params, "name").empty())
            l.name = text(params, "name");
        int at = op == "duplicate" ? li + 1 : (int)S.stack.layers.size();
        S.stack.layers.insert(S.stack.layers.begin() + at, l);
        Edit e;
        e.kind = Edit::insert, e.layer = at, e.after = l, e.label = (op == "duplicate" ? "Duplicate " : "Add ") + l.name;
        record(std::move(e));
        refresh_all();
        error = commit();
    } else if (op == "delete") {
        if (std::string e = layer_index(params, &li); !e.empty())
            return e;
        Edit e;
        e.kind = Edit::remove, e.layer = li, e.before = S.stack.layers[li], e.label = "Delete " + e.before.name;
        record(std::move(e));
        S.stack.layers.erase(S.stack.layers.begin() + li);
        refresh_all();
        error = commit();
    } else if (op == "move") {
        double to;
        if (std::string e = layer_index(params, &li); !e.empty())
            return e;
        if (!number(params, "to", &to) || to < 0 || to >= (double)S.stack.layers.size())
            return "to: the layer's new index";
        Layer l = S.stack.layers[li];
        S.stack.layers.erase(S.stack.layers.begin() + li);
        S.stack.layers.insert(S.stack.layers.begin() + (int)to, l);
        if ((int)to != li) {
            Edit e;
            e.kind = Edit::move, e.layer = li, e.to = (int)to, e.label = "Move " + l.name;
            record(std::move(e));
        }
        refresh_all();
        error = commit();
    } else if (op == "set") {
        if (std::string e = layer_index(params, &li); !e.empty())
            return e;
        Edit rec;
        rec.kind = Edit::replace, rec.layer = li, rec.before = S.stack.layers[li];
        if (std::string e = op_set(params, li); !e.empty()) {
            S.stack.layers[li] = rec.before;
            return e;
        }
        rec.after = S.stack.layers[li], rec.label = "Change " + rec.after.name;
        record(std::move(rec));
        refresh_all();
        error = commit();
    } else if (op == "preset") {
        if (std::string e = layer_index(params, &li); !e.empty())
            return e;
        std::string id = text(params, "id");
        std::vector<Preset> all = presets();
        auto found = std::find_if(all.begin(), all.end(), [&](const Preset& p) { return p.id == id; });
        if (found == all.end())
            return "preset: no preset called '" + id + "' in paint-presets.json";
        Layer& l = S.stack.layers[li];
        Edit rec;
        rec.kind = Edit::replace, rec.layer = li, rec.before = l, rec.label = "Preset " + id + " on " + l.name;
        for (int a = 0; a < ATTRS; a++)
            if (found->has[a]) {
                AttrState& st = l.attr[a];
                st.set = true, st.flat = std::min(std::max(found->value[a], 0.0f), 1.0f);
                st.ranged = found->ranged[a], st.lo = found->lo[a], st.hi = found->hi[a], st.dir = found->dir[a];
            }
        l.vary = found->vary, l.noise = found->noise; /* (a preset without ranges: no variation, the flat values as before) */
        l.detail = found->detail; /* (a preset without a detail binding: none) */
        if (found->has_rgb)
            for (int k = 0; k < 3; k++)
                l.emissive_rgb[k] = std::min(std::max(found->rgb[k], 0.0f), 1.0f);
        rec.after = l;
        record(std::move(rec));
        refresh_all();
        error = commit();
    } else if (op == "paint" || op == "fill") {
        const std::string stroke = text(params, "stroke"); /* begin, continue (joins the begin's undo entry) or end (saves): a drag's dabs are saved once */
        if (stroke == "end") {
            S.stroke_open = false;
            error = commit();
        } else {
            Edit rec;
            if (std::string e = op_paint(params, op == "fill", &rec); !e.empty())
                return e;
            if (!rec.label.empty())
                record(std::move(rec));
            if (!stroke.empty()) {
                S.stroke_open = true;
                S.dirty = true;
            } else {
                error = commit();
            }
        }
    } else if (op == "paint_screen") {
        const std::string stroke = text(params, "stroke");
        if (stroke == "end") {
            S.stroke_open = false;
            error = commit();
        } else {
            Edit rec;
            if (std::string e = op_paint_screen(params, stroke == "continue", &rec); !e.empty())
                return e;
            if (!rec.label.empty())
                record(std::move(rec));
            if (!stroke.empty()) {
                S.stroke_open = true;
                S.dirty = true;
            } else {
                error = commit();
            }
        }
    } else if (op == "uv_tris") { /* the model's triangles on a page, as [u0, v0, u1, v1, u2, v2] each (what Fill island works from) */
        int pi;
        if (std::string e = page_index(params, &pi); !e.empty())
            return e;
        const std::vector<studio_brush::UvTri>& tris = S.src.pages[S.source_page[pi]].tris;
        if (tris.size() > 4000)
            return "uv_tris: more triangles than one reply holds";
        Json list = Json::array();
        for (const studio_brush::UvTri& t : tris)
            for (int k = 0; k < 3; k++)
                list.items.push_back(Json::num(t.uv[k][0])), list.items.push_back(Json::num(t.uv[k][1]));
        Json polygons = Json::array(); /* each triangle's polygon (a quad's two triangles share one; -1 unknown) */
        for (const studio_brush::UvTri& t : tris)
            polygons.items.push_back(Json::num(t.polygon));
        *result = ",\"tris\":" + compact(list) + ",\"polygons\":" + compact(polygons);
        return "";
    } else if (op == "get_plane") {
        int pi, a = -1;
        std::string target = text(params, "target");
        if (target == "live") { /* the map the renderer reads for texture `slice` of `page` (the object's over the texture's) */
            double slice = 0;
            number(params, "slice", &slice);
            if (std::string e = page_index(params, &pi); !e.empty())
                return e;
            const PageSource& ps = S.src.pages[S.source_page[pi]];
            bool rgb = text(params, "attr") == "emissive_rgb"; /* the glow colour map: 3 bytes per texel */
            if ((!rgb && !attr_of(text(params, "attr"), &a)) || slice < 0 || slice >= (double)ps.slices.size())
                return "live: attr (roughness, metal, height, emissive or emissive_rgb) and a slice index of the page";
            const materials::Channel* c = materials::channel(ps.slices[(int)slice].key, rgb ? "emissive_rgb" : attr_name((Attr)a), object_text());
            if (!c)
                return "no " + text(params, "attr") + " map for that texture";
            return plane_reply(params, c->values.data(), c->w, c->h, ",\"key\":\"" + ps.slices[(int)slice].key + "\"", result, c->comp);
        }
        if (target == "texture") { /* the page's texture colours Fill by Colour compares: r, g, b, a per texel (a 255 opaque, 1 clear, 0 outside every texture) */
            if (std::string e = page_index(params, &pi); !e.empty())
                return e;
            std::vector<uint32_t> tex;
            if (!build_texels(pi, &tex))
                return "the page's texture is not ready yet";
            std::vector<uint8_t> rgba(tex.size() * 4);
            for (size_t i = 0; i < tex.size(); i++) {
                const uint32_t c = tex[i];
                rgba[i * 4] = (uint8_t)(c & 255), rgba[i * 4 + 1] = (uint8_t)(c >> 8 & 255), rgba[i * 4 + 2] = (uint8_t)(c >> 16 & 255);
                rgba[i * 4 + 3] = c == TEXEL_CLEAR ? 1 : c ? 255 : 0;
            }
            return plane_reply(params, rgba.data(), PAGE, PAGE, "", result, 4);
        }
        if (std::string e = layer_index(params, &li); !e.empty() && target != "result")
            return e;
        if (std::string e = page_index(params, &pi); !e.empty())
            return e;
        const Layer* l = target == "result" ? nullptr : &S.stack.layers[li];
        const Plane* plane = nullptr;
        Plane generated;
        if (target == "result" && attr_of(text(params, "attr"), &a))
            plane = &S.evaluated[pi].attr[a]; /* the stack's evaluated map of the attribute */
        else if (target == "mask")
            plane = &l->mask[pi];
        else if (target == "generated_mask") {
            generated = generated_plane(*l, pi);
            if (generated.v.empty())
                return "generated mask is not ready";
            plane = &generated;
        }
        else if (l && attr_of(target, &a))
            plane = flag(params, "touched", false) ? &l->attr[a].touched[pi] : &l->attr[a].value[pi]; /* (touched: 255 where the layer painted it) */
        if (!plane)
            return "target: mask, generated_mask, roughness, metal, height or emissive, or result with attr";
        return plane_reply(params, plane->v.data(), plane->w, plane->h, "", result);
    } else if (op == "bake") {
        return bake(result);
    } else if (op == "scope_copy") {
        if (std::string e = copy_scope(); !e.empty())
            return e;
    } else if (op == "revert_shipped") {
        if (std::string e = revert_stack(); !e.empty())
            return e;
    } else if (op == "undo" || op == "redo") {
        std::string label;
        if (std::string e = step(op == "redo", &label); !e.empty())
            return e;
        *result = ",\"label\":" + compact(Json::str(label)) + ",\"layers\":" + summary();
        return S.save_error.empty() ? "" : "the edit is made but the stack could not be saved: " + S.save_error;
    } else {
        return "layers op: list, open, add, duplicate, delete, move, set, preset, paint, paint_screen, fill, uv_tris, get_plane, mask_source, view, bake, scope_copy, revert_shipped, undo, redo";
    }
    *result = ",\"layers\":" + summary();
    return error;
}

/* ------------------------------------------------------------------ the panel and the texture view (Dear ImGui) */

namespace {

/* The call an edit of the panel or the viewport makes: the same ops the RPC has. */
std::string call(const char* op, Json params = Json::object())
{
    params.set("op", Json::str(op));
    std::string result;
    std::string error = rpc(params, &result);
    V.message = error;
    return error;
}
Json layer_params(int layer)
{
    Json j = Json::object();
    j.set("layer", Json::num(layer));
    return j;
}

// Keep the slider value through the drag and commit on release, as one edit.
Json mask_field(const Json& field, const Json& value, float unit)
{
    static ImGuiID active_slider;
    static float slider_value;
    const std::string name = text(field, "label");
    Json change;
    ImGui::SetNextItemWidth(-unit * 12);
    if (value.type == Json::Bool) {
        bool on = value.boolean;
        if (ImGui::Checkbox(name.c_str(), &on))
            change = Json::boolean_(on);
    } else if (value.type == Json::Number) {
        ImGuiID id = ImGui::GetID(name.c_str());
        float v = active_slider == id ? slider_value : (float)value.number;
        float lo = (float)field.get("min")->number, hi = (float)field.get("max")->number;
        float step = (float)field.get("step")->number;
        bool integer = flag(field, "integer", false);
        const char* format = integer ? "%.0f" : step >= 0.01f ? "%.2f" : "%.3f";
        ImGui::SliderFloat(name.c_str(), &v, lo, hi, format);
        bool done = ImGui::IsItemDeactivatedAfterEdit();
        if (ImGui::IsItemActive()) {
            active_slider = id;
            slider_value = v;
        } else if (active_slider == id) {
            active_slider = 0;
        }
        if (done)
            change = Json::num(std::clamp((double)v, field.get("min")->number, field.get("max")->number));
    } else {
        const Json& choices = *field.get("choices");
        if (ImGui::BeginCombo(name.c_str(), choices.get(value.string.c_str())->string.c_str())) {
            for (const auto& [id, label] : choices.members)
                if (ImGui::Selectable(label.string.c_str(), id == value.string))
                    change = Json::str(id);
            ImGui::EndCombo();
        }
    }
    std::string help = text(field, "help");
    if (!help.empty() && ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", help.c_str());
    return change;
}

void mask_source_panel(int li, float unit)
{
    if (!ImGui::TreeNode("Mask source"))
        return;
    const Layer& layer = S.stack.layers[li];
    const auto& schema = studio_mask_bake::schema();
    std::vector<Json> recipes;
    std::string error;
    const bool valid = studio_mask_bake::resolve_sources(layer.mask_source, recipes, error);
    auto set = [&](const char* key, const Json& value) {
        Json j = layer_params(li);
        j.set("mode", Json::str("set"));
        j.set(key, value);
        call("mask_source", j);
    };
    auto save_sources = [&] {
        Json sources = Json::array();
        sources.items = recipes;
        set("sources", sources);
    };

    if (schema.members.empty()) {
        ImGui::TextDisabled("Mask source settings unavailable");
    } else if (!valid) {
        ImGui::TextWrapped("%s", error.c_str());
        if (ImGui::Button("Clear sources"))
            set("source", Json());
    } else {
        if (recipes.empty())
            ImGui::TextDisabled("Painted only");
        bool edited = false;
        if (ImGui::Button("Add source"))
            ImGui::OpenPopup("Add mask source");
        if (ImGui::BeginPopup("Add mask source")) {
            for (const auto& [kind, spec] : schema.members) {
                if (!spec.get("params"))
                    continue;
                if (ImGui::Selectable(text(spec, "label").c_str())) {
                    Json recipe = Json::object();
                    recipe.set("kind", Json::str(kind));
                    recipes.push_back(std::move(recipe));
                    if (recipes.size() == 1)
                        V.generated_preview = true;
                    edited = true;
                }
            }
            ImGui::EndPopup();
        }
        if (edited)
            save_sources();
        else if (!recipes.empty()) {
            if (ImGui::Checkbox("Preview generated mask", &V.generated_preview))
                g_redraw = true;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Show the combined generated mask before painted coverage is applied.");
            if (ImGui::Button("Rebuild")) {
                Json j = layer_params(li);
                j.set("mode", Json::str("rebuild"));
                call("mask_source", j);
            }
            ImGui::SameLine();
            if (ImGui::Button("Use full mask"))
                set("fill_mask", Json::boolean_(true));
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Fill painted coverage with white. Undo restores your paint.");

            const Json status = mask_status(layer);
            const Json* entries = status.get("entries");
            for (size_t i = 0; i < recipes.size(); ++i) {
                Json& recipe = recipes[i];
                const std::string kind = text(recipe, "kind");
                const Json& spec = *schema.get(kind.c_str());
                ImGui::PushID((int)i);
                ImGui::SetNextItemWidth(-unit * 8);
                if (ImGui::BeginCombo("Source", text(spec, "label").c_str())) {
                    for (const auto& [name, option] : schema.members) {
                        if (!option.get("params"))
                            continue;
                        if (ImGui::Selectable(text(option, "label").c_str(), name == kind) && name != kind) {
                            Json replacement = Json::object();
                            replacement.set("kind", Json::str(name));
                            for (const char* key : {"blend", "weight"})
                                if (const Json* value = recipe.get(key))
                                    replacement.set(key, *value);
                            recipe = std::move(replacement);
                            edited = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Remove")) {
                    recipes.erase(recipes.begin() + i);
                    ImGui::PopID();
                    edited = true;
                    break;
                }
                if (!edited) {
                    const Json& entry = entries ? entries->items[i] : status;
                    const std::string state = text(entry, "state");
                    if (state == "baking" || state == "queued") {
                        double progress = 0;
                        number(entry, "progress", &progress);
                        ImGui::ProgressBar((float)progress, ImVec2(-1, 0), state == "queued" ? "Queued" : nullptr);
                    } else if (const Json* stats = entry.get("stats"); state == "ready" && stats) {
                        ImGui::TextDisabled("%.0f texels  |  %.1f ms%s", stats->get("texels_covered")->number,
                            stats->get("ms")->number, flag(entry, "cached", false) ? "  |  Cached" : "");
                        if (const Json* warning = entry.get("warning"))
                            ImGui::TextWrapped("%s", warning->string.c_str());
                    } else {
                        ImGui::TextWrapped("%s", state == "error" ? text(entry, "error").c_str() : "Waiting for the model");
                    }
                    for (const auto& [key, field] : schema.get("$entry")->members) {
                        if (i == 0 && key == "blend")
                            continue;
                        const Json* value = recipe.get(key.c_str());
                        Json change = mask_field(field, value ? *value : *field.get("default"), unit);
                        if (change.type != Json::Null) {
                            recipe.set(key.c_str(), change);
                            edited = true;
                        }
                    }
                    if (ImGui::TreeNodeEx("Settings", recipes.size() == 1 ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                        for (const char* group : {"params", "adjust"}) {
                            if (strcmp(group, "adjust") == 0)
                                ImGui::SeparatorText("Adjust");
                            Json values = *recipe.get(group);
                            bool group_changed = false;
                            ImGui::PushID(group);
                            for (const auto& [key, field] : spec.get(group)->members) {
                                if (const Json* show_for = field.get("show_for")) {
                                    const bool visible = std::all_of(show_for->members.begin(), show_for->members.end(),
                                        [&](const auto& rule) { return text(values, rule.first.c_str()) == rule.second.string; });
                                    if (!visible)
                                        continue;
                                }
                                Json change = mask_field(field, *values.get(key.c_str()), unit);
                                if (change.type != Json::Null) {
                                    values.set(key.c_str(), change);
                                    group_changed = true;
                                }
                            }
                            ImGui::PopID();
                            if (group_changed) {
                                recipe.set(group, values);
                                edited = true;
                            }
                        }
                        ImGui::TreePop();
                    }
                }
                ImGui::PopID();
                if (edited)
                    break;
            }
            if (edited)
                save_sources();
        }
    }
    ImGui::TreePop();
}

struct TextureCache {
    std::string key;
    int page = -1;
    size_t slices = 0;
    std::vector<uint32_t> texel;
    int wait = 0;
} T;

void ensure_texture()
{
    if (V.page < 0 || V.page >= (int)S.source_page.size())
        return;
    const PageSource& ps = S.src.pages[S.source_page[V.page]];
    if (T.key == S.id && T.page == V.page && T.slices == ps.slices.size() && !T.texel.empty())
        return;
    if (T.key == S.id && T.page == V.page && T.slices == ps.slices.size() && T.wait-- > 0)
        return; /* (the game had no texels yet: asked again in a moment) */
    T.key = S.id, T.page = V.page, T.slices = ps.slices.size(), T.wait = 30;
    build_texels(V.page, &T.texel); /* (empty: not ready, tried again) */
}

/* RPC view: a texel of each kind in view (its x, y and, when opaque, its colour), for the tests of the checker. */
void texel_samples(Json& j)
{
    if (!TV.valid || T.texel.empty() || T.page != V.page)
        return;
    const char* const kinds[] = { "outside", "clear", "opaque" };
    Json samples = Json::object();
    for (int k = 0; k < 3; k++) {
        bool found = false;
        for (int y = 0; y < PAGE && !found; y++)
            for (int x = 0; x < PAGE && !found; x++) {
                const uint32_t c = T.texel[(size_t)y * PAGE + x];
                if ((k == 0 ? c != 0 : k == 1 ? c != TEXEL_CLEAR : c >> 24 != 255))
                    continue;
                const float mx = TV.ox + (x + 0.5f) * TV.scale, my = TV.oy + (y + 0.5f) * TV.scale;
                if (mx < TV.x0 + 2 || mx > TV.x1 - 2 || my < TV.y0 + 2 || my > TV.y1 - 2)
                    continue;
                Json a = Json::array();
                for (double v : { (double)x, (double)y, (double)(c & 255), (double)(c >> 8 & 255), (double)(c >> 16 & 255) })
                    a.items.push_back(Json::num(v));
                samples.set(kinds[k], a);
                found = true;
            }
    }
    j.set("texel_samples", samples);
}

struct Geometry {
    float x0, y0, x1, y1, scale, ox, oy; /* the texture's rectangle in the window; origin of texel (0, 0) */
};
/* The texels of the page the model's textures lie on (the boxes of its slices together), as [u0, v0, u1, v1) in texels; the whole page when it has none. */
void used_area(int page, float out[4])
{
    out[0] = out[1] = 0, out[2] = out[3] = PAGE;
    if (page < 0 || page >= (int)S.source_page.size())
        return;
    const std::vector<Slice>& slices = S.src.pages[S.source_page[page]].slices;
    if (slices.empty())
        return;
    out[0] = out[1] = (float)PAGE, out[2] = out[3] = 0;
    for (const Slice& s : slices) {
        out[0] = std::min(out[0], (float)s.box[0]), out[1] = std::min(out[1], (float)s.box[1]);
        out[2] = std::max(out[2], (float)s.box[2] + 1), out[3] = std::max(out[3], (float)s.box[3] + 1);
    }
}

Geometry geometry(float x0, float y0, float x1, float y1)
{
    Geometry g;
    g.x0 = x0, g.y0 = y0, g.x1 = x1, g.y1 = y1;
    /* zoom 1 frames the page's used part (the boxes of the model's textures on it), so a small texture is not left in a corner */
    float area[4];
    used_area(V.page, area);
    const float aw = std::max(area[2] - area[0], 1.0f), ah = std::max(area[3] - area[1], 1.0f);
    float fit = std::min((x1 - x0) / aw, (y1 - y0) / ah) * S.src.view_fit;
    g.scale = fit * V.zoom;
    g.ox = (x0 + x1) * 0.5f + V.pan[0] - (area[0] + aw * 0.5f) * g.scale;
    g.oy = (y0 + y1) * 0.5f + V.pan[1] - (area[1] + ah * 0.5f) * g.scale;
    return g;
}

ImU32 colour_of(const float* c, float shade = 1)
{
    return IM_COL32((int)(c[0] * shade * 255 + 0.5f), (int)(c[1] * shade * 255 + 0.5f), (int)(c[2] * shade * 255 + 0.5f), 255);
}

/* The checker over a rectangle of the view: cells of layers.view.checker.cell_texels texels, never under min_cell_px on screen, from the texture's origin. */
void draw_checker(ImDrawList* d, float x0, float y0, float x1, float y1, const Geometry& g, float shade)
{
    d->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), colour_of(S.src.view_checker_a, shade));
    const float cell = std::max(S.src.view_checker_cell * g.scale, std::max(S.src.view_checker_min_px, 1.0f));
    const ImU32 b = colour_of(S.src.view_checker_b, shade);
    const int i0 = (int)floorf((x0 - g.ox) / cell), i1 = (int)floorf((x1 - g.ox) / cell), j0 = (int)floorf((y0 - g.oy) / cell), j1 = (int)floorf((y1 - g.oy) / cell);
    for (int j = j0; j <= j1; j++)
        for (int i = i0 + (((i0 + j) & 1) ? 0 : 1); i <= i1; i += 2)
            d->AddRectFilled(ImVec2(std::max(x0, g.ox + i * cell), std::max(y0, g.oy + j * cell)), ImVec2(std::min(x1, g.ox + (i + 1) * cell), std::min(y1, g.oy + (j + 1) * cell)), b);
}

/* What the area around and outside the model's textures shows (the backdrop choice); the page's own rectangle is a little darker. */
void draw_backdrop(ImDrawList* d, const Geometry& g)
{
    const float* plain = S.src.view_backdrop == 1 ? S.src.view_light : S.src.view_background;
    const float shade = std::min(std::max(S.src.view_outside_shade, 0.0f), 1.0f);
    const float px0 = std::max(g.x0, g.ox), py0 = std::max(g.y0, g.oy), px1 = std::min(g.x1, g.ox + PAGE * g.scale), py1 = std::min(g.y1, g.oy + PAGE * g.scale);
    if (S.src.view_backdrop == 2) {
        draw_checker(d, g.x0, g.y0, g.x1, g.y1, g, 1);
        if (px1 > px0 && py1 > py0)
            draw_checker(d, px0, py0, px1, py1, g, shade);
        return;
    }
    d->AddRectFilled(ImVec2(g.x0, g.y0), ImVec2(g.x1, g.y1), colour_of(plain));
    if (px1 > px0 && py1 > py0)
        d->AddRectFilled(ImVec2(px0, py0), ImVec2(px1, py1), colour_of(plain, shade));
}

void draw_texture(ImDrawList* d, const Geometry& g)
{
    ensure_texture();
    d->PushClipRect(ImVec2(g.x0, g.y0), ImVec2(g.x1, g.y1), true);
    const float bg0 = std::max(g.scale, 0.0001f);
    const Layer* layer = V.layer >= 0 && V.layer < (int)S.stack.layers.size() ? &S.stack.layers[V.layer] : nullptr;
    const bool generated = V.generated_preview && layer && layer->mask_source.type != Json::Null;
    const uint8_t* mask = nullptr;
    if (generated)
        mask = overlay_plane(V.page).data();
    else if (layer && V.page < (int)layer->mask.size() && !layer->mask[V.page].v.empty())
        mask = layer->mask[V.page].v.data();
    const uint32_t id = layer ? layer->id_colour : 0;
    const float alpha = S.src.view_mask_alpha;
    const uint8_t* picture = V.display != 0 && V.page < (int)S.stack.pages.size() ? display_rgb(V.page).data() : nullptr;
    int xa = std::max(0, (int)floorf((g.x0 - g.ox) / bg0)), xb = std::min(PAGE, (int)ceilf((g.x1 - g.ox) / bg0));
    int ya = std::max(0, (int)floorf((g.y0 - g.oy) / bg0)), yb = std::min(PAGE, (int)ceilf((g.y1 - g.oy) / bg0));
    for (int y = ya; y < yb; y++) {
        int x = xa;
        while (x < xb) {
            auto colour = [&](int px) -> uint32_t {
                uint32_t base = T.texel.empty() ? 0 : T.texel[(size_t)y * PAGE + px];
                const bool clear = base == TEXEL_CLEAR; /* (a clear texel returns TEXEL_CLEAR, or a mask's colour with alpha < 255 to go over the checker) */
                if (clear)
                    base = 0;
                if (V.display != 0 && !generated) /* ID colours or a Channel: the display's picture where the model has an opaque texel */
                    return base && picture ? IM_COL32(picture[((size_t)y * PAGE + px) * 3], picture[((size_t)y * PAGE + px) * 3 + 1], picture[((size_t)y * PAGE + px) * 3 + 2], 255) : 0;
                int m = mask ? mask[(size_t)y * PAGE + px] : 0;
                if (!m)
                    return clear ? TEXEL_CLEAR : base;
                float a = alpha * m / 255.0f;
                if (clear) /* the mask's colour over the checker */
                    return IM_COL32(id >> 16 & 255, id >> 8 & 255, id & 255, std::min(std::max((int)(a * 255), 2), 254));
                float br = base ? (base & 255) : 24, bgc = base ? (base >> 8 & 255) : 24, bb = base ? (base >> 16 & 255) : 24;
                float r = br + ((id >> 16 & 255) - br) * a, gg = bgc + ((id >> 8 & 255) - bgc) * a, b = bb + ((id & 255) - bb) * a;
                return IM_COL32((int)r, (int)gg, (int)b, 255);
            };
            uint32_t c = colour(x);
            int run = 1;
            while (x + run < xb && colour(x + run) == c)
                run++;
            const ImVec2 a(g.ox + x * g.scale, g.oy + y * g.scale), b(g.ox + (x + run) * g.scale, g.oy + (y + 1) * g.scale);
            if (c && c >> 24 < 255) { /* a clear texel: the checker (the backdrop's own colour when that is off), a mask's colour over it */
                if (S.src.view_transparency)
                    draw_checker(d, a.x, a.y, b.x, b.y, g, 1);
                else
                    d->AddRectFilled(a, b, colour_of(S.src.view_backdrop == 1 ? S.src.view_light : S.src.view_background));
                if (c != TEXEL_CLEAR)
                    d->AddRectFilled(a, b, c);
            } else if (c)
                d->AddRectFilled(a, b, c);
            x += run;
        }
    }
    if (g.scale >= S.src.view_grid_zoom) {
        const ImU32 line = IM_COL32(255, 255, 255, 28);
        for (int x = xa; x <= xb; x++)
            d->AddLine(ImVec2(g.ox + x * g.scale, std::max(g.y0, g.oy)), ImVec2(g.ox + x * g.scale, std::min(g.y1, g.oy + PAGE * g.scale)), line);
        for (int y = ya; y <= yb; y++)
            d->AddLine(ImVec2(std::max(g.x0, g.ox), g.oy + y * g.scale), ImVec2(std::min(g.x1, g.ox + PAGE * g.scale), g.oy + y * g.scale), line);
    }
    d->AddRect(ImVec2(g.ox, g.oy), ImVec2(g.ox + PAGE * g.scale, g.oy + PAGE * g.scale), IM_COL32(255, 255, 255, 90));
    d->PopClipRect();
}

/* The dabs of a stroke from the last point to this one, spaced by a fraction of the brush so a fast drag leaves no gaps. */
Json stroke_dabs(float u0, float v0, float u1, float v1, bool first)
{
    Json list = Json::array();
    auto add = [&](float u, float v) {
        Json p = Json::array();
        p.items.push_back(Json::num(u)), p.items.push_back(Json::num(v));
        list.items.push_back(p);
    };
    float length = hypotf(u1 - u0, v1 - v0), spacing = std::max(0.25f, V.size * 0.25f);
    int steps = first ? 0 : std::min(400, (int)(length / spacing));
    for (int i = first ? 0 : 1; i <= steps; i++)
        add(u0 + (u1 - u0) * i / std::max(steps, 1), v0 + (v1 - v0) * i / std::max(steps, 1));
    if (first || steps == 0 || length / spacing > steps)
        add(u1, v1);
    return list;
}

} // namespace

namespace {
/* Split's two parts of the picture area: the model's and the texture's (layers.view.split_layout: "below" the texture under the model, "right" beside it;
 * split is the texture's share of the height or width). Texture view: the texture is the whole area; Model view: the model is. */
void split_rects(float x0, float y0, float x1, float y1, float model[4], float tex[4])
{
    const float all[4] = { x0, y0, x1, y1 };
    memcpy(model, all, sizeof all), memcpy(tex, all, sizeof all);
    if (V.view != ViewState::split)
        return;
    if (S.src.view_split_below) {
        model[3] = tex[1] = y0 + (y1 - y0) * (1 - S.src.view_split);
    } else {
        model[2] = tex[0] = x0 + (x1 - x0) * (1 - S.src.view_split);
    }
}
} // namespace

bool model_area(float x0, float y0, float x1, float y1, float rect[4])
{
    float t[4];
    if (!S.open || V.view == ViewState::texture)
        return false;
    split_rects(x0, y0, x1, y1, rect, t);
    return true;
}

void model_tint()
{
    /* The renderer draws these views itself (emissive.h pc_tint_*: a per-texel tint the draw shaders blend over the model in the same frame),
     * so they follow the camera, the pose and the occlusion exactly. The tint is pushed again only when something it shows changed. */
    static std::string last;
    const bool selected = V.layer >= 0 && V.layer < (int)S.stack.layers.size();
    const bool generated = selected && V.generated_preview && S.stack.layers[V.layer].mask_source.type != Json::Null;
    const bool overlay = selected && (V.mask_overlay || generated);
    const bool previewing = P.page >= 0 && !P.sel.empty();
    const bool want = S.open && (V.display != 0 || overlay || previewing) && V.view != ViewState::texture;
    std::string sig = "off";
    if (want) {
        char text[160];
        snprintf(text, sizeof text, "%s %u %u %d %d %d %d %d %.4f %zu", S.id.c_str(), S.serial, stack_signature(), V.display, V.channel,
            overlay ? V.layer : -1, (int)overlay, (int)generated, S.src.view_mask_overlay, S.stack.pages.size());
        sig = text + (previewing ? " preview " + P.sig : "");
    }
    if (sig == last)
        return;
    last = sig;
    pc_tint_clear();
    if (!want)
        return;
    const uint32_t id = overlay ? S.stack.layers[V.layer].id_colour : 0;
    const float opacity = std::min(std::max(S.src.view_mask_overlay, 0.0f), 1.0f);
    for (int p = 0; p < (int)S.stack.pages.size(); p++) {
        const uint8_t* picture = V.display != 0 && !generated ? display_rgb(p).data() : nullptr;
        const uint8_t* mask = overlay ? overlay_plane(p).data() : nullptr;
        /* the whole page (the model's polygons sample texels outside the catalogued textures' boxes too), with the depth of the page's textures */
        const std::vector<Slice>& slices = S.src.pages[S.source_page[p]].slices;
        if (!slices.empty()) {
            const int w = PAGE, h = PAGE;
            std::vector<uint8_t> rgba((size_t)w * h * 4, 0);
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    const size_t at = (size_t)y * PAGE + x;
                    float rgb[3] = { 0, 0, 0 }, alpha = 0;
                    if (picture) {
                        for (int k = 0; k < 3; k++)
                            rgb[k] = picture[at * 3 + k];
                        alpha = 255;
                    }
                    if (mask && mask[at]) {
                        const float o = opacity * mask[at] / 255.0f;
                        const float c[3] = { (float)(id >> 16 & 255), (float)(id >> 8 & 255), (float)(id & 255) };
                        for (int k = 0; k < 3; k++)
                            rgb[k] = picture ? rgb[k] + (c[k] - rgb[k]) * o : c[k];
                        if (!picture)
                            alpha = o * 255.0f;
                    }
                    if (previewing && p == P.page && P.sel[at]) { /* Fill by Colour: the texels a click would take */
                        const float o = std::min(std::max(S.src.fill_preview_model_alpha, 0.0f), 1.0f), *c = S.src.fill_preview_colour;
                        for (int k = 0; k < 3; k++)
                            rgb[k] = alpha > 0 ? rgb[k] + (c[k] * 255 - rgb[k]) * o : c[k] * 255;
                        alpha = alpha > 0 ? alpha : o * 255.0f;
                    }
                    uint8_t* q = &rgba[((size_t)y * w + x) * 4];
                    for (int k = 0; k < 3; k++)
                        q[k] = (uint8_t)(rgb[k] + 0.5f);
                    q[3] = (uint8_t)(alpha + 0.5f);
                }
            pc_tint_set(slices[0].tpage, 0, 0, w, h, rgba.data());
        }
    }
}

bool model_brush(float x0, float y0, float x1, float y1, bool pointer_free)
{
    static bool stroking;
    static float last_x, last_y;
    ImGuiIO& io = ImGui::GetIO();
    auto end = [&] {
        if (stroking) {
            Json j = Json::object();
            j.set("stroke", Json::str("end"));
            call("paint_screen", j);
            stroking = false;
        }
    };
    if (!S.open || V.view == ViewState::texture || (V.tool != ViewState::brush && V.tool != ViewState::fill)) {
        end();
        return false;
    }
    {
        float mr[4], tr[4];
        split_rects(x0, y0, x1, y1, mr, tr);
        x0 = mr[0], y0 = mr[1], x1 = mr[2], y1 = mr[3];
    }
    const ImVec2 m = io.MousePos;
    const bool inside = m.x >= x0 && m.x < x1 && m.y >= y0 && m.y < y1 && pointer_free;
    const bool layer_ok = V.layer >= 0 && V.layer < (int)S.stack.layers.size();
    if (V.tool == ViewState::fill) { /* the texel under the pointer is the seed (Region), the island or polygon it is on (the hover's pick) */
        if (inside && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (!layer_ok) {
                V.message = "add a layer first (Add in the Layers panel)";
            } else if (H.on && H.from_model && H.page >= 0 && H.page < (int)S.stack.pages.size()) {
                Json j = layer_params(V.layer);
                static const char* const bys[] = { "region", "island", "polygon", "colour" };
                Json at = Json::array();
                at.items.push_back(Json::num(H.x)), at.items.push_back(Json::num(H.y));
                j.set("target", Json::str(V.target < 0 ? "mask" : attr_name((Attr)V.target))), j.set("page", Json::num(H.page)), j.set("erase", Json::boolean_(V.erase));
                j.set("value", Json::num(V.target < 0 ? 255 : V.value * 255)), j.set("at", at), j.set("by", Json::str(bys[V.fill_by])), j.set("tolerance", Json::num(V.tolerance)), j.set("colour_tolerance", Json::num(V.colour_tolerance)), j.set("contiguous", Json::boolean_(V.contiguous));
                V.message = call("fill", j);
            } else {
                V.message = "no texel of the model under the pointer";
            }
        }
        return !io.KeyAlt;
    }
    if (stroking && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        end();
        return false;
    }
    if (inside || stroking) { /* the brush under the pointer: its rim, and the full-strength core */
        ImDrawList* d = ImGui::GetForegroundDrawList();
        const ImU32 rim = io.KeyAlt ? IM_COL32(255, 255, 255, 70) : IM_COL32(255, 255, 255, 220);
        d->AddCircle(m, std::max(V.radius, 0.5f), rim, 48);
        if (V.hardness < 1 && V.radius > 4)
            d->AddCircle(m, V.radius * V.hardness, IM_COL32(255, 255, 255, 80), 48);
    }
    auto base = [&]() {
        Json j = layer_params(V.layer);
        j.set("target", Json::str(V.target < 0 ? "mask" : attr_name((Attr)V.target))), j.set("erase", Json::boolean_(V.erase));
        j.set("radius", Json::num(V.radius)), j.set("hardness", Json::num(V.hardness)), j.set("flow", Json::num(V.flow));
        j.set("value", Json::num(V.target < 0 ? 255 : V.value * 255));
        return j;
    };
    auto point = [](float x, float y) {
        Json p = Json::array();
        p.items.push_back(Json::num(x)), p.items.push_back(Json::num(y));
        return p;
    };
    if (inside && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (!layer_ok) {
            V.message = "add a layer first (Add in the Layers panel)";
        } else {
            Json j = base();
            j.set("x", Json::num(m.x)), j.set("y", Json::num(m.y)), j.set("stroke", Json::str("begin"));
            std::string e = call("paint_screen", j);
            stroking = e.empty() || e.rfind("the studio has no picture", 0) != 0;
            last_x = m.x, last_y = m.y;
            if (!e.empty())
                stroking = false;
        }
    } else if (stroking && layer_ok && (m.x != last_x || m.y != last_y)) {
        float len = hypotf(m.x - last_x, m.y - last_y), gap = std::max(1.0f, V.radius * S.src.screen_spacing);
        int steps = std::min(200, std::max(1, (int)ceilf(len / gap)));
        Json pts = Json::array();
        for (int i = 1; i <= steps; i++)
            pts.items.push_back(point(last_x + (m.x - last_x) * i / steps, last_y + (m.y - last_y) * i / steps));
        Json j = base();
        j.set("points", pts), j.set("stroke", Json::str("continue"));
        if (call("paint_screen", j).empty()) /* (no picture yet after the last dab: the same stretch is tried again) */
            last_x = m.x, last_y = m.y;
    }
    return stroking || !io.KeyAlt;
}

bool take_redraw()
{
    bool r = g_redraw;
    g_redraw = false;
    return r;
}

namespace {
/* The polygon overlay: the model's UV polygons on the page as thin lines (a quad's diagonal left out), and the polygon under the pointer filled
 * while Fill by Polygon is the tool. Colour, alpha and width: layers.view.polygons. */
void draw_polygons(ImDrawList* d, const Geometry& g, bool pointer_free)
{
    const bool pick = V.tool == ViewState::fill && V.fill_by == ViewState::polygon && pointer_free;
    if (!V.polygons && !pick)
        return;
    const std::vector<studio_brush::UvTri>& tris = S.src.pages[S.source_page[V.page]].tris;
    static std::vector<std::array<uint8_t, 4>> edges;
    static std::string made_key;
    static int made_page = -1;
    static size_t made_n = 0;
    static unsigned made_serial = ~0u;
    if (made_key != S.id || made_page != V.page || made_n != tris.size() || made_serial != (unsigned)S.src.pages.size()) {
        made_key = S.id, made_page = V.page, made_n = tris.size(), made_serial = (unsigned)S.src.pages.size();
        edges.clear();
        std::map<std::array<int, 4>, std::pair<int, int>> seen; /* an edge (ordered corners) -> its first triangle's polygon, how many triangles of that polygon have it */
        for (const studio_brush::UvTri& t : tris)
            for (int k = 0; k < 3; k++) {
                const uint8_t *a = t.uv[k], *b = t.uv[(k + 1) % 3];
                std::array<int, 4> key = a[0] < b[0] || (a[0] == b[0] && a[1] <= b[1]) ? std::array<int, 4>{ a[0], a[1], b[0], b[1] } : std::array<int, 4>{ b[0], b[1], a[0], a[1] };
                auto f = seen.find(key);
                if (f == seen.end()) {
                    seen[key] = { t.polygon, 1 };
                    edges.push_back({ (uint8_t)key[0], (uint8_t)key[1], (uint8_t)key[2], (uint8_t)key[3] });
                } else if (t.polygon >= 0 && f->second.first == t.polygon) {
                    f->second.second++; /* the diagonal of a quad: two triangles of one polygon */
                }
            }
        std::vector<std::array<uint8_t, 4>> kept;
        for (const auto& e : edges)
            if (seen[{ e[0], e[1], e[2], e[3] }].second < 2)
                kept.push_back(e);
        edges.swap(kept);
    }
    d->PushClipRect(ImVec2(g.x0, g.y0), ImVec2(g.x1, g.y1), true);
    const float* c = S.src.polygons_colour;
    auto colour = [&](float alpha) { return IM_COL32((int)(c[0] * 255), (int)(c[1] * 255), (int)(c[2] * 255), (int)(std::min(std::max(alpha, 0.0f), 1.0f) * 255)); };
    if (V.polygons) {
        const ImU32 line = colour(S.src.polygons_alpha);
        for (const auto& e : edges)
            d->AddLine(ImVec2(g.ox + e[0] * g.scale, g.oy + e[1] * g.scale), ImVec2(g.ox + e[2] * g.scale, g.oy + e[3] * g.scale), line, S.src.polygons_width);
    }
    if (pick) {
        const ImVec2 m = ImGui::GetIO().MousePos;
        if (m.x >= g.x0 && m.x < g.x1 && m.y >= g.y0 && m.y < g.y1)
            for (int i : studio_brush::polygon_tris(tris, (int)floorf((m.x - g.ox) / g.scale), (int)floorf((m.y - g.oy) / g.scale))) {
                ImVec2 q[3];
                for (int k = 0; k < 3; k++)
                    q[k] = ImVec2(g.ox + tris[i].uv[k][0] * g.scale, g.oy + tris[i].uv[k][1] * g.scale);
                d->AddConvexPolyFilled(q, 3, colour(S.src.polygons_hover_alpha));
                d->AddPolyline(q, 3, colour(1.0f), ImDrawFlags_Closed, std::max(S.src.polygons_width, 1.0f) + 1);
            }
    }
    d->PopClipRect();
}
} // namespace

bool viewport(float x0, float y0, float x1, float y1, bool pointer_free)
{
    static bool stroking, shaping; /* shaping: a Rectangle or Line drag from texel (sx, sy) is on */
    static int sx, sy;
    static float last_u, last_v;
    ImGuiIO& io = ImGui::GetIO();
    TV.valid = false;
    if (!S.open || V.view == ViewState::model || S.stack.pages.empty()) {
        shaping = false;
        if (stroking)
            call("paint", [] { Json j = Json::object(); j.set("stroke", Json::str("end")); return j; }()), stroking = false;
        return false;
    }
    float tmr[4], ttr[4];
    split_rects(x0, y0, x1, y1, tmr, ttr);
    const float tx0 = ttr[0], ty0 = ttr[1];
    const bool below = S.src.view_split_below;
    V.page = std::min(std::max(V.page, 0), (int)S.stack.pages.size() - 1);
    ImDrawList* d = ImGui::GetBackgroundDrawList();
    Geometry g = geometry(tx0, ty0, x1, y1);
    draw_backdrop(d, g);
    draw_texture(d, g);
    draw_polygons(d, g, pointer_free && ImGui::GetIO().MousePos.x >= tx0 && ImGui::GetIO().MousePos.y >= ty0);
    TV = { true, g.x0, g.y0, g.x1, g.y1, g.scale, g.ox, g.oy };
    if (V.view == ViewState::split) { /* the divider between the model and the texture: drag to move it */
        const float strip = std::max(6.0f, ImGui::GetFontSize() * 0.5f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
        const ImVec2 bar = below ? ImVec2(x1 - x0, strip) : ImVec2(strip, y1 - y0);
        ImGui::SetNextWindowPos(below ? ImVec2(x0, ty0 - strip * 0.5f) : ImVec2(tx0 - strip * 0.5f, y0));
        ImGui::SetNextWindowSize(bar);
        static bool dragging;
        if (ImGui::Begin("rood-studio split divider", nullptr,
                ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar
                    | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            ImGui::InvisibleButton("##divide", bar);
            const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
            if (hot)
                ImGui::SetMouseCursor(below ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_ResizeEW);
            if (ImGui::IsItemActive()) {
                dragging = true;
                const float along = below ? (io.MousePos.y - y0) / std::max(y1 - y0, 1.0f) : (io.MousePos.x - x0) / std::max(x1 - x0, 1.0f);
                S.src.view_split = std::min(std::max(1 - along, S.src.view_split_min), S.src.view_split_max);
            } else if (dragging) {
                dragging = false;
                studio_layers_user_set("layers.view.split", S.src.view_split);
            }
            const float th = hot ? 1.5f : 0.5f;
            ImGui::GetWindowDrawList()->AddRectFilled(below ? ImVec2(x0, ty0 - th) : ImVec2(tx0 - th, y0), below ? ImVec2(x1, ty0 + th) : ImVec2(tx0 + th, y1), hot ? IM_COL32(110, 170, 255, 220) : IM_COL32(255, 255, 255, 60));
        }
        ImGui::End();
        ImGui::PopStyleVar(2);
    }
    const ImVec2 m = io.MousePos;
    const bool inside = m.x >= tx0 && m.x < x1 && m.y >= ty0 && m.y < y1;
    const bool over = inside && pointer_free;
    float u = (m.x - g.ox) / g.scale, v = (m.y - g.oy) / g.scale;
    if (over && V.tool == ViewState::brush) {
        float r = std::max(V.size * 0.5f, 0.5f) * g.scale;
        d->AddCircle(m, r, IM_COL32(255, 255, 255, 200), 32);
    } else if (over && (V.tool == ViewState::fill || V.tool == ViewState::rect || V.tool == ViewState::line)) {
        d->AddCircle(m, 4, IM_COL32(255, 255, 255, 220), 12);
    }
    if (over) { /* wheel zooms about the pointer, middle drag pans */
        if (io.MouseWheel != 0) {
            float before = V.zoom;
            V.zoom = std::min(std::max(V.zoom * powf(S.src.view_zoom_step, io.MouseWheel), 0.2f), S.src.view_max_zoom);
            if (V.zoom != before) {
                Geometry n = geometry(tx0, ty0, x1, y1);
                V.pan[0] += m.x - (n.ox + u * n.scale), V.pan[1] += m.y - (n.oy + v * n.scale);
            }
        }
    }
    if (inside && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0))
        V.pan[0] += io.MouseDelta.x, V.pan[1] += io.MouseDelta.y;
    const bool layer_ok = V.layer >= 0 && V.layer < (int)S.stack.layers.size();
    const char* target = V.target < 0 ? "mask" : attr_name((Attr)V.target);
    auto base = [&]() {
        Json j = layer_params(V.layer);
        j.set("target", Json::str(target)), j.set("page", Json::num(V.page)), j.set("erase", Json::boolean_(V.erase));
        j.set("size", Json::num(V.size)), j.set("hardness", Json::num(V.hardness)), j.set("flow", Json::num(V.flow));
        j.set("value", Json::num(V.target < 0 ? 255 : V.value * 255));
        return j;
    };
    /* Rectangle and Line: the drag's corner texels (Shift: a square, or a line in 45 degree steps), drawn as it goes, painted on release */
    int ex = (int)floorf(u), ey = (int)floorf(v);
    if (shaping) {
        const int dx = ex - sx, dy = ey - sy;
        if (io.KeyShift && V.tool == ViewState::rect) {
            const int n = std::max(abs(dx), abs(dy));
            ex = sx + (dx < 0 ? -n : n), ey = sy + (dy < 0 ? -n : n);
        } else if (io.KeyShift && V.tool == ViewState::line) {
            const float step = 0.78539816f, a = roundf(atan2f((float)dy, (float)dx) / step) * step, len = hypotf((float)dx, (float)dy);
            ex = sx + (int)lroundf(len * cosf(a)), ey = sy + (int)lroundf(len * sinf(a));
        }
    }
    if (shaping && ((V.tool != ViewState::rect && V.tool != ViewState::line) || !layer_ok))
        shaping = false;
    if (shaping && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        d->PushClipRect(ImVec2(TV.x0, TV.y0), ImVec2(TV.x1, TV.y1), true);
        const float* sc = S.src.sync_colour;
        auto tone = [&](float alpha) { return IM_COL32((int)(sc[0] * 255), (int)(sc[1] * 255), (int)(sc[2] * 255), (int)(std::min(std::max(alpha, 0.0f), 1.0f) * 255)); };
        const ImU32 fill = tone(S.src.sync_fill + 0.2f), edge = tone(S.src.sync_outline);
        if (V.tool == ViewState::rect) {
            const int xa = std::min(sx, ex), xb = std::max(sx, ex), ya = std::min(sy, ey), yb = std::max(sy, ey);
            const float w = std::max(1.0f, roundf(V.size)), px0 = g.ox + xa * g.scale, py0 = g.oy + ya * g.scale, px1 = g.ox + (xb + 1) * g.scale, py1 = g.oy + (yb + 1) * g.scale;
            if (!V.outline) {
                d->AddRectFilled(ImVec2(px0, py0), ImVec2(px1, py1), fill);
            } else {
                const float t = std::min(w * g.scale, std::min(px1 - px0, py1 - py0) * 0.5f);
                d->AddRectFilled(ImVec2(px0, py0), ImVec2(px1, py0 + t), fill), d->AddRectFilled(ImVec2(px0, py1 - t), ImVec2(px1, py1), fill);
                d->AddRectFilled(ImVec2(px0, py0 + t), ImVec2(px0 + t, py1 - t), fill), d->AddRectFilled(ImVec2(px1 - t, py0 + t), ImVec2(px1, py1 - t), fill);
            }
            d->AddRect(ImVec2(px0, py0), ImVec2(px1, py1), edge);
        } else {
            d->AddLine(ImVec2(g.ox + (sx + 0.5f) * g.scale, g.oy + (sy + 0.5f) * g.scale), ImVec2(g.ox + (ex + 0.5f) * g.scale, g.oy + (ey + 0.5f) * g.scale), fill, std::max(V.size * g.scale, 1.0f));
            d->AddLine(ImVec2(g.ox + (sx + 0.5f) * g.scale, g.oy + (sy + 0.5f) * g.scale), ImVec2(g.ox + (ex + 0.5f) * g.scale, g.oy + (ey + 0.5f) * g.scale), edge, 1.0f);
        }
        d->PopClipRect();
    } else if (shaping) { /* released: one paint call, one undo step */
        shaping = false;
        Json j = base();
        Json c = Json::array();
        if (V.tool == ViewState::rect) {
            for (int k : { std::min(sx, ex), std::min(sy, ey), std::max(sx, ex), std::max(sy, ey) })
                c.items.push_back(Json::num(k));
            j.set("rect", c), j.set("outline", Json::boolean_(V.outline)), j.set("width", Json::num(std::max(1.0f, roundf(V.size))));
        } else {
            for (int k : { sx, sy, ex, ey })
                c.items.push_back(Json::num(k));
            j.set("line", c), j.set("width", Json::num(V.size));
        }
        call("paint", j);
    }
    if (over && V.tool != ViewState::off && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt) {
        if (!layer_ok) {
            V.message = "add a layer first (Add in the Layers panel)";
        } else if (V.tool == ViewState::rect || V.tool == ViewState::line) {
            shaping = true, sx = (int)floorf(u), sy = (int)floorf(v);
        } else if (V.tool == ViewState::fill) {
            Json j = base();
            Json at = Json::array();
            at.items.push_back(Json::num(floorf(u))), at.items.push_back(Json::num(floorf(v)));
            static const char* const bys[] = { "region", "island", "polygon", "colour" };
            j.set("at", at), j.set("by", Json::str(bys[V.fill_by])), j.set("tolerance", Json::num(V.tolerance)), j.set("colour_tolerance", Json::num(V.colour_tolerance)), j.set("contiguous", Json::boolean_(V.contiguous));
            call("fill", j);
        } else {
            Json j = base();
            j.set("dabs", stroke_dabs(u, v, u, v, true)), j.set("stroke", Json::str("begin"));
            call("paint", j);
            stroking = true, last_u = u, last_v = v;
        }
    } else if (stroking && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (layer_ok && (u != last_u || v != last_v)) {
            Json j = base();
            j.set("dabs", stroke_dabs(last_u, last_v, u, v, false)), j.set("stroke", Json::str("continue"));
            call("paint", j);
            last_u = u, last_v = v;
        }
    } else if (stroking) {
        Json j = Json::object();
        j.set("stroke", Json::str("end"));
        call("paint", j);
        stroking = false;
    }
    /* the pointer is the texture view's where it is over it (the model's camera stays still) */
    return inside || stroking || shaping;
}

bool texture_area(float x0, float y0, float x1, float y1, float rect[4])
{
    float m[4];
    if (!S.open || V.view == ViewState::model)
        return false;
    split_rects(x0, y0, x1, y1, m, rect);
    return true;
}

namespace {

/* A key's name in layers.keys (a letter, digit, [ or ]) as Dear ImGui's key. */
ImGuiKey key_of(const std::string& n)
{
    if (n.size() != 1)
        return ImGuiKey_None;
    const char c = (char)toupper((unsigned char)n[0]);
    if (c >= 'A' && c <= 'Z')
        return (ImGuiKey)(ImGuiKey_A + (c - 'A'));
    if (c >= '0' && c <= '9')
        return (ImGuiKey)(ImGuiKey_0 + (c - '0'));
    return c == '[' ? ImGuiKey_LeftBracket : c == ']' ? ImGuiKey_RightBracket : ImGuiKey_None;
}

std::string key_label(const char* name, const std::string& key)
{
    if (key.empty())
        return name;
    std::string up = key;
    for (char& c : up)
        c = (char)toupper((unsigned char)c);
    return std::string(name) + " (" + up + ")";
}

/* The stack's page of a model texel's page and palette; -1 when the stack has none. */
int stack_page_of(int gpu_page, int clut)
{
    for (size_t p = 0; p < S.stack.pages.size(); p++) {
        const PageSource& ps = S.src.pages[S.source_page[p]];
        if (ps.page == gpu_page && ps.clut == clut)
            return (int)p;
    }
    return -1;
}

ImU32 sync_colour(float alpha)
{
    const float* c = S.src.sync_colour;
    return IM_COL32((int)(c[0] * 255), (int)(c[1] * 255), (int)(c[2] * 255), (int)(std::min(std::max(alpha, 0.0f), 1.0f) * 255));
}

/* Texel (x, y) outlined on the texture view as it was drawn (scroll and zoom as they are); a texel under 7 pixels still shows as a 7 pixel box. */
void outline_texel(ImDrawList* d, int x, int y, float fill)
{
    const float cx = TV.ox + (x + 0.5f) * TV.scale, cy = TV.oy + (y + 0.5f) * TV.scale, h = std::max(TV.scale * 0.5f, 3.5f);
    d->PushClipRect(ImVec2(TV.x0, TV.y0), ImVec2(TV.x1, TV.y1), true);
    d->AddRectFilled(ImVec2(cx - h, cy - h), ImVec2(cx + h, cy + h), sync_colour(fill));
    d->AddRect(ImVec2(cx - h - 1, cy - h - 1), ImVec2(cx + h + 1, cy + h + 1), IM_COL32(0, 0, 0, 200), 0.0f, 0, 3.0f);
    d->AddRect(ImVec2(cx - h, cy - h), ImVec2(cx + h, cy + h), sync_colour(S.src.sync_outline), 0.0f, 0, 1.5f);
    d->PopClipRect();
}

} // namespace

namespace {
void hover_pick(float x0, float y0, float x1, float y1, bool pointer_free)
{
    H.on = false, H.region = 0;
    ImGuiIO& io = ImGui::GetIO();
    float tr[4], mr[4];
    split_rects(x0, y0, x1, y1, mr, tr);
    const float tx0 = tr[0], ty0 = tr[1];
    float tq[4];
    const bool tex = texture_area(x0, y0, x1, y1, tq) && TV.valid && V.page >= 0 && V.page < (int)S.stack.pages.size();
    if (!S.open || S.stack.pages.empty() || !pointer_free || io.WantCaptureMouse) {
        studio_layers_mark(-1, 0, 0, 0, false, nullptr);
        return;
    }
    const ImVec2 m = io.MousePos;
    const bool in_model = V.view != ViewState::texture && m.y >= mr[1] && m.y < mr[3] && m.x >= mr[0] && m.x < mr[2];
    const bool in_tex = tex && m.y >= ty0 && m.y < tr[3] && m.x >= tx0 && m.x < tr[2];
    const bool split = V.view == ViewState::split;
    ImDrawList* d = ImGui::GetForegroundDrawList();
    if (in_model) {
        H.region = 1;
        int gp, clut, x, y;
        if (studio_layers_pick(S.src.key, m.x, m.y, &gp, &clut, &x, &y)) {
            const int p = stack_page_of(gp, clut);
            if (p >= 0) {
                H.on = true, H.from_model = true, H.page = p, H.gpu_page = gp, H.clut = clut, H.x = x, H.y = y;
                H.places = studio_layers_mark(gp, clut, x, y, V.view != ViewState::texture, &H.visible);
                if (split && tex && p == V.page)
                    outline_texel(d, x, y, S.src.sync_fill);
            }
        }
        if (!H.on)
            studio_layers_mark(-1, 0, 0, 0, false, nullptr);
        if (split && tex && V.tool == ViewState::brush && V.layer >= 0) { /* the model brush's texels, tinted on the texture */
            static std::vector<studio_locate::DiscTexel> disc;
            static float last[5] = { -1, -1, -1, -1, -1 };
            static unsigned last_serial = ~0u;
            const unsigned serial = studio_layers_capture_serial();
            const float now[5] = { m.x, m.y, V.radius, V.hardness, (float)S.src.screen_samples };
            if (memcmp(last, now, sizeof now) || last_serial != serial) {
                std::string why;
                disc.clear();
                studio_layers_screen_texels(S.src.key, m.x, m.y, V.radius, V.hardness, &disc, &why);
                memcpy(last, now, sizeof now), last_serial = serial;
            }
            const PageSource& ps = S.src.pages[S.source_page[V.page]];
            d->PushClipRect(ImVec2(TV.x0, TV.y0), ImVec2(TV.x1, TV.y1), true);
            for (const studio_locate::DiscTexel& t : disc) {
                if (t.page != ps.page || t.clut != ps.clut)
                    continue;
                const float a = S.src.sync_fill * (0.35f + 0.65f * t.cover / 255.0f);
                d->AddRectFilled(ImVec2(TV.ox + t.x * TV.scale, TV.oy + t.y * TV.scale), ImVec2(TV.ox + (t.x + 1) * TV.scale, TV.oy + (t.y + 1) * TV.scale), sync_colour(a));
            }
            d->PopClipRect();
        }
        return;
    }
    if (in_tex) {
        H.region = 2;
        const float u = (m.x - TV.ox) / TV.scale, v = (m.y - TV.oy) / TV.scale;
        const int x = (int)floorf(u), y = (int)floorf(v);
        const PageSource& ps = S.src.pages[S.source_page[V.page]];
        if (x >= 0 && y >= 0 && x < PAGE && y < PAGE) {
            H.on = true, H.from_model = false, H.page = V.page, H.gpu_page = ps.page, H.clut = ps.clut, H.x = x, H.y = y;
            H.places = studio_layers_mark(ps.page, ps.clut, x, y, split, &H.visible);
        } else {
            studio_layers_mark(-1, 0, 0, 0, false, nullptr);
        }
        if (split && V.tool == ViewState::brush && V.layer >= 0) { /* the texture brush's texels, tinted on the model */
            int rect[4];
            unsigned mask = 0;
            const std::vector<studio_locate::PixelTexel>* px = nullptr;
            if (studio_layers_model_pixels(S.src.key, rect, &mask, &px) && px && px->size() >= (size_t)rect[2] * rect[3]) {
                static std::vector<uint8_t> cover(PAGE * PAGE);
                const std::vector<studio_brush::Texel> dab = studio_brush::dab_2d(u, v, V.size, V.hardness, 1.0f);
                for (const studio_brush::Texel& t : dab)
                    cover[(size_t)t.y * PAGE + t.x] = (uint8_t)t.cover;
                d->PushClipRect(ImVec2(mr[0], mr[1]), ImVec2(mr[2], mr[3]), true);
                auto colour = [&](int px_x, int px_y) -> ImU32 { /* 0: not a pixel of the brush's texels */
                    const studio_locate::PixelTexel& t = (*px)[(size_t)(px_y - rect[1]) * rect[2] + (px_x - rect[0])];
                    if (t.page != ps.page || t.clut != ps.clut || t.mesh < 0 || !(mask >> t.mesh & 1))
                        return 0;
                    const int c = cover[(size_t)t.y * PAGE + t.x];
                    return c ? sync_colour(S.src.sync_fill * (0.35f + 0.65f * c / 255.0f)) : 0;
                };
                const int ya = std::max(rect[1], (int)floorf(mr[1])), yb = std::min(rect[1] + rect[3], (int)ceilf(mr[3]));
                const int xa = std::max(rect[0], (int)floorf(mr[0])), xb = std::min(rect[0] + rect[2], (int)ceilf(mr[2]));
                for (int yy = ya; yy < yb; yy++) {
                    int xx = xa;
                    while (xx < xb) {
                        const ImU32 c = colour(xx, yy);
                        int run = 1;
                        while (xx + run < xb && colour(xx + run, yy) == c)
                            run++;
                        if (c)
                            d->AddRectFilled(ImVec2((float)xx, (float)yy), ImVec2((float)(xx + run), (float)(yy + 1)), c);
                        xx += run;
                    }
                }
                d->PopClipRect();
                for (const studio_brush::Texel& t : dab)
                    cover[(size_t)t.y * PAGE + t.x] = 0;
            }
        }
        return;
    }
    studio_layers_mark(-1, 0, 0, 0, false, nullptr);
}

/* Fill by Colour with the Fill tool: the texels the click under the pointer would take, tinted on the Texture view here (and on the model by
 * model_tint through P); layers.fill.preview sets the colour and alphas. */
void colour_preview(float x0, float y0, float x1, float y1)
{
    const bool want = S.open && V.tool == ViewState::fill && V.fill_by == ViewState::colour && V.layer >= 0 && V.layer < (int)S.stack.layers.size() && H.on
        && !ImGui::GetIO().KeyAlt;
    if (!want) {
        P.page = -1, P.sel.clear(), P.sig.clear();
        return;
    }
    char text[160];
    snprintf(text, sizeof text, "%s %d %d %d %d %d %u", S.id.c_str(), H.page, H.x, H.y, V.colour_tolerance, (int)V.contiguous, S.serial);
    if (P.sig != text) {
        P.sig = text;
        P.page = H.page;
        if (!colour_select(H.page, H.x, H.y, V.colour_tolerance, V.contiguous, &P.sel, &P.count).empty())
            P.sel.clear(), P.count = 0;
    }
    if (P.sel.empty() || P.page != V.page || !TV.valid || V.view == ViewState::model)
        return;
    ImDrawList* d = ImGui::GetForegroundDrawList();
    const float* c = S.src.fill_preview_colour;
    const ImU32 col = IM_COL32((int)(c[0] * 255), (int)(c[1] * 255), (int)(c[2] * 255), (int)(std::min(std::max(S.src.fill_preview_alpha, 0.0f), 1.0f) * 255));
    d->PushClipRect(ImVec2(TV.x0, TV.y0), ImVec2(TV.x1, TV.y1), true);
    for (int y = 0; y < PAGE; y++)
        for (int x = 0; x < PAGE; x++) {
            if (!P.sel[(size_t)y * PAGE + x])
                continue;
            int run = 1;
            while (x + run < PAGE && P.sel[(size_t)y * PAGE + x + run])
                run++;
            d->AddRectFilled(ImVec2(TV.ox + x * TV.scale, TV.oy + y * TV.scale), ImVec2(TV.ox + (x + run) * TV.scale, TV.oy + (y + 1) * TV.scale), col);
            x += run;
        }
    d->PopClipRect();
    (void)x0, (void)y0, (void)x1, (void)y1;
}
} // namespace

void hover_sync(float x0, float y0, float x1, float y1, bool pointer_free)
{
    hover_pick(x0, y0, x1, y1, pointer_free);
    colour_preview(x0, y0, x1, y1);
}

bool keys()
{
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || io.KeyCtrl || io.KeyAlt || io.KeySuper)
        return false;
    auto pressed = [&](const std::string& name, bool repeat) {
        const ImGuiKey k = key_of(name);
        return k != ImGuiKey_None && ImGui::IsKeyPressed(k, repeat);
    };
    if (pressed(S.src.key_brush, false))
        V.tool = ViewState::brush, V.erase = false;
    else if (pressed(S.src.key_eraser, false))
        V.tool = ViewState::brush, V.erase = true;
    else if (pressed(S.src.key_fill, false))
        V.tool = ViewState::fill;
    else if (pressed(S.src.key_rect, false))
        V.tool = ViewState::rect;
    else if (pressed(S.src.key_line, false))
        V.tool = ViewState::line;
    else if (pressed(S.src.key_polygons, false))
        V.polygons = !V.polygons;
    else if (pressed(S.src.key_pointer, false))
        V.tool = ViewState::off;
    else if (pressed(S.src.key_mask, false))
        V.mask_overlay = !V.mask_overlay;
    else if (pressed(S.src.key_transparency, false)) {
        S.src.view_transparency = !S.src.view_transparency;
        studio_layers_user_set("layers.view.transparency", S.src.view_transparency ? 1 : 0);
    }
    else {
        const bool smaller = pressed(S.src.key_smaller, true), larger = !smaller && pressed(S.src.key_larger, true);
        if (!smaller && !larger)
            return false;
        const float step = std::max(S.src.key_size_step, 1.01f), f = smaller ? 1 / step : step;
        /* the size is texels on the Texture view, the radius pixels on the Model view; in Split, the half the pointer is on (the model's by default) */
        if (V.view == ViewState::texture || (V.view == ViewState::split && H.region == 2)) {
            V.size = std::min(std::max(V.size * f, 1.0f), S.src.brush_max_size), V.brush_set = true;
        } else {
            V.radius = std::min(std::max(V.radius * f, 1.0f), S.src.screen_max_radius), V.radius_set = true;
        }
    }
    return true;
}

namespace {

int summary_serial = -1;
std::vector<int> coverage_cache;

const std::vector<Preset>& preset_list()
{
    static std::vector<Preset> list;
    if (!presets_loaded)
        list = presets(), presets_loaded = true;
    return list;
}

} // namespace

/* SameLine when the next item (`width` wide) still fits on the line, else the line breaks. */
static void same_line_if_fits(float width)
{
    float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= right)
        ImGui::SameLine();
}

void panel(bool paint_tools)
{
    memset(g_name_rect, 0, sizeof g_name_rect);
    memset(g_delete_rect, 0, sizeof g_delete_rect);
    autoload_tick();
    mask_tick();
    ImGui::PushID("material layers");
    if (!ImGui::CollapsingHeader("Material layers", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::PopID();
        return;
    }
    if (S.open) {
        const int n = (int)S.stack.layers.size();
        const Origin origin = stack_origin(S.id);
        std::string line = "Layers of " + S.id + " (" + std::to_string(n) + (n == 1 ? " layer" : " layers");
        line += ", " + (origin == Origin::Shipped ? S.src.label_shipped : S.src.label_yours);
        struct stat st;
        if (origin != Origin::Shipped && stat((stack_dir(S.id) + "/stack.json").c_str(), &st) == 0) {
            time_t t = (time_t)st.st_mtime;
            char when[16] = "";
            if (const struct tm* lt = localtime(&t))
                strftime(when, sizeof when, "%H:%M", lt);
            line += std::string(", saved ") + when;
        }
        ImGui::TextUnformatted((line + ")").c_str());
        if (origin == Origin::Shipped && ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", S.src.tip_shipped.c_str());
        if (origin == Origin::YoursOverShipped) {
            ImGui::SameLine();
            if (ImGui::SmallButton(S.src.label_revert.c_str())) {
                V.message = revert_stack();
                g_redraw = true;
                ImGui::PopID();
                return;
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", S.src.tip_revert.c_str());
        }
        ImGui::TextDisabled("Scope: %s", scope_label().c_str());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(S.scope.empty() ? "This stack and its bake show on every palette of the model (every game material of a weapon)."
                                              : "This stack and its bake show on this palette of the model only; the other materials have their own.");
        if (can_copy_scope()) {
            const std::string name = S.src.palette_name.empty() ? "this material" : S.src.palette_name;
            if (ImGui::SmallButton(("Copy to " + name).c_str())) {
                V.message = copy_scope();
                g_redraw = true;
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Makes a stack of this material from the open one (the all-materials stack stays as it is): its layers then show on this material alone.");
        }
        ImGui::SameLine();
    }
    if (ImGui::Button(S.open ? "Use the summoned model" : "Make layers for this model")) {
        autoload_error = open_stack();
        autoload_seen = S.open ? S.src.key + "/" + S.src.palette_key : std::string();
        V.message = autoload_error;
        g_redraw = true;
    }
    if (!S.open) {
        ImGui::TextDisabled("A stack of masks and material values over the model's textures.");
        if (!V.message.empty())
            ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "%s", V.message.c_str());
        ImGui::PopID();
        return;
    }
    const float unit = ImGui::GetFontSize();
    // undo, redo and save
    ImGui::BeginDisabled(S.undo.empty());
    if (ImGui::SmallButton("Undo")) {
        std::string label;
        V.message = step(false, &label);
        g_redraw = true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(S.redo.empty());
    if (ImGui::SmallButton("Redo")) {
        std::string label;
        V.message = step(true, &label);
        g_redraw = true;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::SmallButton("Save (bake)")) {
        std::string result;
        V.message = bake(&result);
        if (V.message.empty())
            V.message = "baked: the maps are in the materials folder";
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Writes the layers as maps (and catalog entries) of the user materials. The stack itself is saved after every edit.");
    if (!V.message.empty())
        ImGui::TextColored(ImVec4(1, 0.7f, 0.4f, 1), "%s", V.message.c_str());

    if (paint_tools) {
        // the view
        int view = V.view;
        ImGui::TextDisabled("View");
        ImGui::SameLine();
        ImGui::RadioButton("Model", &view, ViewState::model);
        ImGui::SameLine();
        ImGui::RadioButton("Texture", &view, ViewState::texture);
        ImGui::SameLine();
        ImGui::RadioButton("Split", &view, ViewState::split);
        V.view = (decltype(V.view))view;
        if (S.stack.pages.size() > 1) {
            std::string names;
            for (const Page& pg : S.stack.pages)
                names += pg.label + '\0';
            ImGui::SetNextItemWidth(unit * 12);
            ImGui::Combo("Page", &V.page, names.c_str());
        }
        ImGui::TextDisabled("Show");
        ImGui::SameLine();
        ImGui::RadioButton("Lit", &V.display, 0);
        ImGui::SameLine();
        ImGui::RadioButton("ID colours", &V.display, 1);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Each texel in the ID colour of the top layer that covers it (grey where none does): flat, never saved.");
        ImGui::SameLine();
        ImGui::RadioButton("Channel", &V.display, 2);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("One attribute of the stack as it will be baked, as grey (emissive: the strength times the glow colour).");
        if (V.display == 2) {
            ImGui::SetNextItemWidth(ImGui::CalcTextSize("Roughness").x + ImGui::GetFrameHeight() * 2);
            static const char* const names[] = { "Roughness", "Metal", "Height", "Emissive" };
            ImGui::Combo("##channel", &V.channel, names, ATTRS);
        }
        {
            const std::string label = key_label("Show mask", S.src.key_mask);
            same_line_if_fits(ImGui::CalcTextSize(label.c_str()).x + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
            ImGui::Checkbox((label + "##mask_overlay").c_str(), &V.mask_overlay);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s: the selected layer's mask in its ID colour over the model (Model view and the model half of Split).", label.c_str());
        }
        {
            ImGui::TextDisabled("Backdrop");
            static const char* const names[] = { "Dark", "Light", "Checker" };
            for (int b = 0; b < 3; b++) {
                ImGui::SameLine();
                if (ImGui::RadioButton(names[b], S.src.view_backdrop == b)) {
                    S.src.view_backdrop = b;
                    studio_layers_user_set_text("layers.view.backdrop", b == 1 ? "light" : b == 2 ? "checker" : "dark");
                }
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("What the Texture view shows outside the model's textures.");
            }
            const std::string tlabel = key_label("Transparency", S.src.key_transparency);
            same_line_if_fits(ImGui::CalcTextSize(tlabel.c_str()).x + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
            if (ImGui::Checkbox((tlabel + "##transparency").c_str(), &S.src.view_transparency))
                studio_layers_user_set("layers.view.transparency", S.src.view_transparency ? 1 : 0);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s: texels the game leaves clear (colour 0) as a checker, not the backdrop. They paint like any other texel.", tlabel.c_str());
            const std::string label = key_label("Polygons", S.src.key_polygons);
            same_line_if_fits(ImGui::CalcTextSize(label.c_str()).x + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
            ImGui::Checkbox((label + "##polygons").c_str(), &V.polygons);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s: the model's UV polygons as thin lines over the Texture view (Texture and the texture half of Split).", label.c_str());
        }
        // the brush bar
        ImGui::Separator();
        ImGui::TextDisabled("Brush paints");
        static const int targets[] = { -1, (int)Attr::roughness, (int)Attr::metal, (int)Attr::emissive, (int)Attr::height };
        for (int t : targets) {
            const char* name = t < 0 ? "Mask" : attr_name((Attr)t);
            std::string label = t < 0 ? "Mask" : std::string(1, (char)toupper(name[0])) + (name + 1);
            same_line_if_fits(ImGui::CalcTextSize(label.c_str()).x + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
            ImGui::RadioButton(label.c_str(), &V.target, t);
        }
        int tool = V.tool;
        ImGui::TextDisabled("Tool");
        const struct {
            const char* name;
            const char* about;
            const std::string* key;
            int value;
        } tool_radios[] = {
            { "Pointer", "Tool off: left orbits the model.", &S.src.key_pointer, ViewState::off },
            { "Brush", "Paints with the brush (mode Add).", &S.src.key_brush, ViewState::brush },
            { "Fill", "Bucket fill by Region, Island or Polygon (the choice below).", &S.src.key_fill, ViewState::fill },
            { "Rectangle", "Drag corner to corner on the Texture view (Shift: a square).", &S.src.key_rect, ViewState::rect },
            { "Line", "Drag from end to end on the Texture view, as wide as Size (Shift: 45 degree steps).", &S.src.key_line, ViewState::line },
        };
        for (const auto& r : tool_radios) {
            const std::string label = key_label(r.name, *r.key);
            if (r.value != ViewState::off)
                same_line_if_fits(ImGui::CalcTextSize(label.c_str()).x + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
            else
                ImGui::SameLine();
            ImGui::RadioButton((label + "##tool_" + std::to_string(r.value)).c_str(), &tool, r.value);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s%s", label.c_str(), (std::string(": ") + r.about).c_str());
        }
        V.tool = (decltype(V.tool))tool;
        if (V.tool == ViewState::fill) {
            static const char* const by_names[] = { "Region", "Island", "Polygon", "Colour" };
            ImGui::TextDisabled("Fill by");
            for (int k = 0; k < 4; k++) {
                ImGui::SameLine();
                int by = V.fill_by;
                if (ImGui::RadioButton((std::string(by_names[k]) + "##fill_by").c_str(), &by, k))
                    V.fill_by = (decltype(V.fill_by))by;
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s", k == 0 ? "The connected texels whose value matches the clicked one, stopping at the edge of the UV islands: click inside a drawn box to fill the box."
                                        : k == 1 ? "The whole UV island under the pointer."
                                        : k == 2 ? "The one polygon (triangle or quad) under the pointer."
                                                 : "Every texel of the page that has the clicked texel's colour (Select > Color Range): a preview tints them as the pointer moves.");
            }
            if (V.fill_by == ViewState::region) {
                ImGui::SetNextItemWidth(-unit * 5);
                ImGui::SliderInt("Tolerance", &V.tolerance, 0, 255);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Region fill: how far (0..255) a texel's value may differ from the clicked one.");
            }
            if (V.fill_by == ViewState::colour) {
                ImGui::SetNextItemWidth(-unit * 5);
                ImGui::SliderInt("Tolerance##colour", &V.colour_tolerance, 0, 255);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Colour fill: how far (0..255) a colour channel of a texel may differ from the clicked texel's; 0 is the same colour exactly.");
                ImGui::Checkbox("Contiguous##colour", &V.contiguous);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Only the texels of that colour joined to the clicked one, stopping at the edge of the UV islands; off takes the colour all over the page.");
            }
        } else if (V.tool == ViewState::rect) {
            ImGui::TextDisabled("Shape");
            ImGui::SameLine();
            if (ImGui::RadioButton("Filled##rect_mode", !V.outline))
                V.outline = false;
            ImGui::SameLine();
            if (ImGui::RadioButton("Outline##rect_mode", V.outline))
                V.outline = true;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("An outline is as wide as Size, in texels.");
        }
        if ((V.tool == ViewState::rect || V.tool == ViewState::line) && V.view == ViewState::model)
            ImGui::TextColored(ImVec4(1, 0.8f, 0.4f, 1), "Rectangle and Line draw on the Texture view: switch to Texture or Split.");
        else if (V.tool == ViewState::brush && V.view != ViewState::texture)
            ImGui::TextDisabled("Left paints the model; Alt+left orbits, middle pans, wheel zooms.");
        if (V.view != ViewState::texture) {
            ImGui::SetNextItemWidth(-unit * 5);
            ImGui::SliderFloat("Radius", &V.radius, 1, S.src.screen_max_radius, "%.0f px", ImGuiSliderFlags_Logarithmic);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("The brush on the model, in pixels (%s smaller, %s larger).", S.src.key_smaller.c_str(), S.src.key_larger.c_str());
        }
        ImGui::SetNextItemWidth(-unit * 5);
        ImGui::SliderFloat("Size##brush_size", &V.size, 1, S.src.brush_max_size, "%.1f texels", ImGuiSliderFlags_Logarithmic);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("The brush on the texture, in texels (%s smaller, %s larger).", S.src.key_smaller.c_str(), S.src.key_larger.c_str());
        ImGui::SetNextItemWidth(-unit * 5);
        ImGui::SliderFloat("Hardness", &V.hardness, 0, 1, "%.2f");
        ImGui::SetNextItemWidth(-unit * 5);
        ImGui::SliderFloat("Flow", &V.flow, 0, 1, "%.2f");
        if (V.target >= 0) {
            ImGui::SetNextItemWidth(-unit * 5);
            ImGui::SliderFloat("Value", &V.value, 0, 1, "%.2f");
        }
        int mode = V.erase ? 1 : 0;
        ImGui::RadioButton("Add##brush_mode", &mode, 0);
        ImGui::SameLine();
        {
            const std::string label = key_label("Erase", S.src.key_eraser);
            ImGui::RadioButton((label + "##brush_erase").c_str(), &mode, 1);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s: the brush takes paint away (the Brush tool in Erase mode).", label.c_str());
        }
        V.erase = mode == 1;
        ImGui::SameLine();
        if (ImGui::SmallButton("Fill the page") && V.layer < (int)S.stack.layers.size()) {
            Json j = layer_params(V.layer);
            j.set("target", Json::str(V.target < 0 ? "mask" : attr_name((Attr)V.target))), j.set("page", Json::num(V.page));
            j.set("erase", Json::boolean_(V.erase)), j.set("value", Json::num(V.target < 0 ? 255 : V.value * 255));
            call("fill", j);
        }
    } else {
        ImGui::TextDisabled("Painting is in rood-studio (Texture view); layers, modes and presets here.");
    }

    // the layers, top first
    ImGui::Separator();
    ImGui::TextDisabled("Layers");
    if (summary_serial != (int)S.serial || coverage_cache.size() != S.stack.layers.size()) {
        coverage_cache.assign(S.stack.layers.size(), 0);
        for (size_t i = 0; i < S.stack.layers.size(); i++)
            coverage_cache[i] = mask_texels(S.stack.layers[i]);
        summary_serial = (int)S.serial;
    }
    const int n = (int)S.stack.layers.size();
    V.layer = std::min(std::max(V.layer, 0), std::max(n - 1, 0));
    if (ImGui::BeginChild("##layer list", ImVec2(0, ImGui::GetFrameHeightWithSpacing() * std::max(S.src.panel_rows, 2)), ImGuiChildFlags_Borders)) {
        for (int i = n - 1; i >= 0; i--) {
            Layer& l = S.stack.layers[i];
            ImGui::PushID(i);
            bool visible = l.visible;
            if (ImGui::Checkbox("##eye", &visible)) {
                Json j = layer_params(i);
                j.set("visible", Json::boolean_(visible));
                call("set", j);
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Show or hide the layer");
            ImGui::SameLine();
            ImVec4 colour((l.id_colour >> 16 & 255) / 255.0f, (l.id_colour >> 8 & 255) / 255.0f, (l.id_colour & 255) / 255.0f, 1);
            ImGui::ColorButton("##id", colour, ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoPicker, ImVec2(unit, unit));
            ImGui::SameLine();
            char label[160];
            snprintf(label, sizeof label, "%s  (%d texels, %s)##row", l.name.c_str(), i < (int)coverage_cache.size() ? coverage_cache[i] : 0, blend_name(l.blend));
            if (ImGui::Selectable(label, V.layer == i))
                V.layer = i;
            ImGui::PopID();
        }
        if (n == 0)
            ImGui::TextDisabled("No layers: Add one, then paint its mask.");
    }
    ImGui::EndChild();
    if (ImGui::SmallButton("Add")) {
        call("add");
        V.layer = (int)S.stack.layers.size() - 1;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(n == 0);
    if (ImGui::SmallButton("Duplicate")) {
        call("duplicate", layer_params(V.layer));
        V.layer++;
    }
    ImGui::SameLine();
    const bool deleting = ImGui::SmallButton("Delete");
    g_delete_rect[0] = ImGui::GetItemRectMin().x, g_delete_rect[1] = ImGui::GetItemRectMin().y;
    g_delete_rect[2] = ImGui::GetItemRectSize().x, g_delete_rect[3] = ImGui::GetItemRectSize().y;
    if (deleting) {
        call("delete", layer_params(V.layer));
        V.layer = std::min(V.layer, std::max((int)S.stack.layers.size() - 1, 0));
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(V.layer >= n - 1);
    if (ImGui::SmallButton("Up")) {
        Json j = layer_params(V.layer);
        j.set("to", Json::num(V.layer + 1));
        call("move", j);
        V.layer++;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(V.layer <= 0);
    if (ImGui::SmallButton("Down")) {
        Json j = layer_params(V.layer);
        j.set("to", Json::num(V.layer - 1));
        call("move", j);
        V.layer--;
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();

    // the selected layer's properties (the count read again: Add, Duplicate, Delete, Up and Down above may have changed the list this frame)
    const int now = (int)S.stack.layers.size();
    if (now > 0 && V.layer >= 0 && V.layer < now) {
        const int i = V.layer;
        const Layer& l = S.stack.layers[i];
        ImGui::Separator();
        ImGui::TextDisabled("Layer properties");
        ImGui::PushID("props");
        char name[96];
        snprintf(name, sizeof name, "%s", l.name.c_str());
        ImGui::SetNextItemWidth(-unit * 5);
        const bool name_changed = ImGui::InputText("Name", name, sizeof name, ImGuiInputTextFlags_EnterReturnsTrue);
        g_name_rect[0] = ImGui::GetItemRectMin().x, g_name_rect[1] = ImGui::GetItemRectMin().y;
        g_name_rect[2] = ImGui::GetItemRectSize().x, g_name_rect[3] = ImGui::GetItemRectSize().y;
        if (name_changed || ImGui::IsItemDeactivatedAfterEdit()) {
            if (l.name != name) {
                Json j = layer_params(i);
                j.set("name", Json::str(name));
                call("set", j);
            }
        }
        float rgb[3] = { (l.id_colour >> 16 & 255) / 255.0f, (l.id_colour >> 8 & 255) / 255.0f, (l.id_colour & 255) / 255.0f };
        ImGui::SetNextItemWidth(-unit * 5);
        if (ImGui::ColorEdit3("ID colour", rgb, ImGuiColorEditFlags_NoInputs)) {
            Json j = layer_params(i);
            j.set("id_colour", Json::str(hex_colour((uint32_t)((int)(rgb[0] * 255 + 0.5f) << 16 | (int)(rgb[1] * 255 + 0.5f) << 8 | (int)(rgb[2] * 255 + 0.5f)))));
            call("set", j);
        }
        int blend = (int)l.blend;
        std::string blends;
        for (int b = 0; b <= (int)Blend::min; b++)
            blends += std::string(blend_name((Blend)b)) + '\0';
        ImGui::SetNextItemWidth(unit * 9);
        if (ImGui::Combo("Blend", &blend, blends.c_str())) {
            Json j = layer_params(i);
            j.set("blend", Json::str(blend_name((Blend)blend)));
            call("set", j);
        }
        int mm = (int)l.mask_mode;
        std::string modes;
        for (int b = 0; b <= (int)MaskMode::intersect; b++)
            modes += std::string(mask_mode_name((MaskMode)b)) + '\0';
        ImGui::SetNextItemWidth(unit * 9);
        if (ImGui::Combo("Mask mode", &mm, modes.c_str())) {
            Json j = layer_params(i);
            j.set("mask_mode", Json::str(mask_mode_name((MaskMode)mm)));
            call("set", j);
        }
        mask_source_panel(i, unit);
        float opacity = l.opacity;
        ImGui::SetNextItemWidth(-unit * 5);
        ImGui::SliderFloat("Opacity", &opacity, 0, 1, "%.2f");
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            Json j = layer_params(i);
            j.set("opacity", Json::num(opacity));
            call("set", j);
        }
        static const int order[] = { (int)Attr::roughness, (int)Attr::metal, (int)Attr::emissive, (int)Attr::height };
        for (int a : order) {
            const AttrState& st = l.attr[a];
            const char* an = attr_name((Attr)a);
            std::string title = std::string(1, (char)toupper(an[0])) + (an + 1);
            ImGui::PushID(an);
            int state = !st.set ? 0 : painted(st) ? 2 : 1; /* unset, flat, painted */
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(title.c_str());
            ImGui::SameLine(unit * 6);
            ImGui::SetNextItemWidth(unit * 5.5f);
            if (ImGui::Combo("##state", &state, "unset\0flat\0painted\0") && state != (!st.set ? 0 : painted(st) ? 2 : 1)) {
                Json j = layer_params(i);
                j.set("attr", Json::str(an));
                if (state == 0)
                    j.set("set", Json::boolean_(false));
                else if (state == 1)
                    j.set("set", Json::boolean_(true)), j.set("clear_painted", Json::boolean_(true));
                else
                    j.set("set", Json::boolean_(true));
                call("set", j);
                if (state == 2 && paint_tools) { /* painted: the brush paints it */
                    V.target = a, V.tool = ViewState::brush, V.view = V.view == ViewState::model ? ViewState::texture : V.view;
                }
            }
            if (paint_tools) {
                ImGui::SameLine();
                if (ImGui::SmallButton("Paint")) {
                    V.target = a, V.tool = ViewState::brush;
                    if (V.view == ViewState::model)
                        V.view = ViewState::texture;
                }
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Paint this attribute with the brush");
            }
            if (st.set) {
                float flat = st.flat;
                ImGui::SetNextItemWidth(-1);
                ImGui::SliderFloat("##flat", &flat, 0, 1, "%.2f");
                if (ImGui::IsItemDeactivatedAfterEdit()) {
                    Json j = layer_params(i);
                    j.set("attr", Json::str(an)), j.set("flat", Json::num(flat));
                    call("set", j);
                }
                if (!painted(st) && (a == (int)Attr::roughness || a == (int)Attr::metal)) { /* Vary by texture: the range the flat value moves in */
                    if (!st.ranged) {
                        if (ImGui::SmallButton("Add range")) {
                            Json j = layer_params(i), r = Json::array();
                            r.items.push_back(Json::num(std::max(st.flat - 0.2f, 0.0f))), r.items.push_back(Json::num(std::min(st.flat + 0.2f, 1.0f)));
                            j.set("attr", Json::str(an)), j.set("range", r);
                            if (l.vary <= 0)
                                j.set("vary", Json::num(0.8));
                            call("set", j);
                        }
                        if (ImGui::IsItemHovered())
                            ImGui::SetTooltip("Let the texture's brightness (and the noise) move this value inside a range: Vary by texture");
                    } else {
                        float lo = st.lo, hi = st.hi;
                        ImGui::SetNextItemWidth(-unit * 9);
                        ImGui::DragFloatRange2("##range", &lo, &hi, 0.005f, 0, 1, "%.2f", "%.2f");
                        if (ImGui::IsItemDeactivatedAfterEdit()) {
                            Json j = layer_params(i), r = Json::array();
                            r.items.push_back(Json::num(lo)), r.items.push_back(Json::num(hi));
                            j.set("attr", Json::str(an)), j.set("range", r);
                            call("set", j);
                        }
                        ImGui::SameLine();
                        bool up = st.dir >= 0;
                        if (ImGui::Checkbox("Bright = high", &up)) {
                            Json j = layer_params(i);
                            j.set("attr", Json::str(an)), j.set("dir", Json::num(up ? 1 : -1));
                            call("set", j);
                        }
                        ImGui::SameLine();
                        if (ImGui::SmallButton("x")) {
                            Json j = layer_params(i);
                            j.set("attr", Json::str(an)), j.set("range", Json());
                            call("set", j);
                        }
                        if (ImGui::IsItemHovered())
                            ImGui::SetTooltip("Take the range away: the flat value everywhere");
                    }
                }
            }
            ImGui::PopID();
        }
        bool any_range = false;
        for (const AttrState& st : l.attr)
            any_range |= st.set && st.ranged;
        if (any_range) {
            float vary = l.vary, noise = l.noise;
            ImGui::SetNextItemWidth(-unit * 7);
            ImGui::SliderFloat("Vary by texture", &vary, 0, 1, "%.2f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("How far the flat values follow the texture's brightness inside their ranges (0: flat)");
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                Json j = layer_params(i);
                j.set("vary", Json::num(vary));
                call("set", j);
            }
            ImGui::SetNextItemWidth(-unit * 7);
            ImGui::SliderFloat("Noise", &noise, 0, 1, "%.2f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("A fixed per-texel scatter inside the ranges (the same every bake)");
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                Json j = layer_params(i);
                j.set("noise", Json::num(noise));
                call("set", j);
            }
        }
        if (l.attr[(int)Attr::emissive].set) {
            float c[3] = { l.emissive_rgb[0], l.emissive_rgb[1], l.emissive_rgb[2] };
            ImGui::SetNextItemWidth(-unit * 5);
            if (ImGui::ColorEdit3("Glow colour", c, ImGuiColorEditFlags_NoInputs)) {
                Json j = layer_params(i), rgbj = Json::array();
                for (float k : c)
                    rgbj.items.push_back(Json::num(k));
                j.set("emissive_rgb", rgbj);
                call("set", j);
            }
        }
        {
            const std::vector<detail::Binding>& bindings = detail::bindings();
            ImGui::SetNextItemWidth(unit * 9);
            if (ImGui::BeginCombo("Detail", l.detail.empty() ? "None" : l.detail.c_str())) {
                if (ImGui::Selectable("None", l.detail.empty())) {
                    Json j = layer_params(i);
                    j.set("detail", Json::str(""));
                    call("set", j);
                }
                for (const detail::Binding& b : bindings)
                    if (ImGui::Selectable((b.name + (b.has_tile ? "" : " (no tile in the cache)")).c_str(), l.detail == b.name)) {
                        Json j = layer_params(i);
                        j.set("detail", Json::str(b.name));
                        call("set", j);
                    }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("TextureCan normal and roughness detail on this layer's mask (material-detail.json); a preset sets it too.\nSaved with the bake (detail, detail_cover maps).");
        }
        const std::vector<Preset>& list = preset_list();
        static int chosen = 0;
        if (!list.empty()) {
            chosen = std::min(chosen, (int)list.size() - 1);
            ImGui::SetNextItemWidth(unit * 9);
            if (ImGui::BeginCombo("##preset", list[(size_t)chosen].id.c_str())) {
                for (int k = 0; k < (int)list.size(); k++)
                    if (ImGui::Selectable(list[(size_t)k].id.c_str(), k == chosen))
                        chosen = k;
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::Button("Apply preset")) {
                Json j = layer_params(i);
                j.set("id", Json::str(list[(size_t)chosen].id));
                call("preset", j);
            }
        }
        ImGui::PopID();
    }
    ImGui::PopID();
}

} // namespace studio_layers
