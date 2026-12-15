// Event script codec: instructions (see event_codec.h). The catalog's bit segments are read generically; the
// argument kinds that need more than a number are branches (instruction ids), enums (names), booleans and the kinds
// with a name table (NameFns).
#include "event_codec.h"
#include "event_text.h"
#include "lua/sha256.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace evt {

using prefab::Json;

namespace {

std::string format(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
std::string format(const char* fmt, ...)
{
    char buffer[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof buffer, fmt, args);
    va_end(args);
    return buffer;
}

std::string string_of(const Json* v) { return v && v->type == Json::String ? v->string : std::string(); }

uint64_t mask(int bits) { return bits >= 64 ? ~0ull : (1ull << bits) - 1; }

uint64_t little(const uint8_t* b, int width)
{
    uint64_t v = 0;
    for (int i = 0; i < width; i++)
        v |= (uint64_t)b[i] << (8 * i);
    return v;
}

void put_little(uint8_t* b, int width, uint64_t v)
{
    for (int i = 0; i < width; i++)
        b[i] = (uint8_t)(v >> (8 * i));
}

int total_bits(const ArgSpec& a)
{
    int top = 0;
    for (const Segment& s : a.segments)
        top = std::max(top, s.value_shift + s.bits);
    return top;
}

long long read_value(const ArgSpec& a, const uint8_t* ins)
{
    uint64_t raw = 0;
    for (const Segment& s : a.segments)
        raw |= ((little(ins + s.offset, s.width) >> s.shift) & mask(s.bits)) << s.value_shift;
    int bits = total_bits(a);
    if (a.is_signed && bits > 0 && bits < 64 && ((raw >> (bits - 1)) & 1))
        raw |= ~mask(bits);
    return (long long)raw;
}

void write_field(const Segment& s, uint8_t* ins, uint64_t part)
{
    uint64_t field = little(ins + s.offset, s.width);
    field &= ~(mask(s.bits) << s.shift);
    field |= (part & mask(s.bits)) << s.shift;
    put_little(ins + s.offset, s.width, field);
}

// Writes v; false when reading the field back does not give v (it does not fit).
bool write_value(const ArgSpec& a, uint8_t* ins, long long v)
{
    for (const Segment& s : a.segments)
        write_field(s, ins, (uint64_t)v >> s.value_shift);
    return read_value(a, ins) == v;
}

std::string id_of(int offset) { return format("i%04x", offset); }

// An integer in [lo, hi].
bool integer_in(const Json* v, long long lo, long long hi, long long* out)
{
    long long n = 0;
    if (!v || !integer(*v, &n) || n < lo || n > hi)
        return false;
    *out = n;
    return true;
}

// A segment of an instruction `length` bytes long: offset 1.., width 1..8 inside it, 1.. bits inside the width,
// the value's bits below 64.
bool segment_of(const Json& s, int length, bool value_shift, Segment* out)
{
    long long offset = 0, width = 0, shift = 0, bits = 0, vs = 0;
    if (s.type != Json::Object || !integer_in(s.get("offset"), 1, 255, &offset) ||
        !integer_in(s.get("width"), 1, 8, &width) || !integer_in(s.get("shift"), 0, 63, &shift) ||
        !integer_in(s.get("bits"), 1, 64, &bits) || shift + bits > 8 * width || offset + width > length ||
        (value_shift && (!integer_in(s.get("value_shift"), 0, 63, &vs) || vs + bits > 64)))
        return false;
    *out = { (int)offset, (int)width, (int)shift, (int)bits, (int)vs };
    return true;
}

} // namespace

bool integer(const Json& v, long long* out)
{
    const double limit = 9007199254740992.0;
    if (v.type != Json::Number || !(v.number >= -limit && v.number <= limit) || v.number != (double)(long long)v.number)
        return false;
    *out = (long long)v.number;
    return true;
}

// ---- the catalog ----

bool Catalog::load(const std::string& path, Catalog* out, std::string* error)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        *error = path + ": cannot read";
        return false;
    }
    std::stringstream text;
    text << f.rdbuf();
    Json j;
    std::string why;
    if (!prefab::json_parse(text.str().c_str(), j, &why)) {
        *error = path + ": " + why;
        return false;
    }
    const Json* ops = j.get("opcodes");
    if (string_of(j.get("schema")) != "rood.event-opcodes" || !ops || ops->type != Json::Array) {
        *error = path + ": not a rood.event-opcodes catalog";
        return false;
    }
    Catalog c;
    for (const Json& o : ops->items) {
        OpSpec op;
        const std::string code = string_of(o.get("code"));
        long long length = 0;
        op.name = string_of(o.get("name"));
        op.track = string_of(o.get("track"));
        op.handler = string_of(o.get("handler"));
        bool hex = code.size() == 4 && code[0] == '0' && code[1] == 'x' && isxdigit((unsigned char)code[2]) &&
                   isxdigit((unsigned char)code[3]);
        op.code = hex ? (int)strtol(code.c_str() + 2, nullptr, 16) : -1;
        const std::string where = path + ": opcode " + (code.empty() ? std::string("(no code)") : code) + " " + op.name;
        if (!hex || o.type != Json::Object) {
            *error = where + ": needs a code 0x00..0xff";
            return false;
        }
        if (op.name.empty() || c.by_code_[op.code] || c.by_name_.count(op.name)) {
            *error = where + ": a name and a code each opcode has alone";
            return false;
        }
        if (!integer_in(o.get("length"), 0, 255, &length)) { // 0: unsized, never in a script
            *error = where + ": needs a length 0..255";
            return false;
        }
        op.length = (int)length;
        const Json* args = o.get("args");
        const Json* reserved = o.get("reserved");
        if ((args && args->type != Json::Array) || (reserved && reserved->type != Json::Array)) {
            *error = where + ": args and reserved are lists";
            return false;
        }
        if (args)
            for (const Json& a : args->items) {
                ArgSpec arg;
                arg.name = string_of(a.get("name"));
                arg.kind = string_of(a.get("kind"));
                arg.names = string_of(a.get("names"));
                const Json* sign = a.get("signed");
                arg.is_signed = sign && sign->boolean;
                const Json* duration = a.get("duration");
                arg.duration = duration && duration->boolean;
                const Json* segs = a.get("segments");
                const Json* values = a.get("values");
                if (arg.name.empty() || arg.kind.empty() || !segs || segs->type != Json::Array || segs->items.empty() ||
                    (values && values->type != Json::Object)) {
                    *error = where + "." + arg.name + ": needs a name, a kind and segments";
                    return false;
                }
                for (const Json& sj : segs->items) {
                    Segment seg;
                    if (!segment_of(sj, op.length, true, &seg)) {
                        *error = where + "." + arg.name + ": a segment lies outside the instruction or its width";
                        return false;
                    }
                    arg.segments.push_back(seg);
                }
                if (values)
                    for (const auto& kv : values->members) {
                        char* end = nullptr;
                        long v = strtol(kv.first.c_str(), &end, 10);
                        if (kv.first.empty() || *end || kv.second.type != Json::String) {
                            *error = where + "." + arg.name + ": enum value " + kv.first;
                            return false;
                        }
                        arg.values.emplace_back((int)v, kv.second.string);
                    }
                op.args.push_back(std::move(arg));
            }
        if (reserved)
            for (const Json& sj : reserved->items) {
                Segment seg;
                if (!segment_of(sj, op.length, false, &seg)) {
                    *error = where + ": reserved bits lie outside the instruction or their width";
                    return false;
                }
                op.reserved.push_back(seg);
            }
        c.ops_.push_back(std::move(op));
        c.by_code_[c.ops_.back().code] = (int)c.ops_.size();
        c.by_name_[c.ops_.back().name] = c.ops_.size() - 1;
    }
    *out = std::move(c);
    return true;
}

