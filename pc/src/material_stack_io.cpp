// The material layer stack's file (material_stack.h): stack.json (format 2, 1 loads) and one 8-bit PNG per plane, in
// <stacks root>/<model key>/. Plain JSON and PNG, so tools and Lua can read it without the studio. The PNGs are grey
// (RGB for the emissive colour), written and read by png_io.cpp, so a plane edited elsewhere still loads.
#include "material_stack.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <filesystem>
#include <map>
#include <set>

#include "light_prefabs.h"
#include "png_io.h"

namespace fs = std::filesystem;
using prefab::Json;

namespace mstack {

/* ------------------------------------------------------------------ names */

static const char* const BLENDS[] = { "normal", "add", "subtract", "multiply", "screen", "max", "min" };
static const char* const MASK_MODES[] = { "own", "clip", "subtract", "intersect" };
static const char* const ATTR_NAMES[] = { "roughness", "metal", "height", "emissive" };

const char* blend_name(Blend b) { return BLENDS[(int)b]; }
const char* mask_mode_name(MaskMode m) { return MASK_MODES[(int)m]; }
const char* attr_name(Attr a) { return ATTR_NAMES[(int)a]; }
bool blend_from_name(const std::string& name, Blend* out)
{
    for (int i = 0; i < 7; i++)
        if (name == BLENDS[i])
            return *out = (Blend)i, true;
    return false;
}
bool mask_mode_from_name(const std::string& name, MaskMode* out)
{
    for (int i = 0; i < 4; i++)
        if (name == MASK_MODES[i])
            return *out = (MaskMode)i, true;
    return false;
}

/* ------------------------------------------------------------------ PNG */

namespace {

std::string encode_png(const Plane& p, int channels)
{
    std::string png;
    pngio::encode(p.w, p.h, channels, p.v.data(), &png);
    return png;
}

/* Into `channels` (1 or 3) per texel: grey by luminance, RGB from grey by repetition, alpha dropped. */
bool decode_png(const std::string& file, int channels, Plane* out, std::string* error)
{
    int w, h;
    std::vector<uint8_t> rgba;
    if (!pngio::decode_rgba(file, &w, &h, &rgba, error))
        return false;
    out->w = w, out->h = h, out->v.resize((size_t)w * h * channels);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        const uint8_t* s = &rgba[i * 4];
        if (channels == 3)
            memcpy(&out->v[i * 3], s, 3);
        else
            out->v[i] = (uint8_t)((s[0] * 299 + s[1] * 587 + s[2] * 114 + 500) / 1000);
    }
    return true;
}

/* ------------------------------------------------------------------ files */

bool safe_name(const std::string& s)
{
    if (s.empty() || s == "." || s == "..")
        return false;
    for (char c : s)
        if (!(isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.' || c == '@'))
            return false;
    return s.find("..") == std::string::npos;
}

bool read_file(const std::string& path, std::string* out)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    char buf[65536];
    out->clear();
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        out->append(buf, n);
    fclose(f);
    return true;
}
bool write_file(const std::string& path, const std::string& data)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f)
        return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    return fclose(f) == 0 && ok;
}

struct Out {
    std::string name, data;
};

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
bool plane_ok(const Plane& p, int w, int h, int channels) { return p.w == w && p.h == h && p.v.size() == (size_t)w * h * channels; }

} // namespace

std::string stack_id(const std::string& model_key, const std::string& palette_key)
{
    return palette_key.empty() ? model_key : model_key + "-c" + palette_key;
}

std::string stack_dir(const std::string& model_key)
{
    const char* e = getenv("ROOD_PAINT_STACKS");
    std::string root = e && *e ? e : "pc/user/paint/stacks";
    return root + "/" + model_key + "/";
}

std::string shipped_stack_dir(const std::string& id)
{
    const char* e = getenv("ROOD_SHIPPED_STACKS");
    if (e && *e)
        return std::string(e) + "/" + id + "/";
    const char* m = getenv("ROOD_MATERIALS_SHIPPED");
    return std::string(m && *m ? m : "pc/assets/materials") + "/stacks/" + id + "/";
}

