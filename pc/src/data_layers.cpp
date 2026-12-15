#include "data_layers.h"
#include "content_root.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>

extern "C" void pc_lua_data_dirs(void (*fn)(const char* id, const char* dir, int enabled, void* ud), void* ud)
    __attribute__((weak));

namespace fs = std::filesystem;
using prefab::Json;

namespace data {
namespace {

struct Dynamic {
    std::string owner, path;
    Json patch;
};

struct State {
    std::mutex lock;
    std::string editing;
    std::map<std::string, Patcher> patchers;
    std::vector<Dynamic> dynamic;
    std::optional<std::vector<PluginData>> test_plugins;
    std::set<std::string> logged;
};

State& state()
{
    static State s;
    return s;
}

bool directive(const std::string& key) { return !key.empty() && key[0] == '$'; }

/* A copy without '$' keys, at any depth. */
Json strip(const Json& value)
{
    Json out = value;
    if (out.type == Json::Object) {
        out.members.clear();
        for (const auto& [key, member] : value.members)
            if (!directive(key))
                out.members.emplace_back(key, strip(member));
    } else if (out.type == Json::Array) {
        for (auto& item : out.items)
            item = strip(item);
    }
    return out;
}

const Json* record_id(const Json& value)
{
    if (value.type != Json::Object)
        return nullptr;
    const Json* id = value.get("id");
    return id && (id->type == Json::String || id->type == Json::Number) ? id : nullptr;
}

bool all_records(const Json& array)
{
    return std::all_of(array.items.begin(), array.items.end(), [](const Json& v) { return record_id(v) != nullptr; });
}

bool same(const Json& a, const Json& b) { return prefab::json_write(a) == prefab::json_write(b); }

std::string label(const Json& id) { return id.type == Json::String ? id.string : prefab::json_write(id); }

long find_record(const Json& array, const Json& id)
{
    for (size_t i = 0; i < array.items.size(); ++i)
        if (same(*record_id(array.items[i]), id))
            return static_cast<long>(i);
    return -1;
}

bool merge_records(Json& doc, const Json& patch, std::string* error)
{
    for (const Json& record : patch.items) {
        const Json id = *record_id(record);
        long at = find_record(doc, id);
        const Json* remove = record.get("$remove");
        if (remove && remove->type == Json::Bool && remove->boolean) {
            if (at >= 0)
                doc.items.erase(doc.items.begin() + at);
            continue;
        }
        Json value;
        if (at >= 0) {
            value = doc.items[at];
            if (!merge(value, record, error))
                return false;
        } else {
            value = strip(record);
        }
        const Json* before = record.get("$before");
        const Json* after = record.get("$after");
        if (!before && !after) {
            if (at >= 0)
                doc.items[at] = std::move(value);
            else
                doc.items.push_back(std::move(value));
            continue;
        }
        if (at >= 0)
            doc.items.erase(doc.items.begin() + at);
        const Json& anchor = before ? *before : *after;
        const long where = find_record(doc, anchor);
        if (where < 0) {
            if (error)
                *error = "record " + label(id) + ": no record " + label(anchor) + " to place it " +
                    (before ? "before" : "after");
            return false;
        }
        doc.items.insert(doc.items.begin() + where + (before ? 0 : 1), std::move(value));
    }
    return true;
}

bool value_ops(const Json& patch)
{
    if (patch.type != Json::Object || patch.members.empty())
        return false;
    return std::all_of(patch.members.begin(), patch.members.end(),
        [](const auto& m) { return m.first == "$append" || m.first == "$remove"; });
}

bool merge_values(Json& doc, const Json& patch, std::string* error)
{
    if (doc.type != Json::Array) {
        if (error)
            *error = "$append / $remove apply to an array";
        return false;
    }
    const Json* remove = patch.get("$remove");
    const Json* append = patch.get("$append");
    if ((remove && remove->type != Json::Array) || (append && append->type != Json::Array)) {
        if (error)
            *error = "$append / $remove take an array";
        return false;
    }
    if (remove)
        for (const Json& gone : remove->items)
            doc.items.erase(std::remove_if(doc.items.begin(), doc.items.end(), [&](const Json& v) { return same(v, gone); }),
                doc.items.end());
    if (append)
        for (const Json& more : append->items)
            doc.items.push_back(strip(more));
    return true;
}

/* A file whose object repeats a key is refused: which one wins would be the parser's choice. */
bool unique_keys(const Json& v, std::string* why)
{
    if (v.type == Json::Object) {
        std::set<std::string> seen;
        for (const auto& [key, member] : v.members) {
            if (!seen.insert(key).second) {
                *why = "duplicate key " + key;
                return false;
            }
            if (!unique_keys(member, why))
                return false;
        }
    } else if (v.type == Json::Array) {
        for (const Json& item : v.items)
            if (!unique_keys(item, why))
                return false;
    }
    return true;
}

bool read_json(const fs::path& path, Json* out, std::string* error)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        *error = content::utf8(path) + ": cannot read";
        return false;
    }
    std::stringstream text;
    text << file.rdbuf();
    const std::string bytes = text.str();
    if (bytes.find('\0') != std::string::npos) {
        *error = content::utf8(path) + ": unexpected NUL";
        return false;
    }
    std::string why;
    if (!prefab::json_parse(bytes.c_str(), *out, &why, true)) {
        *error = content::utf8(path) + ": " + why;
        return false;
    }
    if (!unique_keys(*out, &why)) {
        *error = content::utf8(path) + ": " + why;
        return false;
    }
    return true;
}