const OpSpec* Catalog::by_code(int code) const
{
    return code >= 0 && code < 256 && by_code_[code] ? &ops_[by_code_[code] - 1] : nullptr;
}

const OpSpec* Catalog::by_name(std::string_view name) const
{
    auto it = by_name_.find(name);
    return it == by_name_.end() ? nullptr : &ops_[it->second];
}

// ---- instructions ----

static bool is_raw(const OpSpec& op) { return op.name.rfind("raw_", 0) == 0; }

bool instruction_extent(const Catalog& catalog, const uint8_t* bytes, size_t size, int block_offset, size_t* end,
                        std::string* error)
{
    size_t p = 0;
    for (;;) {
        size_t q = p;
        while (q < size && bytes[q] == 0)
            q++;
        if (q == size)
            break; // only zeros remain
        const OpSpec* op = catalog.by_code(bytes[p]);
        if (!op || op->length <= 0) {
            *error = format("0x%04x: 0x%02x is not an operation", block_offset + (int)p, bytes[p]);
            return false;
        }
        if (p + op->length > size) {
            *error = format("0x%04x: %s needs %d bytes, %d remain", block_offset + (int)p, op->name.c_str(), op->length,
                            (int)(size - p));
            return false;
        }
        p += op->length;
    }
    *end = p;
    return true;
}

bool decode_instructions(const Catalog& catalog, const NameFns& names, const uint8_t* bytes, size_t size,
                         int block_offset, Json* out, std::string* error)
{
    std::vector<size_t> starts;
    std::set<size_t> start_set;
    for (size_t p = 0; p < size;) {
        const OpSpec* op = catalog.by_code(bytes[p]);
        if (!op || op->length <= 0) {
            *error = format("0x%04x: 0x%02x is not an operation", block_offset + (int)p, bytes[p]);
            return false;
        }
        if (p + op->length > size) {
            *error = format("0x%04x: %s needs %d bytes, %d remain", block_offset + (int)p, op->name.c_str(), op->length,
                            (int)(size - p));
            return false;
        }
        starts.push_back(p);
        start_set.insert(p);
        p += op->length;
    }
    Json list = Json::array();
    for (size_t start : starts) {
        const uint8_t* ins = bytes + start;
        const OpSpec& op = *catalog.by_code(ins[0]);
        const std::string id = id_of(block_offset + (int)start);
        Json j = Json::object();
        j.set("id", Json::str(id));
        j.set("op", Json::str(op.name));
        if (is_raw(op)) {
            Json raw = Json::array();
            for (int i = 1; i < op.length; i++)
                raw.items.push_back(Json::num(ins[i]));
            j.set("bytes", raw);
        }
        for (const ArgSpec& a : op.args) {
            long long v = read_value(a, ins);
            Json value;
            if (a.kind == "branch" || a.kind == "branch_back") {
                long long to = (long long)start + (a.kind == "branch" ? v : -v);
                if (to < 0 || !start_set.count((size_t)to)) {
                    *error = format("%s: branch to 0x%04x is not an instruction", id.c_str(), block_offset + (int)to);
                    return false;
                }
                value = Json::str(id_of(block_offset + (int)to));
            } else if (a.kind == "enum") {
                value = Json::num((double)v);
                for (const auto& e : a.values)
                    if (e.first == v)
                        value = Json::str(e.second);
            } else if (a.kind == "boolean" && (v == 0 || v == 1)) {
                value = Json::boolean_(v != 0);
            } else if (!a.names.empty() && names.to_name) {
                value = names.to_name(a.names, v);
            } else {
                value = Json::num((double)v);
            }
            j.set(a.name.c_str(), value);
        }
        Json reserved = Json::object();
        for (const Segment& s : op.reserved) {
            uint64_t v = (little(ins + s.offset, s.width) >> s.shift) & mask(s.bits);
            if (v)
                reserved.set(format("%d.%d", s.offset, s.shift).c_str(), Json::num((double)v));
        }
        if (!reserved.members.empty())
            j.set("reserved", reserved);
        list.items.push_back(std::move(j));
    }
    *out = std::move(list);
    return true;
}

