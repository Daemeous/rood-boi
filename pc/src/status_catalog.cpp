#include "status_catalog.h"
#include "item_catalog.h"
#include "material_catalog.h"
#include "workshop_catalog.h"
#include "ui_text.h"
#include "../names/string_headers/MENU/ITEMHELP.BIN.h"
#include "content_root.h"
#include "data_layers.h"
#include "light_prefabs.h"
#include "lua/sha256.h"
#include "lua.h"

extern "C" {
#include "asset_catalog.h"
#include "import_data.h"
}

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <vector>
#include <unordered_map>
#include <string_view>
#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

namespace {
using prefab::Json;
namespace fs = std::filesystem;

constexpr char source[] = "SLUS_010.40";
constexpr char table[] = "status-timings";

/* Offsets into the verified executable, used only during local catalog generation. */
constexpr struct {
    const char* id;
    unsigned char pc_status_timings::*member;
    unsigned source_offset;
    unsigned minimum;
    unsigned source_bytes;
} fields[] = {
    { "timing.attribute-modifiers", &pc_status_timings::attribute_modifiers, 259872, 0, 1 },
    { "timing.movement-modifiers", &pc_status_timings::movement_modifiers, 259968, 0, 1 },
    { "timing.equipment-and-elements", &pc_status_timings::equipment_and_elements, 260096, 0, 1 },
    { "timing.paralysis-and-numbness", &pc_status_timings::paralysis_and_numbness, 260000, 0, 1 },
    { "timing.poison-pulse", &pc_status_timings::poison_pulse, 260018, 1, 2 },
    { "timing.regeneration-pulse", &pc_status_timings::regeneration_pulse, 260066, 1, 2 },
};

pc_status_timings timings __attribute__((section(".data.rood_host")));
bool loaded __attribute__((section(".data.rood_host")));

/* A catalog that cannot be used. Thrown by the checks, so a data layer's patch can be tried and refused (it is then
 * skipped); only the entry points stop the game, for a base or a generation that fails. */
struct CatalogError {
    std::string text;
};

[[noreturn]] void fail(const fs::path& path, const std::string& field, const std::string& why)
{
    throw CatalogError{(path.empty() ? std::string() : content::utf8(path) + ": ") + field + ": " + why};
}

[[noreturn]] void stop(const CatalogError& error)
{
    fprintf(stderr, "rood: %s\n", error.text.c_str());
    exit(1);
}

const Json& catalog_fields(const fs::path& path, const Json& root, const char* table, const char* group)
{
    if (root.type != Json::Object)
        fail(path, "$", "expected an object");
    for (const auto& [key, value] : root.members) {
        if (root.get(key.c_str()) != &value)
            fail(path, key, "duplicate field");
        if (key != "schema_version" && key != "table" && key != group)
            fail(path, key, "unknown field");
    }
    const Json* version = root.get("schema_version");
    if (!version || version->type != Json::Number || version->number != 1)
        fail(path, "schema_version", "expected 1");
    const Json* name = root.get("table");
    if (!name || name->type != Json::String || name->string != table)
        fail(path, "table", std::string("expected ") + table);
    const Json* rows = root.get(group);
    if (!rows || rows->type != Json::Object)
        fail(path, group, "expected an object");
    return *rows;
}

void apply(const fs::path& path, const Json& root, bool base, pc_status_timings& result)
{
    const Json* rows = &catalog_fields(path, root, table, "timings");

    for (const auto& [id, value] : rows->members) {
        const std::string label = "timings." + id;
        if (rows->get(id.c_str()) != &value)
            fail(path, label, "duplicate field");
        const auto* field = std::find_if(std::begin(fields), std::end(fields),
            [&](const auto& candidate) { return id == candidate.id; });
        if (field == std::end(fields))
            fail(path, label, "unknown timing");
        if (value.type != Json::Number || !std::isfinite(value.number) ||
            value.number < field->minimum || value.number > 255 || std::floor(value.number) != value.number)
            fail(path, label, "expected an integer in " + std::to_string(field->minimum) + "..255");
        result.*field->member = static_cast<unsigned char>(value.number);
    }
    if (base) {
        for (const auto& field : fields)
            if (!rows->get(field.id))
                fail(path, std::string("timings.") + field.id, "required field");
    }
}

void write_catalog(const fs::path& path, const std::string& text)
{
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    if (error)
        fail(path, "$", error.message());
    fs::path temporary = path;
    temporary += "." + std::to_string(getpid()) + ".tmp";
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    file << text << '\n';
    file.close();
    std::string why = "cannot write generated catalog";
    if (!file || !content::replace_file(temporary, path, &why)) {
        fs::remove(temporary, error);
        fail(path, "$", why);
    }
}

void generate(const fs::path& path)
{
    unsigned size = 0;
    std::unique_ptr<unsigned char, decltype(&free)> exe(pc_asset_load(source, &size), free);
    Json rows = Json::object();
    for (const auto& field : fields) {
        if (!exe || field.source_offset + field.source_bytes > size)
            fail(path, field.id, "cannot extract from SLUS_010.40");
        unsigned value = exe.get()[field.source_offset];
        if (field.source_bytes == 2)
            value |= unsigned(exe.get()[field.source_offset + 1]) << 8;
        rows.set(field.id, Json::num(value));
    }
    Json root = Json::object();
    root.set("schema_version", Json::num(1));
    root.set("table", Json::str(table));
    root.set("timings", rows);
    pc_status_timings validated{};
    apply(path, root, true, validated);

    write_catalog(path, prefab::json_write(root));
}

/* Catalogs live in the content tree (content_root.h) under catalogs/, one manifest entry each. A catalog is generated
 * when its entry is not current (another generator, or its disc files changed: their sha256), its file is missing, or
 * its file does not parse. The manifest is read once per run, and again under the tree's lock before it is written. */
constexpr char catalog_codec[] = "rood-catalog 1";

std::string catalog_path(const std::string& name) { return "catalogs/" + name + ".json"; }

content::Manifest& manifest()
{
    static content::Manifest loaded = content::Manifest::load();
    return loaded;
}

/* A disc file's sha256 ("" when it cannot be read), once per run. */
const std::string& file_sha256(const std::string& source)
{
    static std::unordered_map<std::string, std::string> known;
    auto it = known.find(source);
    if (it == known.end()) {
        unsigned size = 0;
        std::unique_ptr<unsigned char, decltype(&free)> bytes(pc_asset_load(source.c_str(), &size), free);
        it = known.emplace(source, bytes ? rl::sha256_hex(bytes.get(), size) : std::string()).first;
    }
    return it->second;
}

/* The manifest entry a catalog should have: one source's sha256 is that file's; several sources' is the sha256 of
 * their sha256s joined by ','. */
content::ManifestEntry catalog_entry(const std::string& name, const std::vector<std::string>& sources)
{
    content::ManifestEntry entry;
    entry.path = catalog_path(name);
    std::string digests;
    for (const std::string& source : sources) {
        entry.source += (entry.source.empty() ? "" : ",") + source;
        digests += (digests.empty() ? "" : ",") + file_sha256(source);
    }
    entry.source_sha256 = sources.size() == 1 ? digests : rl::sha256_hex(digests.data(), digests.size());
    entry.codec = catalog_codec;
    return entry;
}

/* The base file of a catalog, generated first if needed (under the tree's lock; another game may have just written
 * it). `generate` writes the file at the path it is given; `sources` are the disc files it reads. */
fs::path ensure_catalog(const std::string& name, const std::vector<std::string>& sources,
    const std::function<void(const fs::path&)>& generate)
{
    const content::ManifestEntry want = catalog_entry(name, sources);
    const fs::path path = content::tree() / want.path;
    auto current = [&] {
        Json doc;
        return manifest().current(want) && data::base(want.path, &doc, nullptr);
    };
    if (current())
        return path;
    content::TreeLock lock(content::tree());
    if (!lock.held())
        fail(path, "$", lock.error());
    manifest() = content::Manifest::load();
    if (current())
        return path;
    generate(path);
    manifest().put(want);
    std::string error;
    if (!manifest().save(&error))
        fail(path, "$", error);
    return path;
}

/* The effective catalog: the base through every data layer (data_layers.h). `check` validates a document and
 * applies it (throwing CatalogError); a layer after which the catalog fails it is skipped and named in the log. The
 * base must pass. Then the effective document is applied, labelled with the layers that made it:
 * "catalogs/items.json (base, user)". */
using Check = std::function<void(const fs::path& label, const Json& doc)>;
void load_layered(const std::string& name, const Check& check)
{
    const data::Validator validate = [&](const Json& doc, std::string* why) {
        try {
            check(fs::path(), doc);
            return true;
        } catch (const CatalogError& error) {
            *why = error.text;
            return false;
        }
    };
    data::Effective effective;
    std::string error;
    if (!data::effective(catalog_path(name), data::Context::Play, &effective, &error, validate))
        throw CatalogError{error};
    std::string layers;
    for (const std::string& line : effective.applied)
        layers += (layers.empty() ? "" : ", ") + line.substr(0, line.find(": "));
    check(catalog_path(name) + " (" + layers + ")", effective.doc);
}
/* Numeric fields refer to byte positions only during generation. The live
 * values are ordinary host data and do not participate in game snapshots. */
struct NumericField {
    std::string id;
    unsigned file;
    unsigned offset;
    unsigned bytes;
    uint32_t maximum;
    uint32_t* value;
    int32_t minimum = 0;
    unsigned multiple = 1;
};

void load_numeric(const char* name, const char* group, const char* const* sources, unsigned source_count,
    const std::vector<NumericField>& fields, bool verify_source = false)
{
    ensure_catalog(name, std::vector<std::string>(sources, sources + source_count),
        [&](const fs::path& base) {
        std::string text = "{\n  \"schema_version\": 1,\n  \"table\": " + prefab::json_write(Json::str(name)) +
            ",\n  " + prefab::json_write(Json::str(group)) + ": {";
        unsigned source_index = ~0u;
        unsigned size = 0;
        std::unique_ptr<unsigned char, decltype(&free)> data(nullptr, free);
        for (const auto& field : fields) {
            if (source_index != field.file) {
                source_index = field.file;
                data.reset(verify_source ? pc_import_verified_file(sources[source_index], &size)
                                         : pc_asset_load(sources[source_index], &size));
            }
            if (!data || field.offset + field.bytes > size)
                fail(base, field.id, std::string("cannot extract from ") + sources[source_index]);
            uint32_t value = 0;
            for (unsigned byte = 0; byte < field.bytes; ++byte)
                value |= uint32_t(data.get()[field.offset + byte]) << (8 * byte);
            int64_t number = value;
            if (field.minimum < 0 && (value & (1u << (field.bytes * 8 - 1))))
                number -= int64_t{1} << (field.bytes * 8);
            if (number < field.minimum || number > field.maximum || number % field.multiple)
                fail(base, field.id, "disc value is out of range");
            text += (&field == &fields.front() ? "\n    " : ",\n    ");
            text += prefab::json_write(Json::str(field.id)) + ": " + std::to_string(number);
        }
        write_catalog(base, text + "\n  }\n}");
    });

    std::unordered_map<std::string_view, size_t> indices;
    for (size_t i = 0; i < fields.size(); ++i)
        indices.emplace(fields[i].id, i);
    auto apply_layer = [&](const fs::path& path, const Json& root, bool complete) {
        const Json& rows = catalog_fields(path, root, name, group);
        std::vector<bool> seen(fields.size());
        for (const auto& [id, value] : rows.members) {
            const std::string label = std::string(group) + "." + id;
            const auto entry = indices.find(id);
            if (entry == indices.end())
                fail(path, label, "unknown field");
            const size_t index = entry->second;
            if (seen[index])
                fail(path, label, "duplicate field");
            seen[index] = true;
            const auto* field = &fields[index];
            if (value.type != Json::Number || !std::isfinite(value.number) ||
                value.number < field->minimum || value.number > field->maximum || std::floor(value.number) != value.number)
                fail(path, label, "expected an integer in " + std::to_string(field->minimum) + ".." + std::to_string(field->maximum));
            if (static_cast<int64_t>(value.number) % field->multiple)
                fail(path, label, "expected a multiple of " + std::to_string(field->multiple));
            *field->value = static_cast<uint32_t>(static_cast<int64_t>(value.number));
        }
        if (complete)
            for (size_t i = 0; i < fields.size(); ++i)
                if (!seen[i])
                    fail(path, std::string(group) + "." + fields[i].id, "required field");
    };
    load_layered(name, [&](const fs::path& label, const Json& root) { apply_layer(label, root, true); });
}

pc_status_rules rules __attribute__((section(".data.rood_host")));

std::vector<NumericField> rule_fields()
{
    constexpr unsigned rule_offset = 0x3f6cc;
    constexpr unsigned limb_offset = 522752;
    std::vector<NumericField> result;
    for (unsigned i = 0; i < 32; ++i) {
        const auto prefix = "status." + std::to_string(i) + ".";
        const unsigned offset = rule_offset + i * 16;
        auto& rule = rules.status[i];
        result.push_back({prefix + "subject-mask", 0, offset, 4, UINT32_MAX, &rule.subject_mask});
        result.push_back({prefix + "replacement-mask", 0, offset + 8, 4, UINT32_MAX, &rule.replacement_mask});
        result.push_back({prefix + "blocking-mask", 0, offset + 12, 4, UINT32_MAX, &rule.blocking_mask});
    }
    for (unsigned i = 0; i < 4; ++i) {
        const auto prefix = "limb." + std::to_string(i) + ".";
        result.push_back({prefix + "injury-status", 1, limb_offset + i, 1, 31, &rules.limb_injury_status[i]});
        result.push_back({prefix + "expiry-mask", 1, limb_offset + 4 + i * 4, 4, UINT32_MAX, &rules.limb_expiry_mask[i]});
    }
    return result;
}

void push_numeric(lua_State* L, const std::vector<NumericField>& fields)
{
    lua_createtable(L, 0, static_cast<int>(fields.size()));
    for (const auto& field : fields) {
        lua_pushinteger(L, field.minimum < 0 ? int64_t(static_cast<int32_t>(*field.value)) : *field.value);
        lua_setfield(L, -2, field.id.c_str());
    }
}

uint32_t break_art_learning[40] __attribute__((section(".data.rood_host")));

std::vector<NumericField> break_art_fields()
{
    constexpr unsigned source_offset = 263652;
    std::vector<NumericField> result;
    for (unsigned i = 0; i < 40; ++i) {
        result.push_back({"weapon." + std::to_string(i / 4) + ".art." + std::to_string(i % 4), 0, source_offset + 2 * i, 2,
            UINT16_MAX, &break_art_learning[i]});
    }
    return result;
}

uint32_t battle_ability_learning[22] __attribute__((section(".data.rood_host")));

std::vector<NumericField> battle_ability_fields()
{
    constexpr unsigned source_offset = 263772;
    std::vector<NumericField> result;
    for (unsigned i = 0; i < 22; ++i) {
        result.push_back({"ability." + std::to_string(i), 0, source_offset + 2 * i, 2,
            UINT16_MAX, &battle_ability_learning[i]});
    }
    return result;
}
constexpr unsigned material_count = 8;
constexpr unsigned workshop_count = 7;
uint32_t material_modifiers[material_count][3] __attribute__((section(".data.rood_host")));
uint32_t workshop_masks[workshop_count] __attribute__((section(".data.rood_host")));

std::vector<NumericField> material_fields()
{
    constexpr unsigned material_offset = 259548;
    constexpr unsigned workshop_offset = 37680;
    constexpr const char* stat_names[] = {"strength", "intelligence", "agility"};
    std::vector<NumericField> result;
    for (unsigned material = 0; material < material_count; ++material) {
        const auto prefix = "material." + std::to_string(material) + ".";
        for (unsigned stat = 0; stat < 3; ++stat) {
            const unsigned offset = material_offset + material * 30 + 24 + stat * 2;
            result.push_back({prefix + stat_names[stat], 0, offset, 2, INT8_MAX,
                &material_modifiers[material][stat], INT8_MIN});
        }
    }
    for (unsigned workshop = 0; workshop < workshop_count; ++workshop)
        result.push_back({"workshop." + std::to_string(workshop) + ".material-mask",
            1, workshop_offset + workshop, 1, workshop ? 254u : 0u, &workshop_masks[workshop], 0, 2});
    return result;
}

/* The matrices have fixed dimensions. Alignment bytes between the pair and
 * material matrices and reserved bytes inside the result records are unused. */
constexpr struct {
    const char* name;
    unsigned pair_offset, pair_count, material_offset, material_count;
    unsigned result_offset, result_count, stride;
} workshop_layouts[] = {
    {"blade", 12, 96 * 96, 9228, 2500, 11728, 96, 16},
    {"shield", 12, 17 * 17, 304, 64, 368, 17, 8},
    {"armor", 12, 65 * 65, 4240, 1024, 5264, 81, 8},
};

struct WorkshopRows {
    std::vector<uint32_t> pairs, materials;
    std::vector<pc_workshop_result> results;
};
WorkshopRows workshop_rows[PC_WORKSHOP_KIND_COUNT];
bool workshop_loaded;

std::vector<NumericField> workshop_fields()
{
    struct ResultField {
        const char* key;
        uint32_t pc_workshop_result::*member;
        unsigned offset, max;
        int min = 0;
    };
    constexpr ResultField blade[] = {
        {"model", &pc_workshop_result::model, 1, 127},
        {"category", &pc_workshop_result::category, 2, 9},
        {"damage-type", &pc_workshop_result::damage_type, 3, 3},
        {"cost-type", &pc_workshop_result::cost_type, 4, 7},
        {"cost", &pc_workshop_result::cost, 5, 127},
        {"strength", &pc_workshop_result::strength, 8, 127, -128},
        {"intelligence", &pc_workshop_result::intelligence, 9, 127, -128},
        {"agility", &pc_workshop_result::agility, 10, 127, -128},
        {"range", &pc_workshop_result::range, 12, 127},
        {"range-near", &pc_workshop_result::range_near, 13, 127},
        {"range-far", &pc_workshop_result::range_far, 14, 127},
        {"attack-shape", &pc_workshop_result::attack_shape, 15, 255},
    };
    constexpr ResultField armor[] = {
        {"model", &pc_workshop_result::model, 1, 127},
        {"category", &pc_workshop_result::category, 2, 5},
        {"gem-slots", &pc_workshop_result::gem_slots, 3, 3},
        {"strength", &pc_workshop_result::strength, 4, 127, -128},
        {"intelligence", &pc_workshop_result::intelligence, 5, 127, -128},
        {"agility", &pc_workshop_result::agility, 6, 127, -128},
    };

    std::vector<NumericField> fields;
    for (unsigned kind = 0; kind < PC_WORKSHOP_KIND_COUNT; ++kind) {
        const auto& layout = workshop_layouts[kind];
        auto& rows = workshop_rows[kind];
        const std::string prefix = std::string(layout.name) + ".";
        for (unsigned i = 0; i < layout.pair_count; ++i)
            fields.push_back({prefix + "pair." + std::to_string(i), kind,
                layout.pair_offset + i, 1, layout.result_count - 1, &rows.pairs[i]});
        for (unsigned i = 0; i < layout.material_count; ++i)
            fields.push_back({prefix + "material." + std::to_string(i), kind,
                layout.material_offset + i, 1, 7, &rows.materials[i]});
        for (unsigned i = 0; i < layout.result_count; ++i) {
            const auto key = prefix + "result." + std::to_string(i) + ".";
            const unsigned start = layout.result_offset + i * layout.stride;
            auto append = [&](const ResultField& field) {
                fields.push_back({key + field.key, kind, start + field.offset, 1,
                    field.max, &(rows.results[i].*field.member), field.min});
            };
            if (kind == PC_WORKSHOP_BLADE) {
                for (const auto& field : blade)
                    append(field);
            } else {
                for (const auto& field : armor)
                    append(field);
            }
        }
    }
    return fields;
}

void load_workshop()
{
    const char* const sources[] = {"MENU/BLADE.SYD", "MENU/SHIELD.SYD", "MENU/ARMOR.SYD"};
    for (unsigned kind = 0; kind < PC_WORKSHOP_KIND_COUNT; ++kind) {
        auto& rows = workshop_rows[kind];
        const auto& layout = workshop_layouts[kind];
        rows.pairs.resize(layout.pair_count);
        rows.materials.resize(layout.material_count);
        rows.results.resize(layout.result_count);
    }
    load_numeric("workshop-recipes", "fields", sources, 3, workshop_fields(), true);
    workshop_loaded = true;
}

constexpr char item_table[] = "items";
constexpr unsigned category_count = 8;

/* Keep the fixed record padding used when an equipment name is copied into a save. */
char item_names[PC_ITEM_NAME_COUNT][PC_ITEM_NAME_BYTES] __attribute__((section(".data.rood_host")));
char item_help[PC_ITEM_HELP_COUNT][PC_ITEM_HELP_BYTES] __attribute__((section(".data.rood_host")));
unsigned item_category_ends[category_count] __attribute__((section(".data.rood_host")));
bool items_loaded;

constexpr unsigned char text_end = 0xe7;
char empty_item_text[PC_ITEM_HELP_BYTES] = {static_cast<char>(text_end)};

unsigned text_length(const unsigned char* data, unsigned size, unsigned slots)
{
    for (unsigned i = 0; i < size; ++i) {
        const unsigned code = data[i];
        if (code == text_end)
            return i + 1;
        if (code < 0xec)
            continue;
        // These are the two operand-bearing controls in the verified item text.
        if (++i == size)
            return 0;
        if (code == 0xfa)
            continue;
        if (code != 0xff || data[i] >= 10 || !(slots & (1u << data[i])))
            return 0;
        slots &= ~(1u << data[i]);
    }
    return 0;
}

unsigned template_slots(unsigned index)
{
    switch (index) {
    case VS_ITEMHELP_BIN_INDEX_classTemplate: return 0x003; // slots 0 and 1
    case VS_ITEMHELP_BIN_INDEX_weaponDescTemplate: return 0x3c0; // slots 6 through 9
    case VS_ITEMHELP_BIN_INDEX_gripTemplate: return 0x020; // slot 5
    case VS_ITEMHELP_BIN_INDEX_armorTemplate: return 0x300; // slots 8 and 9
    default: return 0;
    }
}

std::string encode_item_text(const unsigned char* data, unsigned size)
{
    constexpr char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(size * 2);
    for (unsigned i = 0; i < size; ++i) {
        out += hex[data[i] >> 4];
        out += hex[data[i] & 15];
    }
    return out;
}

unsigned hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return 16;
}

