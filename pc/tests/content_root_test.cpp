// The per-user content root (content_root.cpp): its location, the manifest, atomic documents and the tree lock,
// without the game. Every case runs under a temp ROOD_CONTENT; nothing touches the real per-user folder.
#include "content_root.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

/* The disc is never read here: every case sets a disc id through the test hook. */
static int* asset_load_counter();
extern "C" unsigned char* pc_asset_load(const char*, unsigned* size)
{
    ++*asset_load_counter();
    *size = 0;
    return nullptr;
}

static fs::path temp_root()
{
    static fs::path root;
    if (root.empty()) {
        root = fs::temp_directory_path() / ("content_root_test-" + std::to_string(getpid()));
        fs::remove_all(root);
        fs::create_directories(root);
    }
    return root;
}

static void use_root(const char* name)
{
    const fs::path dir = temp_root() / name;
    fs::create_directories(dir);
    setenv("ROOD_CONTENT", dir.string().c_str(), 1);
    content::set_test_disc_id("SLUS_010.40-000000000000");
}

static content::ManifestEntry entry(const std::string& path, const std::string& sha = "aa")
{
    content::ManifestEntry e;
    e.path = path;
    e.source = "EVENT/0041.EVT";
    e.source_sha256 = sha;
    e.codec = "test-codec 1";
    return e;
}

static std::string slurp(const fs::path& path)
{
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static void tree_is_root_disc_format()
{
    use_root("tree");
    assert(content::tree() == content::root() / "SLUS_010.40-000000000000" / "v1");
}

static void manifest_round_trip()
{
    use_root("round_trip");
    content::Manifest m = content::Manifest::load();
    assert(!m.find("events/evt-0041.json"));
    content::ManifestEntry e = entry("events/evt-0041.json", "1234");
    e.schema_version = 3;
    m.put(e);
    std::string error;
    assert(m.save(&error));
    const content::Manifest back = content::Manifest::load();
    const content::ManifestEntry* got = back.find("events/evt-0041.json");
    assert(got);
    assert(got->source == "EVENT/0041.EVT" && got->source_sha256 == "1234" && got->codec == "test-codec 1");
    assert(got->schema_version == 3);
    prefab::Json root;
    assert(prefab::json_parse(slurp(content::tree() / "manifest.json").c_str(), root));
    assert(root.get("schema")->string == "rood.content-manifest");
    assert(root.get("disc")->string == "SLUS_010.40-000000000000");
    assert(root.get("format")->string == "v1");
    assert(root.get("entries")->get("events/evt-0041.json"));
}

static void current_checks_sha_codec_and_file()
{
    use_root("current");
    content::Manifest m;
    const content::ManifestEntry e = entry("events/evt-0041.json");
    m.put(e);
    std::string error;
    assert(!m.current(e)); // the document file is missing
    assert(content::write_document(e.path, prefab::Json::object(), &error));
    assert(m.current(e));
    assert(!m.current(entry("events/evt-0041.json", "bb")));
    content::ManifestEntry codec = e;
    codec.codec = "test-codec 2";
    assert(!m.current(codec));
    content::ManifestEntry schema = e;
    schema.schema_version = 2;
    assert(!m.current(schema));
    assert(!m.current(entry("events/evt-0042.json")));
}

static void write_document_round_trip()
{
    use_root("write");
    prefab::Json doc = prefab::Json::object();
    doc.set("a", prefab::Json::num(1));
    prefab::Json list = prefab::Json::array();
    list.items.push_back(prefab::Json::str("x"));
    doc.set("b", list);
    std::string error;
    assert(content::write_document("catalogs/sample.json", doc, &error));
    const fs::path file = content::tree() / "catalogs" / "sample.json";
    prefab::Json back;
    assert(prefab::json_parse(slurp(file).c_str(), back, &error, true));
    assert(prefab::json_write(back) == prefab::json_write(doc));
    for (const auto& item : fs::directory_iterator(file.parent_path()))
        assert(item.path().extension() == ".json"); // no temp file left behind
}

static void drop_prefix_only_those()
{
    use_root("drop");
    content::Manifest m;
    m.put(entry("events/evt-0041.json"));
    m.put(entry("events/room-009-05.json"));
    m.put(entry("catalogs/items.json"));
    m.drop_prefix("events/");
    assert(!m.find("events/evt-0041.json") && !m.find("events/room-009-05.json"));
    assert(m.find("catalogs/items.json"));
}

static void root_from_env()
{
    unsetenv("ROOD_CONTENT");
    const fs::path xdg = temp_root() / "xdg";
    setenv("XDG_DATA_HOME", xdg.string().c_str(), 1);
#if defined(__linux__)
    assert(content::root() == xdg / "rood-boi" / "content");
#endif
    use_root("after_env");
    assert(content::root() == temp_root() / "after_env");
}

static void discs_do_not_collide()
{
    use_root("discs");
    std::string error;
    content::set_test_disc_id("SLUS_010.40-111111111111");
    const fs::path first = content::tree();
    content::Manifest a;
    a.put(entry("catalogs/a.json"));
    assert(a.save(&error));
    content::set_test_disc_id("SLES_000.00-222222222222");
    const fs::path second = content::tree();
    assert(first != second);
    assert(!content::Manifest::load().find("catalogs/a.json"));
    content::Manifest b;
    b.put(entry("catalogs/b.json"));
    assert(b.save(&error));
    assert(!content::Manifest::load().find("catalogs/a.json"));
    content::set_test_disc_id("SLUS_010.40-111111111111");
    const content::Manifest back = content::Manifest::load();
    assert(back.find("catalogs/a.json") && !back.find("catalogs/b.json"));
    /* A manifest written for another disc is treated as empty. */
    fs::copy_file(second / "manifest.json", first / "manifest.json", fs::copy_options::overwrite_existing);
    assert(!content::Manifest::load().find("catalogs/b.json"));
}

static void lock_excludes_second_writer()
{
#ifndef _WIN32
    use_root("lock");
    fs::create_directories(content::tree());
    int ready[2];
    assert(pipe(ready) == 0);
    const pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        content::TreeLock lock(content::tree());
        if (!lock.held())
            _exit(2);
        char c = 1;
        if (write(ready[1], &c, 1) != 1)
            _exit(3);
        usleep(600 * 1000);
        _exit(0);
    }
    char c = 0;
    assert(read(ready[0], &c, 1) == 1);
    const auto start = std::chrono::steady_clock::now();
    content::TreeLock lock(content::tree());
    const auto waited = std::chrono::steady_clock::now() - start;
    assert(lock.held());
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    assert(waited >= std::chrono::milliseconds(400));
    close(ready[0]);
    close(ready[1]);
#endif
}

