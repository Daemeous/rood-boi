// Event scripts into the content tree (event_import.h).
#include "event_import.h"

#include "content_root.h"
#include "data_names.h"
#include "event_codec.h"
#include "lua/sha256.h"

extern "C" {
#include "asset_catalog.h"
}

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>

namespace fs = std::filesystem;
using prefab::Json;

namespace evt {
namespace {

constexpr char kCatalog[] = "pc/assets/events/opcodes.json";
constexpr char kNames[] = "pc/assets/names/vs";
constexpr size_t kEvtBytes = 0x1800;
constexpr unsigned kSubroutineOffset = 0x8135C, kSubroutineBytes = 132;
constexpr int kDoorScripts = 16;
/* Bump on any change to what event_codec or event_text write (a document's shape, an argument's form, the
 * markup): every user's documents are then imported again. 2: show_dialog_text names its line by id. */
constexpr int kCodecVersion = 2;

struct Block {
    std::string id, source;
    DocKind kind;
    std::vector<uint8_t> bytes;
};

std::string format(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
std::string format(const char* fmt, ...)
{
    char buffer[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof buffer, fmt, args);
    va_end(args);
    return buffer;
}

uint32_t u32(const uint8_t* b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
uint16_t u16(const uint8_t* b) { return (uint16_t)(b[0] | b[1] << 8); }

/* Bytes [offset, offset + size) of a disc file; false past its end. */
bool read_range(int asset, size_t offset, size_t size, std::vector<uint8_t>* out)
{
    if (asset < 0 || offset + size > pc_asset_bytes(asset))
        return false;
    const size_t skip = offset % 2048;
    std::vector<uint8_t> buffer(skip + size);
    if (size && !pc_asset_read(asset, (int)(offset / 2048), (unsigned)buffer.size(), buffer.data()))
        return false;
    out->assign(buffer.begin() + (long)skip, buffer.end());
    return true;
}

bool digits(const char* s, int n)
{
    for (int i = 0; i < n; i++)
        if (s[i] < '0' || s[i] > '9')
            return false;
    return true;
}

/* Every script block of the disc. */
std::vector<Block> blocks()
{
    std::vector<Block> out;
    std::vector<uint8_t> b;
    for (int asset = 0; const char* path = pc_asset_path(asset); asset++) {
        // EVENT/NNNN.EVT with a script.
        if (strlen(path) == 14 && !strncmp(path, "EVENT/", 6) && digits(path + 6, 4) && !strcmp(path + 10, ".EVT")) {
            if (!read_range(asset, 0, pc_asset_bytes(asset), &b) || b.size() < 64)
                continue;
            bool script = false;
            for (int i = 16; i < 64; i++)
                script = script || b[i];
            if (script)
                out.push_back({ "evt-" + std::string(path + 6, 4), path, DocKind::Evt, b });
            continue;
        }
        // MAP/ZONEzzz.ZND: its rooms' MPD files, each with an entry script and a door section.
        if (strlen(path) != 15 || strncmp(path, "MAP/ZONE", 8) || !digits(path + 8, 3) || strcmp(path + 11, ".ZND"))
            continue;
        const int zone = atoi(path + 8);
        std::vector<uint8_t> list;
        if (!read_range(asset, 0, 8, &b) || !read_range(asset, u32(b.data()), u32(b.data() + 4), &list))
            continue;
        for (size_t room = 0; room * 8 + 8 <= list.size(); room++) {
            const char* mpd_path = pc_asset_path_by_lba(u32(list.data() + room * 8));
            const int mpd = mpd_path ? pc_asset_find(mpd_path) : -1;
            std::vector<uint8_t> header;
            if (mpd < 0 || !read_range(mpd, 0, 32, &header))
                continue;
            const uint32_t script_at = u32(header.data() + 16), doors_at = u32(header.data() + 24);
            const uint16_t script_size = u16(header.data() + 20), doors_size = u16(header.data() + 28);
            if (script_size && read_range(mpd, script_at, script_size, &b))
                out.push_back({ format("room-%03d-%02d", zone, (int)room), mpd_path, DocKind::RoomEntry, b });
            std::vector<uint8_t> doors;
            if (doors_size < 2 * kDoorScripts || !read_range(mpd, doors_at, doors_size, &doors))
                continue;
            for (int index = 0; index < kDoorScripts; index++) {
                const int start = (int16_t)u16(doors.data() + 2 * index);
                if (start <= 0 || start >= doors_size)
                    continue;
                int end = doors_size;
                for (int other = 0; other < kDoorScripts; other++) {
                    const int o = (int16_t)u16(doors.data() + 2 * other);
                    if (o > start && o < end)
                        end = o;
                }
                out.push_back({ format("door-%03d-%02d-%d", zone, (int)room, index), mpd_path, DocKind::Door,
                                std::vector<uint8_t>(doors.begin() + start, doors.begin() + end) });
            }
        }
    }
    const int prg = pc_asset_find("BATTLE/BATTLE.PRG");
    if (read_range(prg, kSubroutineOffset, kSubroutineBytes, &b))
        out.push_back({ "subroutine", "BATTLE/BATTLE.PRG", DocKind::Subroutine, b });
    return out;
}

std::string file_text(const fs::path& path)
{
    std::ifstream f(path, std::ios::binary);
    std::stringstream text;
    text << f.rdbuf();
    return text.str();
}

/* The codec's version, the catalog's and the vs name tables': documents made under another are imported again. */
const std::string& codec()
{
    static std::string value;
    if (value.empty()) {
        std::string names;
        std::error_code ec;
        std::vector<fs::path> tables;
        for (const auto& entry : fs::directory_iterator(kNames, ec))
            tables.push_back(entry.path());
        std::sort(tables.begin(), tables.end());
        for (const fs::path& table : tables)
            names += content::utf8(table.filename()) + "\n" + file_text(table) + "\n";
        const std::string catalog = file_text(kCatalog);
        value = "rood-event-codec " + std::to_string(kCodecVersion) + "; catalog " + rl::sha256_hex(catalog.data(), catalog.size()).substr(0, 12) +
            "; names " + rl::sha256_hex(names.data(), names.size()).substr(0, 12);
    }
    return value;
}

content::ManifestEntry entry_of(const Block& block)
{
    content::ManifestEntry entry;
    entry.path = "events/" + block.id + ".json";
    entry.source = block.source;
    entry.source_sha256 = rl::sha256_hex(block.bytes.data(), block.bytes.size());
    entry.codec = codec();
    return entry;
}

/* One block: its document, published only when it compiles back to the block's bytes. */
bool publish(const Catalog& catalog, const NameFns& names, const Block& block, std::string* failure)
{
    Json doc, back;
    std::string error;
    if (!import_block(catalog, names, block.kind, block.id, block.source, block.bytes.data(), block.bytes.size(), &doc,
                      &error)) {
        *failure = error;
        return false;
    }
    // Compiled from the text as written, so what is published is what was checked.
    const std::string text = prefab::json_write(doc);
    std::vector<uint8_t> out;
    if (!prefab::json_parse(text.c_str(), back, &error) ||
        !compile_block(catalog, names, back, block.bytes.size(), &out, &error)) {
        *failure = block.id + ": " + error;
        return false;
    }
    if (out != block.bytes) {
        size_t at = 0;
        while (at < out.size() && at < block.bytes.size() && out[at] == block.bytes[at])
            at++;
        *failure = format("%s: compiled bytes differ at 0x%04x (%02x, disc %02x)", block.id.c_str(), (unsigned)at,
                          at < out.size() ? out[at] : 0, at < block.bytes.size() ? block.bytes[at] : 0);
        return false;
    }
    if (!content::write_document("events/" + block.id + ".json", back, &error)) {
        *failure = block.id + ": " + error;
        return false;
    }
    return true;
}

ImportReport import(const std::vector<Block>& all, bool force)
{
    ImportReport report;
    auto refuse_all = [&](const std::string& why) {
        report.failed = (int)all.size();
        report.failures.push_back(why);
        return report;
    };
    Catalog catalog;
    names::Resolver resolver;
    std::string error;
    if (!Catalog::load(kCatalog, &catalog, &error))
        return refuse_all(error);
    resolver.set_vs_dir(kNames);
    if (!resolver.load(&error))
        return refuse_all(error);
    const NameFns names = names::make_name_fns(resolver);
    content::TreeLock lock(content::tree());
    if (!lock.held())
        return refuse_all("events: " + lock.error());
    content::Manifest manifest = content::Manifest::load();
    for (const Block& block : all) {
        const content::ManifestEntry want = entry_of(block);
        if (!force && manifest.current(want)) {
            report.unchanged++;
            continue;
        }
        std::string failure;
        if (publish(catalog, names, block, &failure)) {
            manifest.put(want);
            report.published++;
            continue;
        }
        // Never leave an older document to run in its place.
        std::error_code ec;
        fs::remove(content::tree() / want.path, ec);
        manifest.drop_prefix(want.path);
        report.failed++;
        report.failures.push_back(failure);
    }
    if (!manifest.save(&error)) {
        report.failures.push_back("events: " + error);
        report.failed++;
    }
    return report;
}

void print(const ImportReport& report)
{
    fprintf(stderr, "rood: events: %d published, %d unchanged, %d failed\n", report.published, report.unchanged,
            report.failed);
    for (const std::string& line : report.failures)
        fprintf(stderr, "rood: events: %s\n", line.c_str());
}

} // namespace

ImportReport import_all(bool force) { return import(blocks(), force); }

} // namespace evt

extern "C" void pc_events_import_startup(void)
{
    const std::vector<evt::Block> all = evt::blocks();
    const content::Manifest manifest = content::Manifest::load();
    bool current = true;
    for (const evt::Block& block : all)
        current = current && manifest.current(evt::entry_of(block));
    evt::ImportReport report;
    if (current)
        report.unchanged = (int)all.size();
    else
        report = evt::import(all, false);
    evt::print(report);
}

extern "C" int pc_events_import_command(void)
{
    const evt::ImportReport report = evt::import_all(true);
    evt::print(report);
    return report.failed == 0 ? 0 : 1;
}