fs::path user_dir()
{
    const fs::path dir = content::env_path("ROOD_USER_DATA");
    return dir.empty() ? fs::path("pc/user/data") : dir;
}

std::vector<PluginData> plugins()
{
    State& s = state();
    {
        std::lock_guard<std::mutex> hold(s.lock);
        if (s.test_plugins)
            return *s.test_plugins;
    }
    std::vector<PluginData> out;
    if (pc_lua_data_dirs)
        pc_lua_data_dirs([](const char* id, const char* dir, int enabled, void* ud) {
            static_cast<std::vector<PluginData>*>(ud)->push_back({id, dir, enabled != 0});
        }, &out);
    return out;
}

/* A file being written atomically: "<name>.<pid>.tmp" (content_root.cpp, status_catalog.cpp). */
bool writing(const std::string& name)
{
    constexpr char suffix[] = ".tmp";
    if (name.size() < 6 || name.compare(name.size() - 4, 4, suffix) != 0)
        return false;
    size_t i = name.size() - 4;
    const size_t digits_end = i;
    while (i > 0 && std::isdigit(static_cast<unsigned char>(name[i - 1])))
        --i;
    return i < digits_end && i > 0 && name[i - 1] == '.';
}

/* The patcher for `path`, by the longest registered prefix. */
Patcher patcher_for(const std::string& path)
{
    State& s = state();
    std::lock_guard<std::mutex> hold(s.lock);
    const Patcher* best = nullptr;
    size_t best_size = 0;
    for (const auto& [prefix, p] : s.patchers)
        if (path.compare(0, prefix.size(), prefix) == 0 && prefix.size() >= best_size)
            best = &p, best_size = prefix.size();
    return best ? *best : Patcher();
}

/* One layer's patch onto `doc`, all or nothing; the result must pass `validate` when there is one. */
bool apply(Json& doc, const Json& patch, const Patcher& patcher, Context ctx, const Validator& validate,
    std::string* error)
{
    Json copy = doc;
    const bool ok = (patcher ? patcher(copy, patch, ctx, error) : merge(copy, patch, error)) &&
        (!validate || validate(copy, error));
    if (ok)
        doc = std::move(copy);
    return ok;
}

} // namespace

bool valid_path(const std::string& path, std::string* why)
{
    auto refuse = [&](const std::string& reason) {
        if (why)
            *why = "path '" + path + "': " + reason;
        return false;
    };
    if (path.empty() || path.size() > 200)
        return refuse("empty or longer than 200 characters");
    if (path[0] == '/')
        return refuse("an absolute path");
    size_t start = 0;
    while (start <= path.size()) {
        size_t end = path.find('/', start);
        if (end == std::string::npos)
            end = path.size();
        const std::string part = path.substr(start, end - start);
        if (part.empty())
            return refuse("an empty part");
        if (part == "." || part == "..")
            return refuse("'.' and '..' are not allowed");
        for (char c : part)
            if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.'))
                return refuse("only letters, digits, _ - . and / are allowed");
        if (part.back() == '.')
            return refuse("a name ending with '.'");
        std::string stem = part.substr(0, part.find('.'));
        for (char& c : stem)
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        const bool device = stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
            (stem.size() == 4 && (stem.compare(0, 3, "COM") == 0 || stem.compare(0, 3, "LPT") == 0) &&
                std::isdigit(static_cast<unsigned char>(stem[3])));
        if (device)
            return refuse("a Windows device name");
        start = end + 1;
    }
    return true;
}