bool encode_instructions(const Catalog& catalog, const NameFns& names, const Json& instructions,
                         std::vector<uint8_t>* out, std::string* error)
{
    if (instructions.type != Json::Array) {
        *error = "instructions: not an array";
        return false;
    }
    // Lay out: each instruction's offset, by id.
    std::vector<const OpSpec*> ops;
    std::vector<size_t> starts;
    std::map<std::string, size_t> at;
    size_t size = 0;
    for (size_t i = 0; i < instructions.items.size(); i++) {
        const Json& j = instructions.items[i];
        std::string id = string_of(j.get("id"));
        if (id.empty())
            id = format("#%d", (int)i);
        const OpSpec* op = catalog.by_name(string_of(j.get("op")));
        if (!op) {
            *error = id + ": unknown op " + string_of(j.get("op"));
            return false;
        }
        if (!at.emplace(id, size).second) {
            *error = id + ": two instructions have this id";
            return false;
        }
        ops.push_back(op);
        starts.push_back(size);
        size += op->length;
    }
    std::vector<uint8_t> bytes(size, 0);
    for (size_t i = 0; i < instructions.items.size(); i++) {
        const Json& j = instructions.items[i];
        const OpSpec& op = *ops[i];
        std::string id = string_of(j.get("id"));
        if (id.empty())
            id = format("#%d", (int)i);
        uint8_t* ins = bytes.data() + starts[i];
        ins[0] = (uint8_t)op.code;
        for (const auto& kv : j.members) {
            const std::string& key = kv.first;
            bool known = key == "id" || key == "op" || key == "reserved" || (key == "bytes" && is_raw(op));
            for (const ArgSpec& a : op.args)
                known = known || a.name == key;
            if (!known) {
                *error = id + ": " + op.name + " has no argument " + key;
                return false;
            }
        }
        if (is_raw(op)) {
            const Json* raw = j.get("bytes");
            if (!raw || raw->type != Json::Array || (int)raw->items.size() != op.length - 1) {
                *error = format("%s.bytes: %s needs %d bytes", id.c_str(), op.name.c_str(), op.length - 1);
                return false;
            }
            for (int k = 1; k < op.length; k++) {
                long long b = 0;
                if (!integer(raw->items[k - 1], &b) || b < 0 || b > 255) {
                    *error = format("%s.bytes: entry %d is not a byte", id.c_str(), k - 1);
                    return false;
                }
                ins[k] = (uint8_t)b;
            }
        }
        for (const ArgSpec& a : op.args) {
            const std::string where = id + "." + a.name;
            const Json* v = j.get(a.name.c_str());
            if (!v) {
                *error = where + ": missing";
                return false;
            }
            long long n = 0;
            if (a.kind == "branch" || a.kind == "branch_back") {
                auto it = at.find(string_of(v));
                if (it == at.end()) {
                    *error = where + ": no instruction " + (v->type == Json::String ? v->string : std::string("(not an id)"));
                    return false;
                }
                long long from = (long long)starts[i], to = (long long)it->second;
                n = a.kind == "branch" ? to - from : from - to;
            } else if (v->type == Json::String && a.kind == "enum") {
                bool found = false;
                for (const auto& e : a.values)
                    if (e.second == v->string) {
                        n = e.first;
                        found = true;
                    }
                if (!found) {
                    *error = where + ": no value named " + v->string;
                    return false;
                }
            } else if (v->type == Json::Bool && a.kind == "boolean") {
                n = v->boolean ? 1 : 0;
            } else if (!a.names.empty() && names.to_number && v->type != Json::Number) {
                std::string why;
                if (!names.to_number(a.names, *v, &n, &why)) {
                    *error = where + ": " + why;
                    return false;
                }
            } else if (!integer(*v, &n)) {
                *error = where + ": not an integer";
                return false;
            }
            if (!write_value(a, ins, n)) {
                *error = where + ": " + std::to_string(n) + " does not fit " + std::to_string(total_bits(a)) + " bits";
                return false;
            }
        }
        if (const Json* reserved = j.get("reserved")) {
            for (const auto& kv : reserved->members) {
                const Segment* seg = nullptr;
                for (const Segment& s : op.reserved)
                    if (format("%d.%d", s.offset, s.shift) == kv.first)
                        seg = &s;
                long long n = 0;
                if (!seg || !integer(kv.second, &n) || n < 0 || (uint64_t)n > mask(seg->bits)) {
                    *error = id + ".reserved." + kv.first + ": not reserved bits of " + op.name + " or out of range";
                    return false;
                }
                write_field(*seg, ins, (uint64_t)n);
            }
        }
    }
    *out = std::move(bytes);
    return true;
}

// ---- blocks ----

const char* doc_kind_name(DocKind kind)
{
    switch (kind) {
    case DocKind::Evt: return "evt";
    case DocKind::RoomEntry: return "room";
    case DocKind::Door: return "door";
    case DocKind::Subroutine: return "subroutine";
    }
    return "?";
}