void read_item_text(const fs::path& path, const std::string& label, const Json& value,
    char* dest, unsigned capacity, bool name, unsigned slots)
{
    if (value.type != Json::String || value.string.empty() || value.string.size() % 2 ||
        value.string.size() > capacity * 2 || (name && value.string.size() != capacity * 2))
        fail(path, label, name ? "expected a 24-byte hex record" : "expected a 1..96-byte hex string");

    const unsigned size = static_cast<unsigned>(value.string.size() / 2);
    for (unsigned i = 0; i < size; ++i) {
        const unsigned hi = hex_digit(value.string[2 * i]);
        const unsigned lo = hex_digit(value.string[2 * i + 1]);
        if (hi > 15 || lo > 15)
            fail(path, label, "expected lowercase hexadecimal digits");
        dest[i] = static_cast<char>((hi << 4) | lo);
    }
    const unsigned length = text_length(reinterpret_cast<unsigned char*>(dest), size, slots);
    if (!length || (!name && length != size))
        fail(path, label, "expected a complete terminated item string with valid controls");
    std::fill(dest + size, dest + capacity, 0);
}

void apply_items(const fs::path& path, const Json& root, bool complete)
{
    const Json& rows = catalog_fields(path, root, item_table, "fields");
    unsigned applied = 0;
    for (const auto& [key, value] : rows.members) {
        if (rows.get(key.c_str()) != &value)
            fail(path, key, "duplicate field");
        const size_t dot = key.find('.');
        const auto group = key.substr(0, dot);
        const auto id = dot == std::string::npos ? std::string() : key.substr(dot + 1);
        unsigned index = 0;
        if (id.empty() || id.size() > 3 || (id.size() > 1 && id.front() == '0'))
            fail(path, key, "invalid field index");
        for (char c : id) {
            if (c < '0' || c > '9')
                fail(path, key, "invalid field index");
            index = index * 10 + unsigned(c - '0');
        }

        if (group == "name" && index < PC_ITEM_NAME_COUNT) {
            read_item_text(path, key, value, item_names[index], PC_ITEM_NAME_BYTES, true, 0);
        } else if (group == "help" && index < PC_ITEM_HELP_COUNT) {
            read_item_text(path, key, value, item_help[index], PC_ITEM_HELP_BYTES, false, template_slots(index));
        } else if (group == "category-end" && index < category_count) {
            if (value.type != Json::Number || !std::isfinite(value.number) || value.number < 1 ||
                value.number > PC_ITEM_NAME_COUNT || std::floor(value.number) != value.number)
                fail(path, key, "expected an integer in 1..512");
            item_category_ends[index] = static_cast<unsigned>(value.number);
        } else {
            fail(path, key, "unknown item field");
        }
        ++applied;
    }
    if (complete && applied != PC_ITEM_NAME_COUNT + PC_ITEM_HELP_COUNT + category_count)
        fail(path, "fields", "base catalog is missing item fields");
    if (std::adjacent_find(std::begin(item_category_ends), std::end(item_category_ends),
            std::greater_equal<unsigned>()) != std::end(item_category_ends))
        fail(path, "category-end", "category ends must increase strictly");
}