static std::string shipped_root()
{
    std::string d = shipped_stack_dir("x");
    return d.substr(0, d.size() - 2);
}

static bool has_stack(const std::string& dir)
{
    std::error_code ec;
    return fs::exists(dir + "stack.json", ec);
}

Origin stack_origin(const std::string& id)
{
    if (!safe_name(id))
        return Origin::None;
    if (has_stack(stack_dir(id)))
        return has_stack(shipped_stack_dir(id)) ? Origin::YoursOverShipped : Origin::Yours;
    return has_stack(shipped_stack_dir(id)) ? Origin::Shipped : Origin::None;
}

bool revert_to_shipped(const std::string& id, std::string* error)
{
    std::string scratch;
    std::string& err = error ? *error : scratch;
    if (stack_origin(id) != Origin::YoursOverShipped)
        return err = "stack " + id + " has no shipped one to go back to", false;
    std::error_code ec;
    fs::remove_all(stack_dir(id), ec);
    if (ec)
        return err = "cannot remove " + stack_dir(id) + ": " + ec.message(), false;
    return true;
}

static std::string stacks_root()
{
    std::string d = stack_dir("x");
    return d.substr(0, d.size() - 3);
}

bool save(const Stack& s, std::string* error)
{
    std::string scratch;
    std::string& err = error ? *error : scratch;
    if (!safe_name(s.model_key) || (!s.palette_key.empty() && !safe_name(s.palette_key)))
        return err = "bad model key", false;
    std::vector<Out> files;
    Json root = Json::object();
    root.set("format", Json::num(2));
    root.set("model_key", Json::str(s.model_key));
    root.set("model_legacy", Json::str(s.model_legacy));
    if (!s.palette_key.empty())
        root.set("palette_key", Json::str(s.palette_key));
    Json pages = Json::array();
    for (const Page& pg : s.pages) {
        if (!safe_name(pg.label))
            return err = "bad page label '" + pg.label + "'", false;
        Json p = Json::object();
        p.set("label", Json::str(pg.label));
        p.set("texture_key", Json::str(pg.texture_key));
        p.set("w", Json::num(pg.w));
        p.set("h", Json::num(pg.h));
        pages.items.push_back(p);
        for (int a = 0; a < ATTRS; a++) {
            if (!plane_ok(pg.base[a], pg.w, pg.h, 1))
                return err = "page " + pg.label + ": the game layer's " + ATTR_NAMES[a] + " map has the wrong size", false;
            files.push_back({ "base_" + pg.label + "_" + ATTR_NAMES[a] + ".png", encode_png(pg.base[a], 1) });
        }
        if (!plane_ok(pg.base_emissive_rgb, pg.w, pg.h, 3))
            return err = "page " + pg.label + ": the game layer's emissive colour map has the wrong size", false;
        files.push_back({ "base_" + pg.label + "_emissive_rgb.png", encode_png(pg.base_emissive_rgb, 3) });
    }
    root.set("pages", pages);
    Json layers = Json::array();
    for (size_t li = 0; li < s.layers.size(); li++) {
        const Layer& l = s.layers[li];
        Json j = Json::object();
        j.set("name", Json::str(l.name));
        j.set("id_colour", Json::str(hex_colour(l.id_colour)));
        j.set("visible", Json::boolean_(l.visible));
        j.set("opacity", Json::num(l.opacity));
        j.set("blend", Json::str(blend_name(l.blend)));
        j.set("mask_mode", Json::str(mask_mode_name(l.mask_mode)));
        if (l.mask_source.type == Json::Array) {
            if (l.mask_source.items.size() == 1)
                j.set("mask_source", l.mask_source.items.front());
            else if (!l.mask_source.items.empty())
                j.set("mask_sources", l.mask_source);
        } else if (l.mask_source.type != Json::Null) {
            j.set("mask_source", l.mask_source);
        }
        Json attrs = Json::object();
        for (int a = 0; a < ATTRS; a++) {
            Json st = Json::object();
            st.set("set", Json::boolean_(l.attr[a].set));
            st.set("flat", Json::num(l.attr[a].flat));
            if (l.attr[a].ranged) {
                Json range = Json::array();
                range.items.push_back(Json::num(l.attr[a].lo)), range.items.push_back(Json::num(l.attr[a].hi));
                st.set("range", range);
                st.set("dir", Json::num(l.attr[a].dir < 0 ? -1 : 1));
            }
            attrs.set(ATTR_NAMES[a], st);
        }
        j.set("attrs", attrs);
        if (l.vary > 0 || l.noise > 0) {
            j.set("vary", Json::num(l.vary));
            j.set("noise", Json::num(l.noise));
        }
        if (!l.detail.empty())
            j.set("detail", Json::str(l.detail)); /* the detail binding's name (material detail); an older reader ignores it */
        Json rgb = Json::array();
        for (float c : l.emissive_rgb)
            rgb.items.push_back(Json::num(c));
        j.set("emissive_rgb", rgb);
        layers.items.push_back(j);
        for (size_t p = 0; p < s.pages.size(); p++) {
            const Page& pg = s.pages[p];
            std::string stem = "L" + std::to_string(li) + "_" + pg.label + "_";
            if (p < l.mask.size() && l.mask[p].w) {
                if (!plane_ok(l.mask[p], pg.w, pg.h, 1))
                    return err = "layer '" + l.name + "': the mask has the wrong size for page " + pg.label, false;
                files.push_back({ stem + "mask.png", encode_png(l.mask[p], 1) });
            }
            for (int a = 0; a < ATTRS; a++) {
                const AttrState& st = l.attr[a];
                if (p < st.value.size() && st.value[p].w) {
                    if (!plane_ok(st.value[p], pg.w, pg.h, 1))
                        return err = "layer '" + l.name + "': a painted map has the wrong size for page " + pg.label, false;
                    files.push_back({ stem + ATTR_NAMES[a] + ".png", encode_png(st.value[p], 1) });
                }
                if (p < st.touched.size() && st.touched[p].w) {
                    if (!plane_ok(st.touched[p], pg.w, pg.h, 1))
                        return err = "layer '" + l.name + "': a painted map has the wrong size for page " + pg.label, false;
                    files.push_back({ stem + ATTR_NAMES[a] + "_touched.png", encode_png(st.touched[p], 1) });
                }
            }
        }
    }
    root.set("layers", layers);

    std::string dir = stack_dir(stack_id(s.model_key, s.palette_key));
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec)
        return err = "cannot create " + dir + ": " + ec.message(), false;
    /* Everything under .tmp names first; the renames come after the last write succeeded. */
    std::vector<std::string> temps;
    auto discard = [&]() {
        for (auto& t : temps)
            fs::remove(t, ec);
    };
    std::string json = prefab::json_write(root) + "\n";
    files.push_back({ "stack.json", json });
    std::set<std::string> kept;
    for (const Out& f : files) {
        std::string temp = dir + f.name + ".tmp";
        temps.push_back(temp);
        if (!write_file(temp, f.data)) {
            discard();
            return err = "cannot write " + temp, false;
        }
        kept.insert(f.name);
    }
    /* stack.json is last in `files`: it is renamed last. */
    for (size_t i = 0; i < files.size(); i++) {
        std::error_code rc;
        fs::rename(temps[i], dir + files[i].name, rc);
        if (rc) {
            discard();
            return err = "cannot replace " + dir + files[i].name + ": " + rc.message(), false;
        }
    }
    /* Images of layers or pages the stack no longer has. */
    for (auto& e : fs::directory_iterator(dir, ec)) {
        std::string name = e.path().filename().string();
        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".png") == 0 && !kept.count(name) &&
            (name[0] == 'L' || name.rfind("base_", 0) == 0))
            fs::remove(e.path(), ec);
    }
    return true;
}