namespace {

constexpr size_t kHeader = 16;
constexpr size_t kTable = 16; // eight halfword offsets
constexpr int kFirstFrameStyle = 9, kLastFrameStyle = 15, kVibrations = 8;
const uint8_t kVibrationHeader[8] = { 1, 0, 0, 0, 8, 0, 0, 0 };

size_t half(const uint8_t* b, size_t at) { return b[at] | (b[at + 1] << 8); }
void put_half(std::vector<uint8_t>& b, size_t at, size_t v)
{
    b[at] = (uint8_t)v;
    b[at + 1] = (uint8_t)(v >> 8);
}
size_t align4(size_t n) { return (n + 3) & ~(size_t)3; }
void pad4(std::vector<uint8_t>& b) { b.resize(align4(b.size()), 0); }

std::string hex(const uint8_t* b, size_t n)
{
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < n; i++) {
        out += digits[b[i] >> 4];
        out += digits[b[i] & 15];
    }
    return out;
}

bool unhex(const std::string& text, std::vector<uint8_t>* out)
{
    if (text.size() % 2)
        return false;
    for (size_t i = 0; i < text.size(); i += 2) {
        char pair[3] = { text[i], text[i + 1], 0 };
        char* end = nullptr;
        long v = strtol(pair, &end, 16);
        if (*end || !isxdigit((unsigned char)text[i]) || !isxdigit((unsigned char)text[i + 1]))
            return false;
        out->push_back((uint8_t)v);
    }
    return true;
}

// The bytes [from, to) between two sections: "" when they are the zeros that 4-align `from` up to `to`.
Json gap_of(const uint8_t* b, size_t from, size_t to)
{
    bool zeros = true;
    for (size_t i = from; i < to; i++)
        zeros = zeros && b[i] == 0;
    if (zeros && to == align4(from))
        return Json::str("");
    if (zeros) {
        Json z = Json::object();
        z.set("zeros", Json::num((double)(to - from)));
        return z;
    }
    return Json::str(hex(b + from, to - from));
}

// Appends a gap, then 4-aligns.
// Appends a gap's bytes: "" none, {"zeros": n} with 0 <= n <= capacity, or hex.
bool append_gap(std::vector<uint8_t>& b, const Json* gap, size_t capacity, const std::string& where, std::string* error)
{
    long long zeros = 0;
    if (!gap)
        return true;
    if (gap->type == Json::Object) {
        if (gap->members.size() != 1 || !integer_in(gap->get("zeros"), 0, (long long)capacity, &zeros)) {
            *error = where + ": {\"zeros\": n} needs 0 <= n <= " + std::to_string(capacity);
            return false;
        }
        b.resize(b.size() + (size_t)zeros, 0);
        return true;
    }
    if (gap->type != Json::String || !unhex(gap->string, &b)) {
        *error = where + ": not a gap (\"\", {\"zeros\": n} or hex)";
        return false;
    }
    return true;
}

// Appends a gap, then 4-aligns.
bool put_gap(std::vector<uint8_t>& b, const Json* gap, size_t capacity, const std::string& where, std::string* error)
{
    if (!append_gap(b, gap, capacity, where, error))
        return false;
    pad4(b);
    return true;
}

Json byte_array(const uint8_t* b, size_t n)
{
    Json a = Json::array();
    for (size_t i = 0; i < n; i++)
        a.items.push_back(Json::num(b[i]));
    return a;
}

// A frame shape (Menu/TextBoxFrames): counts, part records, vertices, then the base faces and each part's faces.
bool decode_frame(const uint8_t* b, size_t size, Json* out, size_t* used)
{
    if (size < 4)
        return false;
    size_t vertices = b[0], parts = b[1], faces = b[3];
    size_t vertex_at = (parts + 1) * 4, face_at = vertex_at + vertices * 2;
    if (face_at > size)
        return false;
    std::vector<size_t> part_faces;
    for (size_t i = 0; i < parts; i++) {
        part_faces.push_back(b[(i + 1) * 4 + 3]);
        faces += part_faces.back();
    }
    if (face_at + faces * 4 > size)
        return false;
    Json shape = Json::object();
    shape.set("base_vertices", Json::num(b[2]));
    Json vs = Json::array();
    for (size_t i = 0; i < vertices; i++)
        vs.items.push_back(byte_array(b + vertex_at + i * 2, 2));
    shape.set("vertices", vs);
    size_t at = face_at;
    auto read_faces = [&](size_t count) {
        Json fs = Json::array();
        for (size_t i = 0; i < count; i++, at += 4)
            fs.items.push_back(byte_array(b + at, 4));
        return fs;
    };
    shape.set("faces", read_faces(b[3]));
    Json ps = Json::array();
    for (size_t i = 0; i < parts; i++) {
        const uint8_t* r = b + (i + 1) * 4;
        Json part = Json::object();
        part.set("start_edge", Json::num(r[0]));
        part.set("resume_edge", Json::num(r[1]));
        part.set("vertex_count", Json::num(r[2]));
        part.set("faces", read_faces(part_faces[i]));
        ps.items.push_back(part);
    }
    shape.set("parts", ps);
    *out = shape;
    *used = at;
    return true;
}

bool put_bytes(std::vector<uint8_t>& b, const Json* list, size_t n, const std::string& where, std::string* error)
{
    if (!list || list->type != Json::Array || list->items.size() != n) {
        *error = where + ": needs " + std::to_string(n) + " numbers";
        return false;
    }
    for (const Json& v : list->items) {
        long long x = 0;
        if (!integer(v, &x) || x < 0 || x > 255) {
            *error = where + ": not a byte";
            return false;
        }
        b.push_back((uint8_t)x);
    }
    return true;
}

bool byte_field(const Json& o, const char* key, const std::string& where, uint8_t* out, std::string* error)
{
    long long x = 0;
    const Json* v = o.get(key);
    if (!v || !integer(*v, &x) || x < 0 || x > 255) {
        *error = where + "." + key + ": not a byte";
        return false;
    }
    *out = (uint8_t)x;
    return true;
}