unsigned little_endian(const unsigned char* bytes, unsigned size)
{
    unsigned value = 0;
    for (unsigned i = 0; i < size; ++i)
        value |= unsigned(bytes[i]) << (8 * i);
    return value;
}

void generate_items(const fs::path& path)
{
    unsigned size = 0;
    const std::unique_ptr<unsigned char, decltype(&free)> names(
        pc_import_verified_file("MENU/ITEMNAME.BIN", &size), free);
    if (size != PC_ITEM_NAME_COUNT * PC_ITEM_NAME_BYTES)
        fail(path, "name", "unexpected disc record count");
    Json rows = Json::object();
    for (unsigned i = 0; i < PC_ITEM_NAME_COUNT; ++i)
        rows.set(("name." + std::to_string(i)).c_str(),
            Json::str(encode_item_text(names.get() + i * PC_ITEM_NAME_BYTES, PC_ITEM_NAME_BYTES)));

    const std::unique_ptr<unsigned char, decltype(&free)> help(
        pc_import_verified_file("MENU/ITEMHELP.BIN", &size), free);
    if (size < PC_ITEM_HELP_COUNT * 2u || little_endian(help.get(), 2) != PC_ITEM_HELP_COUNT)
        fail(path, "help", "unexpected disc entry count");
    for (unsigned i = 0; i < PC_ITEM_HELP_COUNT; ++i) {
        const unsigned offset = little_endian(help.get() + i * 2, 2) * 2;
        if (offset < PC_ITEM_HELP_COUNT * 2u || offset >= size)
            fail(path, "help." + std::to_string(i), "disc offset is outside text");
        const unsigned length = text_length(help.get() + offset, std::min<unsigned>(PC_ITEM_HELP_BYTES, size - offset), template_slots(i));
        if (!length)
            fail(path, "help." + std::to_string(i), "invalid disc string");
        rows.set(("help." + std::to_string(i)).c_str(), Json::str(encode_item_text(help.get() + offset, length)));
    }

    const std::unique_ptr<unsigned char, decltype(&free)> battle(
        pc_import_verified_file("BATTLE/BATTLE.PRG", &size), free);
    constexpr unsigned category_offset = 522772;
    if (size < category_offset + category_count * 4)
        fail(path, "category-end", "disc table is truncated");
    for (unsigned i = 0; i < category_count; ++i)
        rows.set(("category-end." + std::to_string(i)).c_str(), Json::num(little_endian(battle.get() + category_offset + i * 4, 4)));

    Json root = Json::object();
    root.set("schema_version", Json::num(1));
    root.set("table", Json::str(item_table));
    root.set("fields", std::move(rows));
    write_catalog(path, prefab::json_write(root));
}
} // namespace

