/* The data layer engine: one JSON document seen through every layer that patches it, lowest first:
 *   base           the content tree (content_root.h), generated from the player's disc;
 *   shipped        pc/assets/data, defaults that ship with the port;
 *   plugin:<id>    each plugin's data/ folder, in plugin load order (disabled ones listed, not applied);
 *   user           $ROOD_USER_DATA, else pc/user/data (what editors save).
 * A layer patches the document at the same relative path ("catalogs/items.json"). Files under a registered prefix go
 * to that kind's patcher; every other file merges (merge() below). Refusal, not fallback: a layer file that does not
 * parse or apply is skipped and named; the rest still apply. */
#ifndef ROOD_DATA_LAYERS_H
#define ROOD_DATA_LAYERS_H

#include "light_prefabs.h"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace data {

/* Play: what the game runs. Preview: an editor's view, where the plugin being edited applies even when disabled. */
enum class Context { Play, Preview };

struct Layer {
    std::string name; /* "base", "shipped", "plugin:<id>", "user" */
    std::filesystem::path dir;
    bool enabled;
};

/* A document path every call takes: relative, '/'-separated parts of letters, digits, _ - and . (no root, no drive,
 * no backslash, no "." or ".." part, no empty part, no Windows device name), at most 200 characters. Paths come from
 * plugins and RPC: nothing outside the layer folders is ever read. */
bool valid_path(const std::string& path, std::string* why);

/* Lowest first; plugins in load order, disabled ones included with enabled = false. */
std::vector<Layer> layers();

/* In Context::Preview this plugin's layer applies even when disabled; "" clears it. */
void set_editing_plugin(const std::string& id);
std::string editing_plugin();

/* The generic merge:
 * - objects merge recursively by key; null removes a key;
 * - an array whose elements are all objects with an "id" merges as records: a record with a known id merges into it,
 *   "$remove": true deletes it, "$before" / "$after": <id> place a new (or move an existing) record, and a new record
 *   without a placement appends;
 * - {"$append": [...]} / {"$remove": [...]} add to / remove equal values from a value array;
 * - any other array, and any scalar, replaces whole.
 * Keys starting with '$' never reach the result. On false, `doc` may be partly changed: merge a copy. */
bool merge(prefab::Json& doc, const prefab::Json& patch, std::string* error);

/* A kind's own patch vocabulary. Returns false to skip that layer file, with *error logged. */
using Patcher = std::function<bool(prefab::Json& doc, const prefab::Json& layer_file, Context ctx, std::string* error)>;
/* Every layer file whose path starts with `prefix` ("events/") goes to `p` instead of merge(); the longest prefix wins.
 * Registering a prefix again replaces its patcher. */
void register_patcher(const std::string& prefix, Patcher p);

struct Effective {
    prefab::Json doc;
    std::vector<std::string> applied; /* "<layer>: <file>" */
    std::vector<std::string> skipped; /* "<layer>: <reason>" */
};

/* A kind's rules for a whole document (a catalog's fields and ranges): false with why. */
using Validator = std::function<bool(const prefab::Json& doc, std::string* error)>;

/* Reads base/<path>, applies each later layer's file at the same path (and each plugin's dynamic patches right after
 * its file layer), and fills `out`. With `validate`, the base must pass it and each layer is kept only when the
 * document still passes after it (else that layer is skipped, with the validator's reason): a bad patch never stops
 * the game, only a bad base does. False when the base is missing, does not parse or fails `validate` (`*error` says
 * which). */
bool effective(const std::string& path, Context ctx, Effective* out, std::string* error,
    const Validator& validate = Validator());

/* The base document alone. */
bool base(const std::string& path, prefab::Json* out, std::string* error);

/* What each layer did to `path` in `ctx`, lowest first, each plugin's dynamic patches ("dynamic:<id>") right after it:
 * state "applied" (reason: the file), "skipped" (reason: why) or "absent" (reason: "", or "disabled"). */
struct LayerState {
    std::string layer, dir, state, reason;
};
std::vector<LayerState> layer_states(const std::string& path, Context ctx);

/* The base documents' paths (relative, '/' separated, sorted) that start with `prefix`. */
std::vector<std::string> list_base(const std::string& prefix);

/* Patches registered from code (Lua's rood.data.patch; owner = plugin id). They apply right after the owner's file
 * layer, and only when that layer applies; an owner with no plugin layer applies after the user layer. */
/* False (and why) for a path valid_path refuses. */
bool add_dynamic(const std::string& owner, const std::string& path, const prefab::Json& patch, std::string* error);
void drop_dynamic(const std::string& owner);

/* Tests: the plugins (id, data folder, enabled) instead of pc_lua_data_dirs. */
struct PluginData {
    std::string id;
    std::filesystem::path dir;
    bool enabled;
};
void set_test_plugins(const std::vector<PluginData>& plugins);

} // namespace data

/* The plugin system's data folders (lua_plugins.cpp): every plugin in load order, with its data/ folder (which may not
 * exist: then it adds no files) and whether the plugin is enabled. Absent in builds without the plugin system. */
extern "C" void pc_lua_data_dirs(void (*fn)(const char* id, const char* dir, int enabled, void* ud), void* ud);

/* RPC data (dev_rpc.c; pc/docs/Extensions.md "Data layers"): 0 with the JSON reply in `out`, else nonzero with why. */
extern "C" int pc_data_rpc(const char* params, char* out, int size);

#endif