std::vector<Layer> layers()
{
    std::vector<Layer> out;
    out.push_back({"base", content::tree(), true});
    out.push_back({"shipped", fs::path("pc/assets/data"), true});
    for (const PluginData& p : plugins())
        out.push_back({"plugin:" + p.id, p.dir, p.enabled});
    out.push_back({"user", user_dir(), true});
    return out;
}

void set_editing_plugin(const std::string& id)
{
    std::lock_guard<std::mutex> hold(state().lock);
    state().editing = id;
}

std::string editing_plugin()
{
    std::lock_guard<std::mutex> hold(state().lock);
    return state().editing;
}

bool merge(Json& doc, const Json& patch, std::string* error)
{
    if (patch.type == Json::Object && value_ops(patch))
        return merge_values(doc, patch, error);
    if (patch.type == Json::Object && doc.type == Json::Object) {
        for (const auto& [key, value] : patch.members) {
            if (directive(key))
                continue;
            if (value.type == Json::Null) {
                doc.remove(key.c_str());
                continue;
            }
            Json* have = doc.get(key.c_str());
            if (!have) {
                if (value_ops(value)) {
                    Json fresh = Json::array();
                    if (!merge_values(fresh, value, error))
                        return false;
                    doc.set(key.c_str(), fresh);
                } else {
                    doc.set(key.c_str(), strip(value));
                }
            } else if (!merge(*have, value, error)) {
                if (error)
                    *error = key + ": " + *error;
                return false;
            }
        }
        return true;
    }
    if (patch.type == Json::Array && doc.type == Json::Array && !patch.items.empty() && all_records(patch) &&
        all_records(doc))
        return merge_records(doc, patch, error);
    doc = strip(patch);
    return true;
}

void register_patcher(const std::string& prefix, Patcher p)
{
    std::lock_guard<std::mutex> hold(state().lock);
    state().patchers[prefix] = std::move(p);
}

bool effective(const std::string& path, Context ctx, Effective* out, std::string* error, const Validator& validate)
{
    *out = Effective();
    std::string why;
    if (!valid_path(path, &why)) {
        if (error)
            *error = why;
        return false;
    }
    const std::vector<Layer> stack = layers();
    if (!read_json(stack.front().dir / path, &out->doc, &why)) {
        if (error)
            *error = why;
        return false;
    }
    if (validate && !validate(out->doc, &why)) {
        if (error)
            *error = content::utf8(stack.front().dir / path) + ": " + why;
        return false;
    }
    out->applied.push_back("base: " + content::utf8(stack.front().dir / path));

    const Patcher patcher = patcher_for(path);
    const std::string editing = editing_plugin();
    std::vector<Dynamic> dynamic;
    {
        std::lock_guard<std::mutex> hold(state().lock);
        for (const Dynamic& d : state().dynamic)
            if (d.path == path)
                dynamic.push_back(d);
    }
    std::set<std::string> owners_seen;
    auto apply_dynamic = [&](const std::string& owner) {
        for (const Dynamic& d : dynamic) {
            if (d.owner != owner)
                continue;
            std::string reason;
            const std::string name = "dynamic:" + owner;
            if (apply(out->doc, d.patch, patcher, ctx, validate, &reason))
                out->applied.push_back(name + ": rood.data.patch");
            else
                out->skipped.push_back(name + ": " + reason);
        }
    };
    for (size_t i = 1; i < stack.size(); ++i) {
        const Layer& layer = stack[i];
        const bool plugin = layer.name.rfind("plugin:", 0) == 0;
        const std::string id = plugin ? layer.name.substr(7) : std::string();
        if (plugin) {
            owners_seen.insert(id);
            const bool active = layer.enabled || (ctx == Context::Preview && id == editing);
            if (!active)
                continue;
        }
        const fs::path file = layer.dir / path;
        std::error_code ec;
        if (fs::is_regular_file(file, ec)) {
            Json patch;
            std::string reason;
            if (!read_json(file, &patch, &reason))
                out->skipped.push_back(layer.name + ": " + reason);
            else if (apply(out->doc, patch, patcher, ctx, validate, &reason))
                out->applied.push_back(layer.name + ": " + content::utf8(file));
            else
                out->skipped.push_back(layer.name + ": " + content::utf8(file) + ": " + reason);
        }
        if (plugin)
            apply_dynamic(id);
    }
    std::set<std::string> rest;
    for (const Dynamic& d : dynamic)
        if (!owners_seen.count(d.owner))
            rest.insert(d.owner);
    for (const std::string& owner : rest)
        apply_dynamic(owner);

    for (const std::string& line : out->skipped) {
        std::lock_guard<std::mutex> hold(state().lock);
        if (state().logged.insert(path + "\n" + line).second)
            fprintf(stderr, "rood: data: %s: skipped %s\n", path.c_str(), line.c_str());
    }
    return true;
}