extern "C" void pc_status_catalog_load(void)
{
    try {
        ensure_catalog(table, {source}, generate);
        pc_status_timings result{};
        load_layered(table, [&](const fs::path& label, const Json& root) { apply(label, root, true, result); });
        constexpr const char* sources[] = {source, "BATTLE/BATTLE.PRG"};
        load_numeric("status-rules", "rules", sources, 2, rule_fields());
        load_numeric("break-art-learning", "thresholds", sources, 1, break_art_fields());
        load_numeric("battle-ability-learning", "thresholds", sources, 1, battle_ability_fields());
        pc_item_catalog_load();
        const char* const material_sources[] = {source, "MENU/MENUC.PRG"};
        load_numeric("materials", "fields", material_sources, 2, material_fields());
        load_workshop();
        timings = result;
        loaded = true;
    } catch (const CatalogError& error) {
        stop(error);
    }
}

extern "C" const pc_status_timings* pc_status_catalog_timings(void)
{
    return &timings;
}

void pc_status_catalog_push_lua(lua_State* L)
{
    if (!loaded) {
        lua_pushnil(L);
        return;
    }
    lua_createtable(L, 0, sizeof fields / sizeof *fields);
    for (const auto& field : fields) {
        lua_pushinteger(L, timings.*field.member);
        lua_setfield(L, -2, field.id);
    }
}

