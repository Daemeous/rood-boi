// The event load seam (event_scripts.h).
#include "event_scripts.h"

#include "data_layers.h"
#include "data_names.h"
#include "event_codec.h"
#include "event_import.h"
#include "lua/sha256.h"

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <memory>
#include <string>
#include <vector>

/* BATTLE.PRG's built-in subroutine (4A0A8.c): a symbol of the overlay's data section, writable. Declared at its size: as a
 * single byte, a compiler with _FORTIFY_SOURCE on (Ubuntu's default) stops the copy into it ("buffer overflow detected"). */
extern "C" unsigned char vs_event_specialSubroutineScript[PC_EVENT_SUBROUTINE_BYTES];
/* The zone and room the game loaded (dev_state.c). */
extern "C" void pc_event_loaded_room(int* zone, int* room);

namespace {

constexpr unsigned kSubroutineBytes = PC_EVENT_SUBROUTINE_BYTES;

unsigned long long last_digest[3];

struct Codec {
    evt::Catalog catalog;
    names::Resolver resolver;
    evt::NameFns names;
    std::string error; // why nothing compiles ("" when loaded)
};

/* The catalog and the name tables, read once. */
const Codec& codec()
{
    static std::unique_ptr<Codec> c;
    if (!c) {
        c.reset(new Codec());
        std::string error;
        if (!evt::Catalog::load(evt::kCatalogPath, &c->catalog, &error))
            c->error = error;
        c->resolver.set_vs_dir(evt::kNamesPath);
        if (c->error.empty() && !c->resolver.load(&error))
            c->error = error;
        c->names = names::make_name_fns(c->resolver);
    }
    return *c;
}

std::string id_of(int source, int file)
{
    char id[32];
    if (source == 0) {
        snprintf(id, sizeof id, "evt-%04d", file);
        return id;
    }
    int zone = -1, room = -1;
    pc_event_loaded_room(&zone, &room);
    if (source == 1)
        snprintf(id, sizeof id, "room-%03d-%02d", zone, room);
    else
        snprintf(id, sizeof id, "door-%03d-%02d-%d", zone, room, file);
    return id;
}

/* The document's form: through the layers (Play), or the base alone. A layer may change the script, never which
 * document it is. */
bool document(const std::string& id, const char* kind, bool layers, prefab::Json* doc, std::string* why)
{
    const std::string path = "events/" + id + ".json";
    const data::Validator envelope = [&](const prefab::Json& d, std::string* error) {
        const prefab::Json* schema = d.get("schema");
        const prefab::Json* doc_id = d.get("id");
        const prefab::Json* doc_kind = d.get("kind");
        if (d.type != prefab::Json::Object || !schema || schema->string != "rood.event-script" || !doc_id ||
            doc_id->string != id || !doc_kind || doc_kind->string != kind) {
            *error = "not the rood.event-script document " + id + " (" + kind + ")";
            return false;
        }
        return true;
    };
    if (!layers) {
        if (!data::base(path, doc, why))
            return false;
        return envelope(*doc, why);
    }
    data::Effective effective;
    if (!data::effective(path, data::Context::Play, &effective, why, envelope))
        return false;
    for (const std::string& skipped : effective.skipped)
        fprintf(stderr, "rood: event %s: layer skipped: %s\n", id.c_str(), skipped.c_str());
    *doc = std::move(effective.doc);
    return true;
}

/* The document's bytes within `capacity`. */
bool compile(const std::string& id, const char* kind, unsigned capacity, bool layers, std::vector<uint8_t>* out,
    std::string* why)
{
    const Codec& c = codec();
    if (!c.error.empty()) {
        *why = c.error;
        return false;
    }
    prefab::Json doc;
    return document(id, kind, layers, &doc, why) && evt::compile_block(c.catalog, c.names, doc, capacity, out, why);
}

/* A door script's place: its base document's layout.size (the span the import measured), which must lie inside the
 * loaded door section after the script's offset. */
bool door_place(const std::string& id, unsigned offset, unsigned section, unsigned* capacity, std::string* why)
{
    prefab::Json base;
    if (!data::base("events/" + id + ".json", &base, why))
        return false;
    const prefab::Json* layout = base.get("layout");
    const prefab::Json* size_value = layout ? layout->get("size") : nullptr;
    long long size = 0;
    if (!size_value || !evt::integer(*size_value, &size) || size <= 0) {
        *why = id + ": the base document has no layout.size (the script's place)";
        return false;
    }
    if ((unsigned long long)size > section - offset) {
        *why = id + ": layout.size " + std::to_string(size) + " runs past the room's door section (" +
               std::to_string(section - offset) + " bytes from offset " + std::to_string(offset) + ")";
        return false;
    }
    *capacity = (unsigned)size;
    return true;
}

unsigned long long digest_of(const std::vector<uint8_t>& bytes)
{
    const std::string hex = rl::sha256_hex(bytes.data(), bytes.size());
    return strtoull(hex.substr(0, 16).c_str(), nullptr, 16);
}

unsigned door_section_len;

} // namespace