bool base(const std::string& path, Json* out, std::string* error)
{
    std::string why;
    if (!valid_path(path, &why)) {
        if (error)
            *error = why;
        return false;
    }
    if (read_json(content::tree() / path, out, &why))
        return true;
    if (error)
        *error = why;
    return false;
}

std::vector<LayerState> layer_states(const std::string& path, Context ctx)
{
    Effective eff;
    std::string error;
    const bool ok = effective(path, ctx, &eff, &error);
    /* "<layer>: <text>" lines by layer (a dynamic owner may have several: a skip wins). */
    std::map<std::string, std::pair<std::string, std::string>> outcome;
    std::vector<std::string> dynamic_order;
    auto note = [&](const std::vector<std::string>& lines, const char* state) {
        for (const std::string& line : lines) {
            const size_t split = line.find(": ");
            const std::string layer = line.substr(0, split);
            const std::string text = split == std::string::npos ? std::string() : line.substr(split + 2);
            if (layer.rfind("dynamic:", 0) == 0 &&
                std::find(dynamic_order.begin(), dynamic_order.end(), layer) == dynamic_order.end())
                dynamic_order.push_back(layer);
            auto it = outcome.find(layer);
            if (it == outcome.end() || std::string(state) == "skipped")
                outcome[layer] = {state, text};
        }
    };
    note(eff.applied, "applied");
    note(eff.skipped, "skipped");

    std::vector<LayerState> out;
    const std::string editing = editing_plugin();
    std::set<std::string> listed;
    auto add = [&](const std::string& name, const std::string& dir, const std::string& absent_reason) {
        auto it = outcome.find(name);
        if (it != outcome.end())
            out.push_back({name, dir, it->second.first, it->second.second});
        else
            out.push_back({name, dir, "absent", absent_reason});
        listed.insert(name);
    };
    for (const Layer& layer : layers()) {
        const bool plugin = layer.name.rfind("plugin:", 0) == 0;
        const std::string id = plugin ? layer.name.substr(7) : std::string();
        const bool active = !plugin || layer.enabled || (ctx == Context::Preview && id == editing);
        if (layer.name == "base" && !ok)
            out.push_back({layer.name, content::utf8(layer.dir), "absent", error});
        else
            add(layer.name, content::utf8(layer.dir), active ? "" : "disabled");
        if (plugin && outcome.count("dynamic:" + id))
            add("dynamic:" + id, "", "");
    }
    for (const std::string& name : dynamic_order)
        if (!listed.count(name))
            add(name, "", "");
    return out;
}

std::vector<std::string> list_base(const std::string& prefix)
{
    std::vector<std::string> out;
    /* A prefix is a folder ("events/") or the start of a path ("events/evt-00"): without its last part's tail it
     * must be a valid path, or empty. */
    const size_t slash = prefix.rfind('/');
    if (slash != std::string::npos && !valid_path(prefix.substr(0, slash), nullptr))
        return out;
    const std::string tail = slash == std::string::npos ? prefix : prefix.substr(slash + 1);
    if (!tail.empty() && !valid_path(tail + "x", nullptr))
        return out;
    const fs::path tree = content::tree();
    const fs::path start = slash == std::string::npos ? tree : tree / prefix.substr(0, slash);
    std::error_code ec;
    if (!fs::is_directory(start, ec))
        return out;
    for (fs::recursive_directory_iterator it(start, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec))
            continue;
        const std::string rel = it->path().lexically_relative(tree).generic_string();
        if (rel.compare(0, prefix.size(), prefix) != 0 || rel == ".lock" || rel == "manifest.json" ||
            writing(rel) || !valid_path(rel, nullptr))
            continue;
        out.push_back(rel);
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool add_dynamic(const std::string& owner, const std::string& path, const Json& patch, std::string* error)
{
    if (!valid_path(path, error))
        return false;
    std::lock_guard<std::mutex> hold(state().lock);
    state().dynamic.push_back({owner, path, patch});
    return true;
}

void drop_dynamic(const std::string& owner)
{
    std::lock_guard<std::mutex> hold(state().lock);
    auto& list = state().dynamic;
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Dynamic& d) { return d.owner == owner; }), list.end());
}

