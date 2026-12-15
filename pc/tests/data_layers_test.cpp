// The data layer engine (data_layers.cpp): merge rules, the layer stack and the patcher registry, without the game.
// The content root and the user layer are temp folders; plugins come from data::set_test_plugins.
#include "content_root.h"
#include "data_layers.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using prefab::Json;

extern "C" unsigned char* pc_asset_load(const char*, unsigned* size)
{
    *size = 0;
    return nullptr;
}

static Json parse(const char* text)
{
    Json out;
    std::string error;
    if (!prefab::json_parse(text, out, &error, true)) {
        fprintf(stderr, "bad test json %s: %s\n", text, error.c_str());
        abort();
    }
    return out;
}

static std::string compact(const Json& v)
{
    std::string out = prefab::json_write(v), flat;
    for (char c : out)
        if (c != ' ' && c != '\n')
            flat += c;
    return flat;
}

static std::string merged(const char* doc, const char* patch)
{
    Json d = parse(doc);
    std::string error;
    if (!data::merge(d, parse(patch), &error))
        return "error: " + error;
    return compact(d);
}

static fs::path temp_root()
{
    static fs::path root;
    if (root.empty()) {
        root = fs::temp_directory_path() / ("data_layers_test-" + std::to_string(getpid()));
        fs::remove_all(root);
        fs::create_directories(root);
    }
    return root;
}

static void write(const fs::path& path, const std::string& text)
{
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

static void merge_objects_by_key()
{
    assert(merged(R"({"a":1,"b":{"c":2}})", R"({"b":{"d":3}})") == R"({"a":1,"b":{"c":2,"d":3}})");
}

static void merge_null_deletes()
{
    assert(merged(R"({"a":1,"b":2})", R"({"b":null})") == R"({"a":1})");
}

static void merge_records_by_id()
{
    assert(merged(R"([{"id":"x","v":1},{"id":"y","v":2}])", R"([{"id":"y","v":5}])") ==
        R"([{"id":"x","v":1},{"id":"y","v":5}])");
}

static void merge_record_insert_after()
{
    assert(merged(R"([{"id":"x","v":1},{"id":"y","v":2}])", R"([{"$after":"x","id":"z","v":9}])") ==
        R"([{"id":"x","v":1},{"id":"z","v":9},{"id":"y","v":2}])");
    assert(merged(R"([{"id":"x","v":1},{"id":"y","v":2}])", R"([{"$before":"x","id":"z","v":9}])") ==
        R"([{"id":"z","v":9},{"id":"x","v":1},{"id":"y","v":2}])");
    assert(merged(R"([{"id":"x"}])", R"([{"id":"w"}])") == R"([{"id":"x"},{"id":"w"}])");
    assert(merged(R"([{"id":"x"}])", R"([{"$after":"nobody","id":"w"}])").rfind("error: ", 0) == 0);
}

static void merge_record_remove()
{
    assert(merged(R"([{"id":"x","v":1},{"id":"y","v":2}])", R"([{"id":"x","$remove":true}])") ==
        R"([{"id":"y","v":2}])");
}

static void merge_values_append_remove()
{
    assert(merged("[1,2]", R"({"$append":[3]})") == "[1,2,3]");
    assert(merged("[1,2]", R"({"$remove":[1]})") == "[2]");
    assert(merged("[1,2]", "[7]") == "[7]");
    assert(merged(R"({"a":[1,2]})", R"({"a":{"$append":[3]}})") == R"({"a":[1,2,3]})");
    assert(merged(R"({"a":1})", R"({"b":{"$x":1,"c":2}})") == R"({"a":1,"b":{"c":2}})"); // $ keys never reach the result
}

static fs::path setup_tree(const char* name)
{
    const fs::path dir = temp_root() / name;
    setenv("ROOD_CONTENT", (dir / "content").string().c_str(), 1);
    setenv("ROOD_USER_DATA", (dir / "user").string().c_str(), 1);
    content::set_test_disc_id("SLUS_010.40-000000000000");
    data::set_test_plugins({{"a", dir / "a" / "data", true}, {"b", dir / "b" / "data", false}});
    data::set_editing_plugin("");
    return dir;
}

static void layer_order()
{
    const fs::path dir = setup_tree("order");
    const std::vector<data::Layer> layers = data::layers();
    std::vector<std::string> names;
    for (const auto& layer : layers)
        names.push_back(layer.name);
    assert((names == std::vector<std::string>{"base", "shipped", "plugin:a", "plugin:b", "user"}));
    assert(layers[0].dir == content::tree());
    assert(layers[2].dir == dir / "a" / "data" && layers[2].enabled);
    assert(layers[3].dir == dir / "b" / "data" && !layers[3].enabled);
    assert(layers[4].dir == dir / "user");

    write(content::tree() / "t/doc.json", R"({"base":1})");
    write(dir / "a/data/t/doc.json", R"({"a":1})");
    write(dir / "b/data/t/doc.json", R"({"b":1})");
    write(dir / "user/t/doc.json", R"({"user":1})");
    data::Effective play;
    std::string error;
    assert(data::effective("t/doc.json", data::Context::Play, &play, &error));
    assert(compact(play.doc) == R"({"base":1,"a":1,"user":1})");
    data::Effective preview;
    assert(data::effective("t/doc.json", data::Context::Preview, &preview, &error));
    assert(compact(preview.doc) == R"({"base":1,"a":1,"user":1})"); // b is not being edited
    data::set_editing_plugin("b");
    assert(data::effective("t/doc.json", data::Context::Preview, &preview, &error));
    assert(compact(preview.doc) == R"({"base":1,"a":1,"b":1,"user":1})");
    assert(data::effective("t/doc.json", data::Context::Play, &play, &error));
    assert(compact(play.doc) == R"({"base":1,"a":1,"user":1})"); // never in play
    data::set_editing_plugin("");

    data::Effective missing;
    error.clear();
    assert(!data::effective("t/none.json", data::Context::Play, &missing, &error));
    assert(!error.empty());
}

static bool mentions(const std::vector<std::string>& lines, const std::string& prefix)
{
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.rfind(prefix, 0) == 0; });
}