bool encode_frame(std::vector<uint8_t>& b, const Json& shape, const std::string& where, std::string* error)
{
    const Json* vertices = shape.get("vertices");
    const Json* faces = shape.get("faces");
    const Json* parts = shape.get("parts");
    uint8_t base = 0;
    if (!vertices || vertices->type != Json::Array || !faces || faces->type != Json::Array ||
        (parts && parts->type != Json::Array) || !byte_field(shape, "base_vertices", where, &base, error)) {
        if (error->empty())
            *error = where + ": needs vertices, faces and base_vertices";
        return false;
    }
    size_t nparts = parts ? parts->items.size() : 0;
    if (vertices->items.size() > 255 || faces->items.size() > 255 || nparts > 255) {
        *error = where + ": at most 255 vertices, faces and parts";
        return false;
    }
    b.push_back((uint8_t)vertices->items.size());
    b.push_back((uint8_t)nparts);
    b.push_back(base);
    b.push_back((uint8_t)faces->items.size());
    for (size_t i = 0; i < nparts; i++) {
        const Json& part = parts->items[i];
        const std::string at = where + ".parts[" + std::to_string(i) + "]";
        uint8_t start = 0, resume = 0, count = 0;
        const Json* pf = part.get("faces");
        if (!byte_field(part, "start_edge", at, &start, error) || !byte_field(part, "resume_edge", at, &resume, error) ||
            !byte_field(part, "vertex_count", at, &count, error))
            return false;
        if (!pf || pf->type != Json::Array || pf->items.size() > 255) {
            *error = at + ".faces: not a list";
            return false;
        }
        for (uint8_t x : { start, resume, count, (uint8_t)pf->items.size() })
            b.push_back(x);
    }
    for (const Json& v : vertices->items)
        if (!put_bytes(b, &v, 2, where + ".vertices", error))
            return false;
    for (const Json& f : faces->items)
        if (!put_bytes(b, &f, 4, where + ".faces", error))
            return false;
    for (size_t i = 0; i < nparts; i++)
        for (const Json& f : parts->items[i].get("faces")->items)
            if (!put_bytes(b, &f, 4, where + ".parts.faces", error))
                return false;
    return true;
}

// A motor's envelope: (frames, level) steps up to a step with 0 frames, whose level is the end level.
bool decode_envelope(const uint8_t* p, size_t size, size_t at, Json* out, size_t* end)
{
    Json steps = Json::array();
    for (;; at += 2) {
        if (at + 2 > size)
            return false;
        if (p[at] == 0)
            break;
        Json step = Json::object();
        step.set("frames", Json::num(p[at]));
        step.set("level", Json::num(p[at + 1]));
        steps.items.push_back(step);
    }
    Json env = Json::object();
    env.set("steps", steps);
    env.set("end_level", Json::num(p[at + 1]));
    *out = env;
    *end = at + 2;
    return true;
}

bool encode_envelope(std::vector<uint8_t>& b, const Json* env, const std::string& where, std::string* error)
{
    const Json* steps = env ? env->get("steps") : nullptr;
    uint8_t end = 0;
    if (!steps || steps->type != Json::Array || !byte_field(*env, "end_level", where, &end, error)) {
        if (error->empty())
            *error = where + ": needs steps and end_level";
        return false;
    }
    for (const Json& step : steps->items) {
        uint8_t frames = 0, level = 0;
        if (!byte_field(step, "frames", where + ".steps", &frames, error) ||
            !byte_field(step, "level", where + ".steps", &level, error))
            return false;
        if (!frames) {
            *error = where + ".steps: a step needs at least 1 frame";
            return false;
        }
        b.push_back(frames);
        b.push_back(level);
    }
    b.push_back(0);
    b.push_back(end);
    return true;
}

// The offset table at `table` (eight halfwords from the table's start, 0 for none), each inside [table + 16, limit).
bool table_entries(const uint8_t* b, size_t table, size_t limit, size_t* entries, const std::string& where,
                   std::string* error)
{
    for (int i = 0; i < 8; i++) {
        size_t off = half(b, table + 2 * i);
        if (off && (off < kTable || table + off >= limit)) {
            *error = where + " entry " + std::to_string(i) + " points outside its section";
            return false;
        }
        entries[i] = off ? table + off : 0;
    }
    return true;
}

// Dialogue is addressed by line id (text stays addressable by key): an argument of kind "text" holds the id of a line
// of the document's script.text, and the bytes hold its index.
bool lines_to_ids(const Catalog& catalog, Json* instructions, const Json* text, std::string* error)
{
    const size_t count = text ? text->items.size() : 0;
    for (Json& ins : instructions->items) {
        const OpSpec* op = catalog.by_name(string_of(ins.get("op")));
        for (const ArgSpec& a : op ? op->args : std::vector<ArgSpec>()) {
            Json* v = ins.get(a.name.c_str());
            if (a.kind != "text" || !v)
                continue;
            long long n = -1;
            if (!integer(*v, &n) || n < 0 || (size_t)n >= count) {
                *error = string_of(ins.get("id")) + "." + a.name + ": line " + std::to_string(n) + " of " +
                         std::to_string(count) + " is not in the dialogue table";
                return false;
            }
            *v = Json::str(string_of(text->items[(size_t)n].get("id")));
        }
    }
    return true;
}

// The lines' index by id; false for a repeated, missing or non-string id. `where` names the document.
bool line_index(const Json* text, const std::string& where, std::map<std::string, int>* index, std::string* error)
{
    if (!text)
        return true;
    if (text->type != Json::Array) {
        *error = where + ".script.text: not a list";
        return false;
    }
    for (size_t i = 0; i < text->items.size(); i++) {
        const Json& line = text->items[i];
        const Json* lid = line.get("id");
        const Json* markup = line.get("markup");
        const std::string at = where + ".script.text[" + std::to_string(i) + "]";
        if (line.type != Json::Object || !lid || lid->type != Json::String || lid->string.empty() || !markup ||
            markup->type != Json::String) {
            *error = at + ": a line is {\"id\": string, \"markup\": string}";
            return false;
        }
        if (!index->emplace(lid->string, (int)i).second) {
            *error = at + ": two lines have the id " + lid->string;
            return false;
        }
    }
    return true;
}

