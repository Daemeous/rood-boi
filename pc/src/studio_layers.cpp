// The material layer stack in the studio (studio_layers.h).
#include "studio_layers.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <deque>
#include <map>

#include "emissive.h"
#include "material_stack.h"
#include "materials.h"

using prefab::Json;
using namespace mstack;

namespace studio_layers {
namespace {

const int PAGE = 256; /* a texture page is 256 x 256 texels */

/* One undo entry. It keeps only what the edit touched: a whole layer (add, duplicate, delete, set, preset: before and after) or,
 * for a stroke or fill, the rectangle of the one plane (or the value and painted planes of one attribute) it changed. */
struct Edit {
    enum Kind { insert, remove, move, replace, rect } kind = replace;
    std::string label;
    int layer = 0, to = 0; /* the layer's index (move: from, to) */
    Layer before, after;   /* insert: after; remove: before; replace: both */
    int page = 0, attr = -1; /* rect: the page; the attribute (-1: the mask) */
    Rect r = { 0, 0, 0, 0 };
    std::vector<uint8_t> b_main, a_main, b_touched, a_touched; /* rect: the plane's bytes in r (an attribute: value / painted) */
    bool b_set = false, a_set = false;                         /* rect: the attribute's `set` */
};

struct State {
    bool open = false;
    ModelSource src;
    Stack stack;
    std::vector<int> source_page;            /* stack page -> src.pages index */
    std::vector<Result> evaluated;           /* per page: the stack's maps now */
    std::vector<std::array<bool, ATTRS>> pushed; /* per page and attribute: a live map is set for its slices */
    std::vector<char> pushed_rgb;            /* per page: a live emissive_rgb map is set for its slices */
    bool dirty = false;                       /* edits since the last bake (no bake yet: since the stack was made) */
    std::string save_error;
    std::deque<Edit> undo, redo; /* the edit history (oldest first in undo; the newest undone edit last in redo) */
} S;

std::string object_text() { return "m" + S.src.key; }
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
    const materials::Entry* e = materials::find_object_match(obj, s.key, bw, bh, {}, -1, -1);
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

/* ------------------------------------------------------------------ live preview */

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
    /* The glow colour (emissive_rgb, RGB8 per texel): where the stack's colour differs from the game layer's. */
    bool differs = r.emissive_rgb.v != pg.base_emissive_rgb.v;
    if (!differs && !S.pushed_rgb[p])
        return;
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
}

void refresh(int p, Rect r)
{
    evaluate_rect(S.stack, p, r, S.evaluated[p]);
    push_page(p);
}
void refresh_all()
{
    for (int p = 0; p < (int)S.stack.pages.size(); p++)
        refresh(p, { 0, 0, PAGE, PAGE });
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
void apply(const Edit& e, bool use_after)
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

std::string summary()
{
    Json j = Json::object();
    j.set("model_key", Json::str(S.src.key));
    j.set("model_legacy", Json::str(S.stack.model_legacy));
    j.set("placed", Json::boolean_(true));
    Json pages = Json::array();
    for (size_t p = 0; p < S.stack.pages.size(); p++) {
        const Page& pg = S.stack.pages[p];
        Json o = Json::object();
        o.set("label", Json::str(pg.label));
        o.set("texture_key", Json::str(pg.texture_key));
        o.set("w", Json::num(pg.w));
        o.set("h", Json::num(pg.h));
        o.set("textures", Json::num((double)S.src.pages[S.source_page[p]].slices.size()));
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
        Json attrs = Json::object();
        for (int a = 0; a < ATTRS; a++) {
            Json st = Json::object();
            st.set("set", Json::boolean_(l.attr[a].set));
            st.set("flat", Json::num(l.attr[a].flat));
            attrs.set(attr_name((Attr)a), st);
        }
        o.set("attrs", attrs);
        Json rgb = Json::array();
        for (float c : l.emissive_rgb)
            rgb.items.push_back(Json::num(c));
        o.set("emissive_rgb", rgb);
        layers.items.push_back(o);
    }
    j.set("layers", layers);
    j.set("dirty", Json::boolean_(S.dirty));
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

std::string open_stack()
{
    ModelSource src;
    std::string why;
    if (!studio_layers_source(&src, &why))
        return S.open ? "" : why; /* (an open stack stays open while a new picture is on its way) */
    if (S.open && S.src.key == src.key) {
        S.src.pages = src.pages; /* (the textures the picture has now) */
        return "";
    }
    if (S.open)
        clear_live_all();
    S = State();
    S.src = src;
    Stack stack;
    std::string error;
    std::vector<int> map;
    std::vector<PageSource> usable;
    for (const PageSource& ps : src.pages)
        if (!ps.slices.empty())
            usable.push_back(ps);
    S.src.pages = usable;
    if (usable.empty())
        return "the model has no textures to put layers on";
    auto existing = list_stacks();
    if (std::find(existing.begin(), existing.end(), src.key) != existing.end()) {
        if (!load(src.key, &stack, &error))
            return "the stack of model " + src.key + " exists but cannot be read (left as it is): " + error;
        for (const Page& pg : stack.pages) {
            int found = -1;
            for (size_t i = 0; i < usable.size(); i++)
                if (page_label(src.key, usable[i].page, usable[i].clut) == pg.label)
                    found = (int)i;
            if (found < 0)
                return "the stack of model " + src.key + " has a page (" + pg.label + ") this model does not show now; the stack is left as it is";
            map.push_back(found);
        }
    } else {
        stack.model_key = src.key, stack.model_legacy = src.legacy;
        for (size_t i = 0; i < usable.size(); i++) {
            stack.pages.push_back(snapshot_page(usable[i]));
            map.push_back((int)i);
        }
        if (!save(stack, &error))
            return "cannot save the new stack: " + error;
    }
    S.stack = std::move(stack);
    S.source_page = map;
    S.evaluated.assign(S.stack.pages.size(), Result());
    S.pushed.assign(S.stack.pages.size(), std::array<bool, ATTRS>{ false, false, false, false });
    S.pushed_rgb.assign(S.stack.pages.size(), 0);
    S.open = true;
    refresh_all();
    return "";
}

/* ------------------------------------------------------------------ presets */

struct Preset {
    std::string id;
    bool has[ATTRS] = { false, false, false, false };
    float value[ATTRS] = { 0, 0, 0, 0 };
    bool has_rgb = false;
    float rgb[3] = { 1, 1, 1 };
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
    if (std::string an = text(p, "attr"); !an.empty()) {
        int a;
        if (!attr_of(an, &a))
            return "attr: roughness, metal, height or emissive";
        if (number(p, "flat", &v))
            l.attr[a].flat = (float)std::min(std::max(v, 0.0), 1.0), l.attr[a].set = true;
        if (p.get("set"))
            l.attr[a].set = flag(p, "set", true);
        if (flag(p, "clear_painted", false))
            for (Plane& t : l.attr[a].touched)
                std::fill(t.v.begin(), t.v.end(), 0);
    }
    return "";
}

std::string op_paint(const Json& p, bool fill, Edit* rec)
{
    int li, pi;
    if (std::string e = layer_index(p, &li); !e.empty())
        return e;
    if (std::string e = page_index(p, &pi); !e.empty())
        return e;
    Layer& l = S.stack.layers[li];
    std::string target = text(p, "target");
    int a = -1;
    if (target != "mask" && !attr_of(target, &a))
        return "target: mask, roughness, metal, height or emissive";
    bool erase = flag(p, "erase", false);
    Plane& mask = l.mask[pi];
    const Plane b_main = a < 0 ? mask : l.attr[a].value[pi], b_touched = a < 0 ? Plane() : l.attr[a].touched[pi];
    const bool b_set = a < 0 ? false : l.attr[a].set;
    int x0 = PAGE, y0 = PAGE, x1 = -1, y1 = -1;
    auto touch = [&](int x, int y, int value) {
        size_t i = (size_t)y * PAGE + x;
        if (a < 0) {
            int old = mask.v[i];
            mask.v[i] = (uint8_t)(erase ? old * (255 - value) / 255 : std::max(old, value));
        } else {
            AttrState& st = l.attr[a];
            st.touched[pi].v[i] = erase ? 0 : 255;
            if (!erase)
                st.value[pi].v[i] = (uint8_t)value;
        }
        x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
    };
    auto clamp255 = [](double v) { return (int)std::min(std::max(v, 0.0), 255.0 + 0.0); };
    if (!fill) {
        const Json* texels = p.get("texels");
        if (!texels || texels->type != Json::Array)
            return "texels: [[x, y, value 0..255], ...]";
        for (const Json& t : texels->items) {
            if (t.type != Json::Array || t.items.size() < 2)
                return "texels: [[x, y, value 0..255], ...]";
            int x = (int)t.items[0].number, y = (int)t.items[1].number;
            if (x < 0 || y < 0 || x >= PAGE || y >= PAGE)
                continue;
            touch(x, y, t.items.size() > 2 ? clamp255(t.items[2].number) : 255);
        }
    } else {
        if (p.get("island"))
            return "fill island: not built yet (the studio's brush work, plan Task 6)";
        int rx = 0, ry = 0, rw = PAGE, rh = PAGE;
        if (const Json* r = p.get("rect")) {
            if (r->type != Json::Array || r->items.size() != 4)
                return "rect: [x, y, w, h]";
            rx = (int)r->items[0].number, ry = (int)r->items[1].number, rw = (int)r->items[2].number, rh = (int)r->items[3].number;
        }
        double value = 255;
        number(p, "value", &value);
        for (int y = std::max(ry, 0); y < std::min(ry + rh, PAGE); y++)
            for (int x = std::max(rx, 0); x < std::min(rx + rw, PAGE); x++)
                touch(x, y, clamp255(value));
    }
    if (a >= 0 && x1 >= 0 && !erase)
        l.attr[a].set = true;
    if (x1 >= 0) {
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
    } else {
        rec->label.clear(); /* (no texel changed: no entry) */
    }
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
    Json maps = Json::array(), entries = Json::array();
    std::vector<std::string> keys_written;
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
            e.key = s.key, e.w = bw, e.h = bh;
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
    std::string op = text(params, "op");
    if (op.empty())
        op = "list";
    if (op == "list") {
        Json stacks = Json::array();
        std::vector<std::string> keys = list_stacks();
        if (S.open && std::find(keys.begin(), keys.end(), S.src.key) == keys.end())
            keys.push_back(S.src.key);
        for (const std::string& key : keys) {
            Json o = Json::object();
            o.set("model_key", Json::str(key));
            o.set("placed", Json::boolean_((S.open && S.src.key == key) || studio_layers_key_known(key)));
            if (S.open && S.src.key == key)
                o.set("open", Json::boolean_(true));
            stacks.items.push_back(o);
        }
        *result = ",\"stacks\":" + compact(stacks);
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
    if (!S.open)
        return "no stack is open: layers {op: open} first (the summoned model's stack)";
    std::string error;
    int li = -1;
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
            if (found->has[a])
                l.attr[a].set = true, l.attr[a].flat = std::min(std::max(found->value[a], 0.0f), 1.0f);
        if (found->has_rgb)
            for (int k = 0; k < 3; k++)
                l.emissive_rgb[k] = std::min(std::max(found->rgb[k], 0.0f), 1.0f);
        rec.after = l;
        record(std::move(rec));
        refresh_all();
        error = commit();
    } else if (op == "paint" || op == "fill") {
        Edit rec;
        if (std::string e = op_paint(params, op == "fill", &rec); !e.empty())
            return e;
        if (!rec.label.empty())
            record(std::move(rec));
        error = commit();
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
        if (std::string e = layer_index(params, &li); !e.empty() && target != "result")
            return e;
        if (std::string e = page_index(params, &pi); !e.empty())
            return e;
        const Layer* l = target == "result" ? nullptr : &S.stack.layers[li];
        const Plane* plane = nullptr;
        if (target == "result" && attr_of(text(params, "attr"), &a))
            plane = &S.evaluated[pi].attr[a]; /* the stack's evaluated map of the attribute */
        else if (target == "mask")
            plane = &l->mask[pi];
        else if (l && attr_of(target, &a))
            plane = &l->attr[a].value[pi];
        if (!plane)
            return "target: mask, roughness, metal, height or emissive, or result with attr";
        return plane_reply(params, plane->v.data(), plane->w, plane->h, "", result);
    } else if (op == "bake") {
        return bake(result);
    } else if (op == "undo" || op == "redo") {
        std::string label;
        if (std::string e = step(op == "redo", &label); !e.empty())
            return e;
        *result = ",\"label\":" + compact(Json::str(label)) + ",\"layers\":" + summary();
        return S.save_error.empty() ? "" : "the edit is made but the stack could not be saved: " + S.save_error;
    } else {
        return "layers op: list, open, add, duplicate, delete, move, set, preset, paint, fill, get_plane, bake, undo, redo";
    }
    *result = ",\"layers\":" + summary();
    return error;
}

} // namespace studio_layers