static void lock_reports_read_only_root()
{
#ifndef _WIN32
    if (geteuid() == 0)
        return; // root writes anywhere
    use_root("readonly");
    const fs::path root = content::root();
    fs::permissions(root, fs::perms::owner_read | fs::perms::owner_exec);
    {
        content::TreeLock lock(content::tree());
        assert(!lock.held());
        assert(lock.error().find("cannot create") != std::string::npos);
        assert(lock.error().find("locked") == std::string::npos);
    }
    fs::permissions(root, fs::perms::owner_all);
    fs::create_directories(content::tree());
    fs::permissions(content::tree(), fs::perms::owner_read | fs::perms::owner_exec);
    {
        content::TreeLock lock(content::tree());
        assert(!lock.held());
        assert(lock.error().find("cannot open") != std::string::npos);
    }
    fs::permissions(content::tree(), fs::perms::owner_all);
    content::TreeLock lock(content::tree());
    assert(lock.held() && lock.error().empty());
#endif
}

static int asset_loads = 0;
static int* asset_load_counter() { return &asset_loads; }
static void disc_id_retries_without_disc()
{
    use_root("nodisc");
    content::set_test_disc_id("");
    const int before = asset_loads;
    assert(content::disc_id() == "SLUS_010.40-no-disc");
    assert(content::disc_id() == "SLUS_010.40-no-disc");
    assert(asset_loads == before + 2); // not cached: the disc may appear (a later ROOD_DISC, a mounted image)
    content::set_test_disc_id("SLUS_010.40-000000000000");
}

static void replace_file_wide()
{
    use_root("replace");
    const fs::path dir = content::root() / fs::path(u8"J\u00fcrgen");
    fs::create_directories(dir);
    std::ofstream(dir / "a.tmp") << "new";
    std::ofstream(dir / "a.json") << "old";
    std::string error;
    assert(content::replace_file(dir / "a.tmp", dir / "a.json", &error));
    assert(slurp(dir / "a.json") == "new" && !fs::exists(dir / "a.tmp"));
    assert(!content::replace_file(dir / "none.tmp", dir / "a.json", &error) && !error.empty());
}

int main()
{
    tree_is_root_disc_format();
    manifest_round_trip();
    current_checks_sha_codec_and_file();
    write_document_round_trip();
    drop_prefix_only_those();
    root_from_env();
    discs_do_not_collide();
    lock_excludes_second_writer();
    lock_reports_read_only_root();
    disc_id_retries_without_disc();
    replace_file_wide();
    fs::remove_all(temp_root());
    printf("content_root_test: ok\n");
    return 0;
}