static void bad_layer_skipped()
{
    const fs::path dir = setup_tree("bad");
    write(content::tree() / "t/doc.json", R"({"base":1})");
    write(dir / "a/data/t/doc.json", R"({"a":)");
    write(dir / "user/t/doc.json", R"({"user":1})");
    data::Effective out;
    std::string error;
    assert(data::effective("t/doc.json", data::Context::Play, &out, &error));
    assert(compact(out.doc) == R"({"base":1,"user":1})");
    assert(mentions(out.skipped, "plugin:a: "));
    assert(mentions(out.applied, "user: "));
    assert(mentions(out.applied, "base: "));
}

static void patcher_takes_prefix()
{
    const fs::path dir = setup_tree("patcher");
    write(content::tree() / "events/e.json", R"({"base":1})");
    write(dir / "user/events/e.json", R"({"edit":7})");
    write(content::tree() / "other/e.json", R"({"base":1})");
    write(dir / "user/other/e.json", R"({"edit":7})");
    int calls = 0;
    data::register_patcher("events/", [&](Json& doc, const Json& file, data::Context, std::string*) {
        ++calls;
        assert(compact(file) == R"({"edit":7})");
        doc.set("patched", Json::boolean_(true));
        return true;
    });
    data::Effective out;
    std::string error;
    assert(data::effective("events/e.json", data::Context::Play, &out, &error));
    assert(calls == 1);
    assert(compact(out.doc) == R"({"base":1,"patched":true})"); // merge was not used
    assert(data::effective("other/e.json", data::Context::Play, &out, &error));
    assert(calls == 1);
    assert(compact(out.doc) == R"({"base":1,"edit":7})");

    data::register_patcher("events/", [](Json&, const Json&, data::Context, std::string* why) {
        *why = "refused";
        return false;
    });
    assert(data::effective("events/e.json", data::Context::Play, &out, &error));
    assert(compact(out.doc) == R"({"base":1})");
    assert(mentions(out.skipped, "user: "));
}

static void dynamic_after_owner()
{
    const fs::path dir = setup_tree("dynamic");
    write(content::tree() / "t/doc.json", R"({"v":0})");
    write(dir / "a/data/t/doc.json", R"({"v":1})");
    write(dir / "user/t/doc.json", R"({"u":1})");
    assert(data::add_dynamic("a", "t/doc.json", parse(R"({"v":2,"d":1})"), nullptr));
    data::Effective out;
    std::string error;
    assert(data::effective("t/doc.json", data::Context::Play, &out, &error));
    assert(compact(out.doc) == R"({"v":2,"d":1,"u":1})");
    assert(data::add_dynamic("b", "t/doc.json", parse(R"({"v":3})"), nullptr)); // a disabled plugin's patch does not apply
    assert(data::effective("t/doc.json", data::Context::Play, &out, &error));
    assert(compact(out.doc) == R"({"v":2,"d":1,"u":1})");
    data::drop_dynamic("a");
    data::drop_dynamic("b");
    assert(data::effective("t/doc.json", data::Context::Play, &out, &error));
    assert(compact(out.doc) == R"({"v":1,"u":1})");
}

