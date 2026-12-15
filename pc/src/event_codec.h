// Event script codec (pc/docs/plans/2026-12-15-event-scripts-as-data-design.md, E1): the game's event bytecode as
// named JSON instructions and back, driven by the opcode catalog pc/assets/events/opcodes.json (E0). Nothing here
// is coded per opcode: each argument's bit segments, kind and name table come from the catalog.
//
// Host content loading, not game logic: the game still runs the bytes (E2 compiles each document back to them).
#ifndef ROOD_EVENT_CODEC_H
#define ROOD_EVENT_CODEC_H

#include "light_prefabs.h"

#include <stddef.h>
#include <stdint.h>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace evt {

// Where an argument's bits lie: `bits` bits from bit `shift` of the little-endian `width`-byte value at byte `offset`
// (from the opcode byte), placed at bit `value_shift` of the value.
struct Segment {
    int offset, width, shift, bits, value_shift;
};

struct ArgSpec {
    std::string name, kind, names; // names: the resolver's table kind ("" when the argument has none)
    bool is_signed;
    std::vector<Segment> segments;
    std::vector<std::pair<int, std::string>> values; // enum names
    bool duration;
};

struct OpSpec {
    int code;
    std::string name;
    int length; // bytes, opcode included
    std::vector<ArgSpec> args;
    std::vector<Segment> reserved; // bits no handler reads (value_shift unused)
    std::string track, handler;
};

class Catalog {
public:
    static bool load(const std::string& path, Catalog* out, std::string* error);
    const OpSpec* by_code(int code) const;
    const OpSpec* by_name(std::string_view name) const;

private:
    std::vector<OpSpec> ops_;
    int by_code_[256] = {};                          // index + 1 into ops_, 0 for none
    std::map<std::string, size_t, std::less<>> by_name_; // index into ops_
};

// A whole JSON number within +-2^53 (1e20, NaN and fractions are refused before any cast).
bool integer(const prefab::Json& v, long long* out);

// Names for content numbers (Task 8's resolver). to_name returns the argument's JSON value for a number;
// to_number reads one back. Tests pass identity functions (numbers stay numbers).
struct NameFns {
    std::function<prefab::Json(const std::string& names_kind, long long value)> to_name;
    std::function<bool(const std::string& names_kind, const prefab::Json& v, long long* out, std::string* error)> to_number;
};

// The bytes [0, size) as instructions: {"id": "i%04x" (block_offset + offset), "op": name, <arg>: value...,
// "reserved"?: {"<offset>.<shift>": value}}. Branches hold the target's id; enums their value's name (or the
// number); booleans true/false (or the number when it is neither 0 nor 1); named kinds go through to_name; an op
// named raw_0xNN holds "bytes": [...] (all bytes after the opcode).
bool decode_instructions(const Catalog&, const NameFns&, const uint8_t* bytes, size_t size, int block_offset,
                         prefab::Json* out, std::string* error);
// Lays instructions out in array order, branch distances recomputed from ids (new ids n<k> allowed).
bool encode_instructions(const Catalog&, const NameFns&, const prefab::Json& instructions, std::vector<uint8_t>* out,
                         std::string* error);
// Where the instructions of bytes [0, size) end: after the last instruction that is not followed only by zeros.
// False (with the reason) when an opcode is unknown or runs past the end.
bool instruction_extent(const Catalog&, const uint8_t* bytes, size_t size, int block_offset, size_t* end,
                        std::string* error);

// ---- blocks ----

// evt (EVENT/NNNN.EVT), room (a room's entry script), door (a door script), subroutine (BATTLE.PRG's built-in one).
enum class DocKind { Evt, RoomEntry, Door, Subroutine };

const char* doc_kind_name(DocKind kind); // "evt", "room", "door", "subroutine"

// A whole block as a rood.event-script document: the header (16 bytes: the bytes used, then the offsets of the
// dialogue table, the frame style table and the vibration table, 8 reserved bytes), the instructions (ids count from
// the block's start), the dialogue lines as markup (line-<n>), frame styles 9-15 and vibration patterns 0-7, and
// the layout: the block's size and any bytes between sections beyond the 4-byte alignment the game's own blocks
// use ("gaps": "" none, {"zeros": n}, else hex). A subroutine is instructions only. Tables after VS-NativePort's
// EventScript.cpp decoder (CC0, at 4b7495a7e).
bool import_block(const Catalog&, const NameFns&, DocKind, const std::string& id, const std::string& source,
                  const uint8_t* bytes, size_t size, prefab::Json* doc, std::string* error);
// The document's bytes, padded with zeros to layout.size (or to the content, when that is larger). Fails
// "<id>: <n> bytes, the buffer holds <capacity>" when the content is larger than `capacity`; never truncates.
bool compile_block(const Catalog&, const NameFns&, const prefab::Json& doc, size_t capacity, std::vector<uint8_t>* out,
                   std::string* error);

} // namespace evt

#endif
