// The name resolver (data_names.cpp): vs/<kind>.<name> from the committed tables, plugin namespaces, numeric
// fallbacks and refusals, without the game. Plugins come from data::set_test_plugins.
//
//     data_names_test <pc/assets/names/vs>
#include "data_layers.h"
#include "data_names.h"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

extern "C" unsigned char* pc_asset_load(const char*, unsigned* size)
{
    *size = 0;
    return nullptr;
}

static int failures = 0;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);                                  \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static fs::path temp_root()
{
    static fs::path root;
    if (root.empty()) {
        root = fs::temp_directory_path() / ("data_names_test-" + std::to_string(getpid()));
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

static std::string vs_dir;

static names::Resolver loaded()
{
    names::Resolver r;
    r.set_vs_dir(vs_dir);
    std::string error;
    if (!r.load(&error))
        fprintf(stderr, "load: %s\n", error.c_str());
    return r;
}

static long long number(const names::Resolver& r, const char* kind, const std::string& name, const char* writer = "",
                        std::string* error = nullptr)
{
    long long v = -1;
    std::string e;
    if (!r.to_number(kind, name, writer, &v, &e)) {
        if (error)
            *error = e;
        return -1;
    }
    return v;
}

static void seed_name()
{
    names::Resolver r = loaded();
    CHECK(number(r, "flag", "vs/flag.story-step") == 130);
    CHECK(r.to_name("flag", 130) == "vs/flag.story-step");
}

static void fallbacks_roundtrip()
{
    names::Resolver r = loaded();
    int bad = 0;
    auto check = [&](const char* kind, long long v) {
        std::string name = r.to_name(kind, v);
        if (number(r, kind, name) != v && bad++ < 8)
            fprintf(stderr, "fallbacks_roundtrip: %s %lld -> %s\n", kind, v, name.c_str());
    };
    for (long long v = 0; v < 1024; v++)
        check("flag", v);
    for (long long v = 0; v < 512; v++)
        check("item", v);
    for (long long v = 0; v <= 0xFFFF; v++)
        check("actor", v);
    for (long long v = 0; v < 256; v++)
        check("zone", v);
    for (long long zone = 0; zone < 256; zone++)
        for (long long room = 0; room < 256; room++)
            check("room", (zone << 8) | room);
    CHECK(bad == 0);
    CHECK(r.to_name("actor", 0x0083) == "vs/actor.model-0x83");
    CHECK(r.to_name("actor", 0x1002) == "vs/actor.slot-2");
    CHECK(r.to_name("actor", 0x2003) == "vs/actor.0x2003");
    CHECK(r.to_name("room", (9 << 8) | 5) == "vs/room.9-5");
    CHECK(r.to_name("flag", 0x83) == "vs/flag.0x83");
    CHECK(number(r, "item", "vs/item.26") == 26 && number(r, "item", "item.0x1a") == 26);
    CHECK(number(r, "flag", "flag.0x82") == 130);
}

static void short_name_order()
{
    write(temp_root() / "a.b/data/names/flag.json",
          R"({"schema": "rood.names", "schema_version": 1, "kind": "flag", "names": {"story-step": 131, "lantern-lit": 900}})");
    data::set_test_plugins({ { "a.b", temp_root() / "a.b/data", true } });
    names::Resolver r = loaded();
    CHECK(number(r, "flag", "flag.story-step", "a.b") == 131);
    CHECK(number(r, "flag", "flag.story-step", "c.d") == 130);
    CHECK(number(r, "flag", "a.b/flag.lantern-lit", "c.d") == 900);
    CHECK(number(r, "flag", "flag.lantern-lit", "c.d") == 900); // a unique match in another namespace
    // A second plugin naming the same short name makes it ambiguous outside both.
    write(temp_root() / "e.f/data/names/flag.json",
          R"({"schema": "rood.names", "schema_version": 1, "kind": "flag", "names": {"lantern-lit": 901}})");
    data::set_test_plugins({ { "a.b", temp_root() / "a.b/data", true }, { "e.f", temp_root() / "e.f/data", true } });
    names::Resolver two = loaded();
    std::string error;
    CHECK(number(two, "flag", "flag.lantern-lit", "c.d", &error) == -1);
    CHECK(error.find("a.b/flag.lantern-lit") != std::string::npos && error.find("e.f/flag.lantern-lit") != std::string::npos);
    // A disabled plugin's names do not exist.
    data::set_test_plugins({ { "a.b", temp_root() / "a.b/data", false } });
    names::Resolver off = loaded();
    CHECK(number(off, "flag", "a.b/flag.lantern-lit", "c.d") == -1);
    data::set_test_plugins({});
}

static void unknown_name_errors()
{
    names::Resolver r = loaded();
    std::string error;
    CHECK(number(r, "flag", "vs/flag.storystep", "", &error) == -1);
    CHECK(error == "no flag named vs/flag.storystep");
    CHECK(number(r, "flag", "flag.storystep", "", &error) == -1 && error.find("storystep") != std::string::npos);
    CHECK(number(r, "flag", "vs/flag.", "", &error) == -1);
    CHECK(number(r, "flag", "vs/flag.0xZZ", "", &error) == -1);
}

static void kind_mismatch_errors()
{
    names::Resolver r = loaded();
    std::string error;
    CHECK(number(r, "flag", "vs/item.0x1a", "", &error) == -1);
    CHECK(error.find("vs/item.0x1a") != std::string::npos && error.find("flag") != std::string::npos);
}

static void name_fns()
{
    names::Resolver r = loaded();
    evt::NameFns fns = names::make_name_fns(r);
    CHECK(fns.to_name("flag", 130).string == "vs/flag.story-step");
    CHECK(fns.to_name("actor", -1).type == prefab::Json::Number); // a negative value has no name
    long long v = 0;
    std::string error;
    CHECK(fns.to_number("actor", prefab::Json::str("vs/actor.slot-2"), &v, &error) && v == 0x1002);
    CHECK(!fns.to_number("flag", prefab::Json::str("vs/flag.storystep"), &v, &error) &&
          error == "no flag named vs/flag.storystep");
}

// An actor table cannot use the fallbacks' spellings: "model-3" or "slot-2" as a name would shadow them. A plugin's
// table with one is skipped with a warning, the committed table's is an error.
static void actor_fallback_names_refused()
{
    write(temp_root() / "g.h/data/names/actor.json",
          R"({"schema": "rood.names", "schema_version": 1, "kind": "actor", "names": {"model-3": 7, "guard": 8}})");
    write(temp_root() / "i.j/data/names/actor.json",
          R"({"schema": "rood.names", "schema_version": 1, "kind": "actor", "names": {"slot-2": 7}})");
    data::set_test_plugins({ { "g.h", temp_root() / "g.h/data", true }, { "i.j", temp_root() / "i.j/data", true } });
    names::Resolver r = loaded();
    CHECK(r.warnings().size() == 2);
    CHECK(number(r, "actor", "g.h/actor.guard") == -1); // the table was skipped
    CHECK(number(r, "actor", "actor.model-3", "g.h") == 3); // still the fallback
    data::set_test_plugins({});
    const fs::path vs = temp_root() / "vs";
    write(vs / "actor.json", R"({"schema": "rood.names", "schema_version": 1, "kind": "actor", "names": {"slot-1": 4}})");
    names::Resolver bad;
    bad.set_vs_dir(vs.string());
    std::string error;
    CHECK(!bad.load(&error) && error.find("slot-1") != std::string::npos);
}

// A number given for a name is a whole number in range, or refused.
static void name_fns_numbers_checked()
{
    names::Resolver r = loaded();
    evt::NameFns fns = names::make_name_fns(r);
    long long v = 0;
    std::string error;
    CHECK(fns.to_number("flag", prefab::Json::num(130), &v, &error) && v == 130);
    CHECK(fns.to_number("flag", prefab::Json::num(-2), &v, &error) && v == -2);
    for (double bad : { 1.5, 1e20, -1e20 }) {
        error.clear();
        CHECK(!fns.to_number("flag", prefab::Json::num(bad), &v, &error) && !error.empty());
    }
}

int main(int argc, char** argv)
{
    vs_dir = argc > 1 ? argv[1] : "pc/assets/names/vs";
    setenv("ROOD_CONTENT", (temp_root() / "content").string().c_str(), 1);
    setenv("ROOD_USER_DATA", (temp_root() / "user").string().c_str(), 1);
    seed_name();
    fallbacks_roundtrip();
    short_name_order();
    unknown_name_errors();
    kind_mismatch_errors();
    name_fns();
    actor_fallback_names_refused();
    name_fns_numbers_checked();
    fs::remove_all(temp_root());
    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    else
        printf("data_names: ok\n");
    return failures ? 1 : 0;
}