static void duplicate_keys_refused()
{
    const fs::path dir = setup_tree("duplicates");
    write(content::tree() / "t/doc.json", R"({"v":0})");
    write(dir / "a/data/t/doc.json", R"({"v":1,"w":{"x":1,"x":2}})");
    write(dir / "user/t/doc.json", std::string("{\"u\":1}\0{\"z\":1}", 15));
    data::Effective out;
    std::string error;
    assert(data::effective("t/doc.json", data::Context::Play, &out, &error));
    assert(compact(out.doc) == R"({"v":0})");
    assert(out.skipped.size() == 2);
    assert(out.skipped[0].find("duplicate key x") != std::string::npos);
    assert(out.skipped[1].find("NUL") != std::string::npos);
    write(content::tree() / "t/doc.json", R"({"v":0,"v":1})");
    assert(!data::effective("t/doc.json", data::Context::Play, &out, &error));
    assert(error.find("duplicate key v") != std::string::npos);
}

static void paths_stay_inside()
{
    const fs::path dir = setup_tree("paths");
    write(content::tree() / "t/doc.json", R"({"v":0})");
    write(dir / "outside.json", R"({"secret":1})");
    data::Effective out;
    std::string error;
    assert(data::valid_path("t/doc.json", &error));
    for (const std::string& bad : {(dir / "outside.json").string(), std::string("../outside.json"),
             std::string("t/../../outside.json"), std::string("C:x.json"), std::string("t\\doc.json"),
             std::string(""), std::string("t//doc.json"), std::string("./t/doc.json")}) {
        error.clear();
        assert(!data::valid_path(bad, &error) && !error.empty());
        error.clear();
        assert(!data::effective(bad, data::Context::Play, &out, &error));
        assert(error.find("path") != std::string::npos);
        prefab::Json doc;
        error.clear();
        assert(!data::base(bad, &doc, &error));
        assert(error.find("path") != std::string::npos);
        assert(!data::add_dynamic("a", bad, prefab::Json::object(), nullptr));
    }
    /* list_base: a prefix is a relative folder or file-name start; "" lists everything. */
    assert(data::list_base("") == std::vector<std::string>{"t/doc.json"});
    assert(data::list_base("t/") == std::vector<std::string>{"t/doc.json"});
    assert(data::list_base("../").empty());
    assert(data::list_base("/").empty());
    assert(data::list_base("C:").empty());
    /* the tree's own files and files being written are not documents; a name that only mentions .tmp is */
    write(content::tree() / "manifest.json", "{}");
    write(content::tree() / ".lock", "");
    write(content::tree() / "t/doc.json.1234.tmp", "{}");
    write(content::tree() / "t/a.tmp-notes.json", "{}");
    assert((data::list_base("") == std::vector<std::string>{"t/a.tmp-notes.json", "t/doc.json"}));
}

static void validator_skips_layer()
{
    const fs::path dir = setup_tree("validate");
    write(content::tree() / "t/doc.json", R"({"v":0})");
    write(dir / "a/data/t/doc.json", R"({"v":9})");
    write(dir / "user/t/doc.json", R"({"u":1})");
    const data::Validator small = [](const Json& doc, std::string* why) {
        const Json* v = doc.get("v");
        if (!v || v->number > 5) {
            *why = v ? "v: too big" : "v: required";
            return false;
        }
        return true;
    };
    data::Effective out;
    std::string error;
    assert(data::effective("t/doc.json", data::Context::Play, &out, &error, small));
    assert(compact(out.doc) == R"({"v":0,"u":1})");
    assert(mentions(out.skipped, "plugin:a: ") && out.skipped[0].find("v: too big") != std::string::npos);
    assert(data::add_dynamic("a", "t/doc.json", parse(R"({"v":null})"), nullptr)); // a removed required field
    assert(data::effective("t/doc.json", data::Context::Play, &out, &error, small));
    assert(compact(out.doc) == R"({"v":0,"u":1})");
    assert(mentions(out.skipped, "dynamic:a: "));
    data::drop_dynamic("a");
    write(content::tree() / "t/doc.json", R"({"v":7})");
    error.clear();
    assert(!data::effective("t/doc.json", data::Context::Play, &out, &error, small));
    assert(error.find("v: too big") != std::string::npos);
}

int main()
{
    merge_objects_by_key();
    merge_null_deletes();
    merge_records_by_id();
    merge_record_insert_after();
    merge_record_remove();
    merge_values_append_remove();
    layer_order();
    bad_layer_skipped();
    patcher_takes_prefix();
    dynamic_after_owner();
    duplicate_keys_refused();
    paths_stay_inside();
    validator_skips_layer();
    fs::remove_all(temp_root());
    printf("data_layers_test: ok\n");
    return 0;
}