void set_test_plugins(const std::vector<PluginData>& plugins)
{
    std::lock_guard<std::mutex> hold(state().lock);
    state().test_plugins = plugins;
}

} // namespace data

/* One line (an RPC reply is one line). */
static std::string json_line(const Json& v)
{
    switch (v.type) {
    case Json::Object: {
        std::string out = "{";
        for (const auto& [key, member] : v.members)
            out += (out.size() > 1 ? "," : "") + prefab::json_quote(key) + ":" + json_line(member);
        return out + "}";
    }
    case Json::Array: {
        std::string out = "[";
        for (const Json& item : v.items)
            out += (out.size() > 1 ? "," : "") + json_line(item);
        return out + "]";
    }
    default:
        return prefab::json_write(v); /* scalars are one line */
    }
}

/* RPC data (dev_rpc.c): {action: "get" | "base" | "layers" | "list", path, context: "play" | "preview"}.
 *   get     {path, doc, applied, skipped}: the effective document
 *   base    {path, doc}
 *   layers  {path, layers: [{layer, dir, state, reason}]}
 *   list    {prefix, paths}: the base documents under a prefix
 * 0 with the reply in `out`; else nonzero with the reason. */
extern "C" int pc_data_rpc(const char* params_text, char* out, int size)
{
    auto finish = [&](int code, const std::string& text) {
        if (static_cast<int>(text.size()) >= size) {
            std::snprintf(out, static_cast<size_t>(size), "data: the reply is larger than %d bytes", size);
            return -1;
        }
        std::snprintf(out, static_cast<size_t>(size), "%s", text.c_str());
        return code;
    };
    Json params;
    std::string error;
    if (!prefab::json_parse(params_text && *params_text ? params_text : "{}", params, &error) ||
        params.type != Json::Object)
        return finish(-1, "data: params: " + (error.empty() ? std::string("expected an object") : error));
    auto text = [&](const char* key) {
        const Json* v = params.get(key);
        return v && v->type == Json::String ? v->string : std::string();
    };
    const std::string action = text("action");
    const std::string path = text("path");
    const std::string context = text("context");
    if (!context.empty() && context != "play" && context != "preview")
        return finish(-1, "data: context is play or preview, not " + context);
    const data::Context ctx = context == "preview" ? data::Context::Preview : data::Context::Play;
    auto strings = [](const std::vector<std::string>& list) {
        Json array = Json::array();
        for (const std::string& s : list)
            array.items.push_back(Json::str(s));
        return array;
    };
    Json reply = Json::object();
    if (action == "list") {
        const size_t slash = path.rfind('/');
        if (!path.empty() && !data::valid_path(slash == std::string::npos ? path + "x" : path.substr(0, slash), &error))
            return finish(-1, "data: list: " + error);
        reply.set("prefix", Json::str(path));
        reply.set("paths", strings(data::list_base(path)));
        return finish(0, json_line(reply));
    }
    if (action != "get" && action != "base" && action != "layers")
        return finish(-1, "data: action is get, base, layers or list, not '" + action + "'");
    if (!data::valid_path(path, &error))
        return finish(-1, "data: " + action + ": " + error);
    reply.set("path", Json::str(path));
    if (action == "get") {
        data::Effective eff;
        if (!data::effective(path, ctx, &eff, &error))
            return finish(-1, "data: " + error);
        reply.set("doc", eff.doc);
        reply.set("applied", strings(eff.applied));
        reply.set("skipped", strings(eff.skipped));
    } else if (action == "base") {
        Json doc;
        if (!data::base(path, &doc, &error))
            return finish(-1, "data: " + error);
        reply.set("doc", doc);
    } else {
        Json list = Json::array();
        for (const data::LayerState& state : data::layer_states(path, ctx)) {
            Json entry = Json::object();
            entry.set("layer", Json::str(state.layer));
            entry.set("dir", Json::str(state.dir));
            entry.set("state", Json::str(state.state));
            entry.set("reason", Json::str(state.reason));
            list.items.push_back(entry);
        }
        reply.set("layers", list);
    }
    return finish(0, json_line(reply));
}