bool ids_to_lines(const Catalog& catalog, Json* instructions, const std::map<std::string, int>& index,
                  std::string* error)
{
    if (instructions->type != Json::Array)
        return true; // encode_instructions says so
    for (Json& ins : instructions->items) {
        const OpSpec* op = catalog.by_name(string_of(ins.get("op")));
        for (const ArgSpec& a : op ? op->args : std::vector<ArgSpec>()) {
            Json* v = ins.get(a.name.c_str());
            if (a.kind != "text" || !v)
                continue;
            auto it = v->type == Json::String ? index.find(v->string) : index.end();
            if (it == index.end()) {
                *error = string_of(ins.get("id")) + "." + a.name + ": no line " +
                         (v->type == Json::String ? v->string : std::string("(a line id is a string)"));
                return false;
            }
            *v = Json::num(it->second);
        }
    }
    return true;
}

// A table's key: a decimal number lo..hi written plainly ("9", not "09" or "+9").
bool table_key(const std::string& key, int lo, int hi, int* out)
{
    char* end = nullptr;
    long v = strtol(key.c_str(), &end, 10);
    if (key.empty() || *end || v < lo || v > hi || std::to_string(v) != key)
        return false;
    *out = (int)v;
    return true;
}

} // namespace

bool import_block(const Catalog& catalog, const NameFns& names, DocKind kind, const std::string& id,
                  const std::string& source, const uint8_t* b, size_t size, Json* doc, std::string* error)
{
    const std::string where = id;
    Json out = Json::object();
    out.set("schema", Json::str("rood.event-script"));
    out.set("schema_version", Json::num(1));
    out.set("id", Json::str(id));
    out.set("kind", Json::str(doc_kind_name(kind)));
    out.set("source", Json::str(source));
    out.set("source_sha256", Json::str(rl::sha256_hex(b, size)));
    Json script = Json::object();
    Json gaps = Json::object();
    std::string why;
    if (kind == DocKind::Subroutine) {
        size_t end = 0;
        Json ins;
        if (!instruction_extent(catalog, b, size, 0, &end, &why) ||
            !decode_instructions(catalog, names, b, end, 0, &ins, &why)) {
            *error = where + ": " + why;
            return false;
        }
        script.set("instructions", ins);
        bool zeros = true;
        for (size_t i = end; i < size; i++)
            zeros = zeros && b[i] == 0;
        gaps.set("after_instructions", zeros ? Json::str("") : Json::str(hex(b + end, size - end)));
    } else {
        if (size < kHeader) {
            *error = where + ": no script header";
            return false;
        }
        const size_t used = half(b, 0), dia = half(b, 2), fr = half(b, 4), vib = half(b, 6);
        if (dia < kHeader || fr < dia || vib < fr + kTable || used < vib + kTable || used > size) {
            *error = where + ": the header's offsets (" + std::to_string(used) + ", " + std::to_string(dia) + ", " +
                     std::to_string(fr) + ", " + std::to_string(vib) + ") are out of order";
            return false;
        }
        Json header = Json::object();
        header.set("reserved", Json::str(hex(b + 8, 8)));
        out.set("header", header);
        // Instructions.
        size_t end = 0;
        Json ins;
        if (!instruction_extent(catalog, b + kHeader, dia - kHeader, (int)kHeader, &end, &why) ||
            !decode_instructions(catalog, names, b + kHeader, end, (int)kHeader, &ins, &why)) {
            *error = where + ": " + why;
            return false;
        }
        script.set("instructions", ins);
        gaps.set("after_instructions", gap_of(b, kHeader + end, dia));
        // Dialogue: a table of halfword offsets (in halfwords from the table), each line 0xE7-ended and 2-aligned
        // with 0xEB.
        Json text = Json::array();
        size_t text_end = dia;
        if (dia != fr) {
            const size_t count = half(b, dia);
            if (count == 0 || dia + count * 2 > fr) {
                *error = where + ": the dialogue table lists " + std::to_string(count) + " lines in " +
                         std::to_string(fr - dia) + " bytes";
                return false;
            }
            std::vector<size_t> starts;
            for (size_t i = 0; i < count; i++)
                starts.push_back(dia + half(b, dia + 2 * i) * 2);
            for (size_t i = 0; i < count; i++) {
                size_t stop = fr;
                for (size_t other : starts)
                    if (other > starts[i] && other < stop)
                        stop = other;
                if (starts[i] < dia + count * 2 || starts[i] >= fr) {
                    *error = where + ": dialogue line " + std::to_string(i) + " starts outside its table";
                    return false;
                }
                size_t n = 0;
                std::string markup;
                if (!text_to_markup(b + starts[i], stop - starts[i], &markup, &n)) {
                    *error = where + ": dialogue line " + std::to_string(i) + " has no terminator before " +
                             (stop == fr ? std::string("the frame-style table") : "the next line");
                    return false;
                }
                Json line = Json::object();
                line.set("id", Json::str("line-" + std::to_string(i)));
                line.set("markup", Json::str(markup));
                text.items.push_back(line);
                size_t line_end = starts[i] + n;
                if ((line_end - dia) % 2 && line_end < stop && b[line_end] == 0xEB)
                    line_end++;
                text_end = std::max(text_end, line_end);
            }
        }
        script.set("text", text);
        gaps.set("after_text", gap_of(b, text_end, fr));
        // Frame styles 9-15: entries 1-7 of the table at fr.
        size_t entries[8];
        if (!table_entries(b, fr, vib, entries, where + ": frame style", error))
            return false;
        Json styles = Json::object();
        size_t frames_end = fr + kTable;
        for (int style = kFirstFrameStyle; style <= kLastFrameStyle; style++) {
            size_t at = entries[style - 8];
            if (!at)
                continue;
            Json shape;
            size_t n = 0;
            if (!decode_frame(b + at, vib - at, &shape, &n)) {
                *error = where + ": frame style " + std::to_string(style) + " is truncated";
                return false;
            }
            styles.set(std::to_string(style).c_str(), shape);
            frames_end = std::max(frames_end, at + n);
        }
        if (entries[0]) {
            *error = where + ": frame style table entry 0 is set";
            return false;
        }
        script.set("frame_styles", styles);
        gaps.set("after_frame_styles", gap_of(b, frames_end, vib));
        // Vibration patterns 0-7: an 8-byte header the player skips, the large motor's start, the small motor from 1.
        if (!table_entries(b, vib, used, entries, where + ": vibration", error))
            return false;
        Json vibrations = Json::object();
        size_t vib_end = vib + kTable;
        for (int slot = 0; slot < kVibrations; slot++) {
            size_t at = entries[slot];
            if (!at)
                continue;
            const std::string here = where + ": vibration " + std::to_string(slot);
            if (at + 9 > used) {
                *error = here + " is truncated";
                return false;
            }
            const uint8_t* p = b + at + 8;
            size_t limit = used - at - 8, small_end = 0, large_end = 0;
            Json small, large;
            if (!decode_envelope(p, limit, 1, &small, &small_end) || !decode_envelope(p, limit, p[0], &large, &large_end) ||
                p[0] != small_end) {
                *error = here + " does not decode (its motors overlap or run past the block)";
                return false;
            }
            Json v = Json::object();
            v.set("header", Json::str(hex(b + at, 8)));
            v.set("small_motor", small);
            v.set("large_motor", large);
            // A few of the game's patterns fill their 4-byte alignment with a non-zero byte: kept as "pad".
            size_t pattern_end = at + 8 + large_end, aligned = std::min(align4(pattern_end), used);
            bool zeros = true;
            for (size_t i = pattern_end; i < aligned; i++)
                zeros = zeros && b[i] == 0;
            if (!zeros) {
                v.set("pad", Json::str(hex(b + pattern_end, aligned - pattern_end)));
                pattern_end = aligned;
            }
            vibrations.set(std::to_string(slot).c_str(), v);
            vib_end = std::max(vib_end, pattern_end);
        }
        script.set("vibrations", vibrations);
        gaps.set("after_vibrations", gap_of(b, vib_end, used));
        for (size_t i = used; i < size; i++)
            if (b[i]) {
                *error = where + ": byte " + std::to_string(i) + " after the block's used size is not zero";
                return false;
            }
    }
    if (!lines_to_ids(catalog, script.get("instructions"), script.get("text"), &why)) {
        *error = where + ": " + why;
        return false;
    }
    out.set("script", script);
    Json layout = Json::object();
    layout.set("size", Json::num((double)size));
    layout.set("gaps", gaps);
    out.set("layout", layout);
    *doc = std::move(out);
    return true;
}