extern "C" const pc_status_rules* pc_status_catalog_rules(void)
{
    return &rules;
}

void pc_status_rules_push_lua(lua_State* L)
{
    if (loaded)
        push_numeric(L, rule_fields());
    else
        lua_pushnil(L);
}

extern "C" unsigned short pc_break_art_threshold(unsigned category, unsigned art)
{
    return static_cast<uint16_t>(break_art_learning[category * 4 + art]);
}

void pc_break_art_learning_push_lua(lua_State* L)
{
    if (loaded)
        push_numeric(L, break_art_fields());
    else
        lua_pushnil(L);
}

extern "C" unsigned short pc_battle_ability_threshold(unsigned ability)
{
    return static_cast<uint16_t>(battle_ability_learning[ability]);
}

void pc_battle_ability_learning_push_lua(lua_State* L)
{
    if (loaded)
        push_numeric(L, battle_ability_fields());
    else
        lua_pushnil(L);
}

extern "C" void pc_item_catalog_load(void)
{
    if (items_loaded)
        return;
    if (!pc_asset_source_present())
        return; // Standalone Studio can run without disc content.
    try {
        ensure_catalog(item_table, {"MENU/ITEMNAME.BIN", "MENU/ITEMHELP.BIN", "BATTLE/BATTLE.PRG"}, generate_items);
        load_layered(item_table, [](const fs::path& label, const Json& root) { apply_items(label, root, true); });
    } catch (const CatalogError& error) {
        stop(error);
    }
    items_loaded = true;
}