bool load(const std::string& model_key, Stack* out, std::string* error)
{
    std::string scratch;
    std::string& err = error ? *error : scratch;
    if (!safe_name(model_key))
        return err = "bad model key", false;
    /* (the user's stack when there is one, else the shipped one) */
    std::string dir = has_stack(stack_dir(model_key)) ? stack_dir(model_key) : shipped_stack_dir(model_key), text;
    if (!read_file(dir + "stack.json", &text))
        return err = "no stack for model " + model_key + " (" + dir + "stack.json)", false;
    Json root;
    std::string perr;
    if (!prefab::json_parse(text.c_str(), root, &perr) || root.type != Json::Object)
        return err = dir + "stack.json: " + perr, false;
    auto str = [&](const Json& o, const char* k, std::string* v) {
        const Json* j = o.get(k);
        return j && j->type == Json::String ? (*v = j->string, true) : false;
    };
    auto num = [&](const Json& o, const char* k, double* v) {
        const Json* j = o.get(k);
        return j && j->type == Json::Number ? (*v = j->number, true) : false;
    };
    double format = 0;
    if (!num(root, "format", &format) || (format != 1 && format != 2))
        return err = dir + "stack.json: unknown format", false;
    Stack s;
    const Json* pages = root.get("pages");
    const Json* layers = root.get("layers");
    if (!str(root, "model_key", &s.model_key) || !str(root, "model_legacy", &s.model_legacy) || !pages ||
        pages->type != Json::Array || !layers || layers->type != Json::Array)
        return err = dir + "stack.json: missing fields", false;
    if (const Json* pk = root.get("palette_key"); pk && pk->type == Json::String && safe_name(pk->string))
        s.palette_key = pk->string;
    for (const Json& p : pages->items) {
        Page pg;
        double w = 0, h = 0;
        if (!str(p, "label", &pg.label) || !str(p, "texture_key", &pg.texture_key) || !num(p, "w", &w) || !num(p, "h", &h) ||
            !safe_name(pg.label) || w < 1 || h < 1 || w > 16384 || h > 16384)
            return err = dir + "stack.json: bad page", false;
        pg.w = (int)w, pg.h = (int)h;
        auto grey = [&](const std::string& name, Plane* pl, int channels) {
            std::string data, e;
            if (!read_file(dir + name, &data))
                return err = "missing " + dir + name, false;
            if (!decode_png(data, channels, pl, &e))
                return err = dir + name + ": " + e, false;
            if (!plane_ok(*pl, pg.w, pg.h, channels))
                return err = dir + name + ": wrong size", false;
            return true;
        };
        for (int a = 0; a < ATTRS; a++)
            if (!grey("base_" + pg.label + "_" + ATTR_NAMES[a] + ".png", &pg.base[a], 1))
                return false;
        if (!grey("base_" + pg.label + "_emissive_rgb.png", &pg.base_emissive_rgb, 3))
            return false;
        s.pages.push_back(pg);
    }
    for (size_t li = 0; li < layers->items.size(); li++) {
        const Json& j = layers->items[li];
        Layer l;
        std::string colour, blend, mode;
        double opacity = 1;
        const Json* vis = j.get("visible");
        const Json* attrs = j.get("attrs");
        const Json* rgb = j.get("emissive_rgb");
        if (!str(j, "name", &l.name) || !str(j, "id_colour", &colour) || !parse_colour(colour, &l.id_colour) || !vis ||
            vis->type != Json::Bool || !num(j, "opacity", &opacity) || !str(j, "blend", &blend) ||
            !blend_from_name(blend, &l.blend) || !str(j, "mask_mode", &mode) || !mask_mode_from_name(mode, &l.mask_mode) ||
            !attrs || attrs->type != Json::Object || !rgb || rgb->type != Json::Array || rgb->items.size() != 3)
            return err = dir + "stack.json: bad layer " + std::to_string(li), false;
        const Json* source = j.get("mask_source");
        const Json* sources = j.get("mask_sources");
        const auto valid_source = [&str](const Json& recipe) {
            std::string kind;
            const Json* params = recipe.get("params");
            const Json* adjust = recipe.get("adjust");
            const Json* blend = recipe.get("blend");
            const Json* weight = recipe.get("weight");
            Blend mode;
            return str(recipe, "kind", &kind) && !kind.empty() && params && params->type == Json::Object &&
                   adjust && adjust->type == Json::Object &&
                   (!blend || (blend->type == Json::String && blend_from_name(blend->string, &mode) && mode != Blend::normal)) &&
                   (!weight || (weight->type == Json::Number && weight->number >= 0 && weight->number <= 1));
        };
        if (sources) {
            if ((source && source->type != Json::Null) || sources->type != Json::Array || sources->items.empty() ||
                !std::all_of(sources->items.begin(), sources->items.end(), valid_source))
                return err = dir + "stack.json: bad mask sources on layer " + std::to_string(li), false;
            l.mask_source = sources->items.size() == 1 ? sources->items.front() : *sources;
        } else if (source && source->type != Json::Null) {
            if (!valid_source(*source))
                return err = dir + "stack.json: bad mask source on layer " + std::to_string(li), false;
            l.mask_source = *source;
        }
        l.visible = vis->boolean, l.opacity = (float)opacity;
        for (int c = 0; c < 3; c++)
            l.emissive_rgb[c] = (float)rgb->items[c].number;
        for (int a = 0; a < ATTRS; a++) {
            const Json* st = attrs->get(ATTR_NAMES[a]);
            const Json* set = st ? st->get("set") : nullptr;
            double flat = 0;
            if (!st || !set || set->type != Json::Bool || !num(*st, "flat", &flat))
                return err = dir + "stack.json: bad layer " + std::to_string(li) + " attribute " + ATTR_NAMES[a], false;
            l.attr[a].set = set->boolean, l.attr[a].flat = (float)flat;
            if (const Json* range = st->get("range"); range && range->type == Json::Array && range->items.size() == 2) {
                double dir = 1;
                l.attr[a].ranged = true;
                l.attr[a].lo = (float)range->items[0].number, l.attr[a].hi = (float)range->items[1].number;
                num(*st, "dir", &dir);
                l.attr[a].dir = dir < 0 ? -1.0f : 1.0f;
            }
        }
        double vary = 0, noise = 0;
        num(j, "vary", &vary), num(j, "noise", &noise);
        l.vary = (float)std::min(std::max(vary, 0.0), 1.0), l.noise = (float)std::min(std::max(noise, 0.0), 1.0);
        if (const Json* d = j.get("detail"); d && d->type == Json::String)
            l.detail = d->string;
        for (const Page& pg : s.pages) {
            std::string stem = dir + "L" + std::to_string(li) + "_" + pg.label + "_";
            auto plane = [&](const std::string& suffix, Plane* pl) {
                std::string data, e;
                if (!read_file(stem + suffix, &data))
                    return true; /* no file: no coverage / nothing painted */
                if (!decode_png(data, 1, pl, &e))
                    return err = stem + suffix + ": " + e, false;
                if (!plane_ok(*pl, pg.w, pg.h, 1))
                    return err = stem + suffix + ": wrong size", false;
                return true;
            };
            l.mask.emplace_back();
            if (!plane("mask.png", &l.mask.back()))
                return false;
            for (int a = 0; a < ATTRS; a++) {
                l.attr[a].value.emplace_back(), l.attr[a].touched.emplace_back();
                if (!plane(std::string(ATTR_NAMES[a]) + ".png", &l.attr[a].value.back()) ||
                    !plane(std::string(ATTR_NAMES[a]) + "_touched.png", &l.attr[a].touched.back()))
                    return false;
            }
        }
        s.layers.push_back(std::move(l));
    }
    *out = std::move(s);
    return true;
}

std::vector<std::string> list_stacks(bool with_shipped)
{
    std::set<std::string> found;
    std::error_code ec;
    for (const std::string& root : { stacks_root(), with_shipped ? shipped_root() : std::string() })
        if (!root.empty())
            for (auto& e : fs::directory_iterator(root, ec))
                if (e.is_directory(ec) && fs::exists(e.path() / "stack.json", ec))
                    found.insert(e.path().filename().string());
    std::vector<std::string> keys(found.begin(), found.end());
    return keys;
}

} // namespace mstack