extern "C" void pc_event_door_section(unsigned len)
{
    door_section_len = len;
}

extern "C" int pc_event_install(int source, int file, unsigned char* buffer, unsigned capacity)
{
    if (source < 0 || source > 2)
        return 0;
    last_digest[source] = 0;
    const std::string id = id_of(source, file);
    static const char* const kinds[] = { "evt", "room", "door" };
    std::vector<uint8_t> bytes;
    std::string why;
    unsigned char* place = buffer;
    if (!buffer)
        why = "no place to run it";
    else if (source == 2) {
        /* buffer: the room's door section, which starts with each door script's offset */
        const unsigned len = door_section_len;
        const long offset = file >= 0 && (unsigned)file * 2 + 2 <= len
            ? (long)(int16_t)(buffer[file * 2] | buffer[file * 2 + 1] << 8) : -1;
        if (offset <= 0 || (unsigned long)offset >= len)
            why = "door " + std::to_string(file) + ": no script inside the room's door section (" +
                  std::to_string(len) + " bytes, offset " + std::to_string(offset) + ")";
        else if (door_place(id, (unsigned)offset, len, &capacity, &why))
            place = buffer + offset;
    } else if (!capacity)
        why = "no buffer size";
    if (why.empty() && compile(id, kinds[source], capacity, true, &bytes, &why)) {
        memcpy(place, bytes.data(), bytes.size());
        last_digest[source] = digest_of(bytes);
        return 1;
    }
    fprintf(stderr, "rood: event %s refused: %s\n", id.c_str(), why.c_str());
    return 0;
}

extern "C" unsigned char* pc_event_script(int source, int file, unsigned char* buffer, unsigned capacity)
{
    if (!pc_event_install(source, file, buffer, capacity))
        return nullptr;
    if (source != 2)
        return buffer;
    return buffer + (int16_t)(buffer[file * 2] | buffer[file * 2 + 1] << 8);
}

extern "C" int pc_events_install_subroutine(int at_start)
{
    std::vector<uint8_t> bytes;
    std::string why;
    bool ok = compile("subroutine", "subroutine", kSubroutineBytes, true, &bytes, &why) && bytes.size() == kSubroutineBytes;
    if (!ok) {
        if (why.empty())
            why = std::to_string(bytes.size()) + " bytes, BATTLE.PRG's place holds " + std::to_string(kSubroutineBytes);
        fprintf(stderr, "rood: event subroutine: its layers dropped: %s\n", why.c_str());
        why.clear();
        ok = compile("subroutine", "subroutine", kSubroutineBytes, false, &bytes, &why) && bytes.size() == kSubroutineBytes;
        if (!ok && why.empty())
            why = std::to_string(bytes.size()) + " bytes, BATTLE.PRG's place holds " + std::to_string(kSubroutineBytes);
    }
    if (!ok) {
        if (at_start) {
            fprintf(stderr, "rood: event subroutine refused: %s; the game cannot start without it\n", why.c_str());
            exit(1);
        }
        fprintf(stderr, "rood: event subroutine refused: %s; the one installed stays\n", why.c_str());
        return 0;
    }
    memcpy(vs_event_specialSubroutineScript, bytes.data(), bytes.size());
    return 1;
}

extern "C" unsigned long long pc_event_last_digest(int source)
{
    return source >= 0 && source <= 2 ? last_digest[source] : 0;
}