bool compile_block(const Catalog& catalog, const NameFns& names, const Json& doc, size_t capacity,
                   std::vector<uint8_t>* out, std::string* error)
{
    const std::string id = string_of(doc.get("id"));
    const std::string kind = string_of(doc.get("kind"));
    const Json* script = doc.get("script");
    const Json* layout = doc.get("layout");
    const Json* gaps = layout ? layout->get("gaps") : nullptr;
    if (string_of(doc.get("schema")) != "rood.event-script" || !script || !layout || script->type != Json::Object ||
        layout->type != Json::Object) {
        *error = id + ": not a rood.event-script document (script and layout are objects)";
        return false;
    }
    if (gaps && gaps->type != Json::Object) {
        *error = id + ".layout.gaps: not an object";
        return false;
    }
    // Sections are the right type or refused, never skipped.
    const Json* header = doc.get("header");
    const Json* frame_styles = script->get("frame_styles");
    const Json* vibrations = script->get("vibrations");
    if (kind == "subroutine") {
        for (const char* section : { "text", "frame_styles", "vibrations" })
            if (script->get(section)) {
                *error = id + ".script." + section + ": a subroutine has none";
                return false;
            }
        if (header) {
            *error = id + ".header: a subroutine has none";
            return false;
        }
    }
    if (header && (header->type != Json::Object || header->members.size() != 1 || !header->get("reserved"))) {
        *error = id + ".header: is {\"reserved\": hex}";
        return false;
    }
    if (frame_styles && frame_styles->type != Json::Object) {
        *error = id + ".script.frame_styles: not an object";
        return false;
    }
    for (const auto& kv : frame_styles ? frame_styles->members : std::vector<std::pair<std::string, Json>>()) {
        int style = 0;
        if (!table_key(kv.first, kFirstFrameStyle, kLastFrameStyle, &style)) {
            *error = id + ".script.frame_styles." + kv.first + ": styles are " + std::to_string(kFirstFrameStyle) +
                     ".." + std::to_string(kLastFrameStyle);
            return false;
        }
    }
    if (vibrations && vibrations->type != Json::Object) {
        *error = id + ".script.vibrations: not an object";
        return false;
    }
    for (const auto& kv : vibrations ? vibrations->members : std::vector<std::pair<std::string, Json>>()) {
        int slot = 0;
        const std::string here = id + ".script.vibrations." + kv.first;
        if (!table_key(kv.first, 0, kVibrations - 1, &slot)) {
            *error = here + ": slots are 0.." + std::to_string(kVibrations - 1);
            return false;
        }
        const Json* head = kv.second.get("header");
        const Json* pad = kv.second.get("pad");
        if (kv.second.type != Json::Object) {
            *error = here + ": not an object";
            return false;
        }
        for (const Json* hex_field : { head, pad })
            if (hex_field && hex_field->type != Json::String) {
                *error = here + (hex_field == head ? ".header" : ".pad") + ": not hex";
                return false;
            }
    }
    const Json* instructions = script->get("instructions");
    if (!instructions) {
        *error = id + ": no instructions";
        return false;
    }
    auto gap = [&](const char* key) { return gaps ? gaps->get(key) : nullptr; };
    std::vector<uint8_t> b, code;
    std::string why;
    std::map<std::string, int> lines;
    Json numbered = *instructions;
    if (!line_index(script->get("text"), id, &lines, error))
        return false;
    if (!ids_to_lines(catalog, &numbered, lines, &why) || !encode_instructions(catalog, names, numbered, &code, &why)) {
        *error = id + ": " + why;
        return false;
    }
    if (kind == "subroutine") {
        b = code;
        if (!append_gap(b, gap("after_instructions"), capacity, id + ".layout.gaps.after_instructions", error))
            return false;
    } else if (kind == "evt" || kind == "room" || kind == "door") {
        b.assign(kHeader, 0);
        std::vector<uint8_t> reserved;
        if (header && (header->get("reserved")->type != Json::String ||
                       !unhex(header->get("reserved")->string, &reserved) || reserved.size() != 8)) {
            *error = id + ".header.reserved: needs 8 bytes of hex";
            return false;
        }
        for (size_t i = 0; i < reserved.size(); i++)
            b[8 + i] = reserved[i];
        b.insert(b.end(), code.begin(), code.end());
        if (!put_gap(b, gap("after_instructions"), capacity, id + ".layout.gaps.after_instructions", error))
            return false;
        const size_t dia = b.size();
        const Json* text = script->get("text");
        if (text && !text->items.empty()) {
            const size_t count = text->items.size();
            b.resize(dia + count * 2, 0);
            for (size_t i = 0; i < count; i++) {
                const size_t at = (b.size() - dia) / 2;
                if (at > 0xFFFF) {
                    *error = id + ": the dialogue table cannot reach line " + std::to_string(i);
                    return false;
                }
                put_half(b, dia + 2 * i, at);
                std::vector<uint8_t> line;
                const Json& l = text->items[i];
                if (!markup_to_text(string_of(l.get("markup")), &line, &why)) {
                    *error = id + "#" + string_of(l.get("id")) + ": " + why;
                    return false;
                }
                b.insert(b.end(), line.begin(), line.end());
                if ((b.size() - dia) % 2)
                    b.push_back(0xEB);
            }
        }
        if (!put_gap(b, gap("after_text"), capacity, id + ".layout.gaps.after_text", error))
            return false;
        const size_t fr = b.size();
        b.resize(fr + kTable, 0);
        if (const Json* styles = frame_styles)
            for (int style = kFirstFrameStyle; style <= kLastFrameStyle; style++) {
                const Json* shape = styles->get(std::to_string(style).c_str());
                if (!shape)
                    continue;
                pad4(b);
                put_half(b, fr + 2 * (style - 8), b.size() - fr);
                if (!encode_frame(b, *shape, id + ".script.frame_styles." + std::to_string(style), error))
                    return false;
            }
        if (!put_gap(b, gap("after_frame_styles"), capacity, id + ".layout.gaps.after_frame_styles", error))
            return false;
        const size_t vib = b.size();
        b.resize(vib + kTable, 0);
        if (vibrations)
            for (int slot = 0; slot < kVibrations; slot++) {
                const Json* v = vibrations->get(std::to_string(slot).c_str());
                if (!v)
                    continue;
                pad4(b);
                const std::string here = id + ".script.vibrations." + std::to_string(slot);
                put_half(b, vib + 2 * slot, b.size() - vib);
                std::vector<uint8_t> head;
                if (v->get("header")) {
                    if (!unhex(string_of(v->get("header")), &head) || head.size() != 8) {
                        *error = here + ".header: needs 8 bytes of hex";
                        return false;
                    }
                } else {
                    head.assign(kVibrationHeader, kVibrationHeader + 8);
                }
                b.insert(b.end(), head.begin(), head.end());
                const size_t start = b.size();
                b.push_back(0);
                if (!encode_envelope(b, v->get("small_motor"), here + ".small_motor", error))
                    return false;
                if (b.size() - start > 255) {
                    *error = here + ": the small motor has too many steps";
                    return false;
                }
                b[start] = (uint8_t)(b.size() - start);
                if (!encode_envelope(b, v->get("large_motor"), here + ".large_motor", error))
                    return false;
                if (const Json* pad = v->get("pad"))
                    if (!unhex(string_of(pad), &b)) {
                        *error = here + ".pad: not hex";
                        return false;
                    }
            }
        if (!put_gap(b, gap("after_vibrations"), capacity, id + ".layout.gaps.after_vibrations", error))
            return false;
        if (b.size() > 0xFFFF) {
            *error = id + ": " + std::to_string(b.size()) + " bytes, more than a block's header can address";
            return false;
        }
        put_half(b, 0, b.size());
        put_half(b, 2, dia);
        put_half(b, 4, fr);
        put_half(b, 6, vib);
    } else {
        *error = id + ": unknown kind " + kind;
        return false;
    }
    if (b.size() > capacity) {
        *error = id + ": " + std::to_string(b.size()) + " bytes, the buffer holds " + std::to_string(capacity);
        return false;
    }
    long long size = 0;
    if (!integer_in(layout->get("size"), 0, (long long)capacity, &size)) {
        *error = id + ".layout.size: needs 0.." + std::to_string(capacity) + " (the buffer)";
        return false;
    }
    if (b.size() < (size_t)size)
        b.resize((size_t)size, 0);
    *out = std::move(b);
    return true;
}

} // namespace evt