extern "C" char* pc_item_name_text(int id)
{
    return items_loaded && id >= 0 && id < PC_ITEM_NAME_COUNT ? item_names[id] : empty_item_text;
}

extern "C" char* pc_item_help_text(int index)
{
    return items_loaded && index >= 0 && index < PC_ITEM_HELP_COUNT ? item_help[index] : empty_item_text;
}

extern "C" unsigned pc_item_category_end(unsigned category)
{
    return category < category_count ? item_category_ends[category] : 0;
}

void pc_item_catalog_push_lua(lua_State* L, const char* group)
{
    if (!items_loaded) {
        lua_pushnil(L);
        return;
    }
    const bool names = !strcmp(group, "names");
    const bool help = !strcmp(group, "help");
    const unsigned count = names ? unsigned(PC_ITEM_NAME_COUNT) :
        help ? unsigned(PC_ITEM_HELP_COUNT) : category_count;
    lua_createtable(L, count, 1);
    for (unsigned index = 0; index < count; ++index) {
        if (names || help) {
            const char* text = names ? pc_item_name_text(index) : pc_item_help_text(index);
            char utf8[PC_ITEM_HELP_BYTES * 3 + 1];
            const int len = pc_ui_text_decode(reinterpret_cast<const unsigned char*>(text),
                names ? unsigned(PC_ITEM_NAME_BYTES) : PC_ITEM_HELP_BYTES, utf8, sizeof utf8);
            lua_pushlstring(L, utf8, len);
        } else {
            lua_pushinteger(L, pc_item_category_end(index));
        }
        lua_rawseti(L, -2, index);
    }
}

extern "C" pc_material_modifiers pc_material_stats(unsigned material)
{
    if (material >= material_count)
        return {};
    const auto& modifiers = material_modifiers[material];
    return {static_cast<int32_t>(modifiers[0]), static_cast<int32_t>(modifiers[1]),
        static_cast<int32_t>(modifiers[2])};
}

extern "C" unsigned pc_workshop_material_mask(unsigned workshop)
{
    return workshop < workshop_count ? workshop_masks[workshop] : 0;
}

void pc_material_catalog_push_lua(lua_State* L)
{
    if (loaded)
        push_numeric(L, material_fields());
    else
        lua_pushnil(L);
}

extern "C" void pc_workshop_catalog_load(void)
{
    if (workshop_loaded || !pc_asset_source_present())
        return; // (the game has them from the status catalog; Standalone Studio can run without disc content)
    try {
        load_workshop();
    } catch (const CatalogError& error) {
        stop(error);
    }
}

extern "C" const pc_workshop_result* pc_workshop_template(pc_workshop_kind kind, unsigned id)
{
    if (static_cast<unsigned>(kind) >= PC_WORKSHOP_KIND_COUNT)
        return nullptr;
    const auto& rows = workshop_rows[kind].results;
    return id < rows.size() ? &rows[id] : nullptr;
}

extern "C" int pc_workshop_recipe(pc_workshop_kind kind, int pair, int materials,
    int* result_id, int* material, const pc_workshop_result** result)
{
    if (static_cast<unsigned>(kind) >= PC_WORKSHOP_KIND_COUNT)
        return 0;
    const auto& rows = workshop_rows[kind];
    if (static_cast<unsigned>(pair) >= rows.pairs.size() ||
        static_cast<unsigned>(materials) >= rows.materials.size())
        return 0;
    *result_id = rows.pairs[pair];
    *material = rows.materials[materials];
    *result = &rows.results[*result_id];
    return 1;
}

void pc_workshop_catalog_push_lua(lua_State* L)
{
    if (loaded)
        push_numeric(L, workshop_fields());
    else
        lua_pushnil(L);
}
