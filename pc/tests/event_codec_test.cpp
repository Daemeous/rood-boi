// The event script codec (event_codec.cpp) on synthetic bytes, without the game or the disc:
// instructions by catalog, branches by id, reserved bits, signed and enum arguments, refusals.
//
//     event_codec_test <pc/assets/events/opcodes.json>
#include "event_codec.h"
#include "event_text.h"

#include <stdio.h>
#include <unistd.h>
#include <filesystem>
#include <fstream>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

using prefab::Json;

static int failures = 0;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);                                  \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static evt::Catalog catalog;

static evt::NameFns identity()
{
    evt::NameFns fns;
    fns.to_name = [](const std::string&, long long v) { return Json::num((double)v); };
    fns.to_number = [](const std::string& kind, const Json& v, long long* out, std::string* error) {
        if (v.type != Json::Number) {
            *error = "not a number for " + kind;
            return false;
        }
        *out = (long long)v.number;
        return true;
    };
    return fns;
}

static Json decode(const std::vector<uint8_t>& bytes, std::string* error = nullptr)
{
    Json out;
    std::string e;
    if (!evt::decode_instructions(catalog, identity(), bytes.data(), bytes.size(), 0, &out, &e)) {
        if (error)
            *error = e;
        else
            fprintf(stderr, "decode: %s\n", e.c_str());
        return Json();
    }
    return out;
}

static std::vector<uint8_t> encode(const Json& instructions, std::string* error = nullptr)
{
    std::vector<uint8_t> out;
    std::string e;
    if (!evt::encode_instructions(catalog, identity(), instructions, &out, &e)) {
        if (error)
            *error = e;
        else
            fprintf(stderr, "encode: %s\n", e.c_str());
        return {};
    }
    return out;
}

static const Json* arg(const Json& instructions, size_t i, const char* name)
{
    return i < instructions.items.size() ? instructions.items[i].get(name) : nullptr;
}

static std::string str(const Json* v) { return v && v->type == Json::String ? v->string : std::string("?"); }
static double num(const Json* v) { return v && v->type == Json::Number ? v->number : -99999; }

static void roundtrip_simple()
{
    const evt::OpSpec* wait = catalog.by_name("wait_frames");
    const evt::OpSpec* finish = catalog.by_name("finish_event_ff");
    CHECK(wait && finish && wait->length == 2 && finish->length == 1);
    std::vector<uint8_t> bytes = { (uint8_t)wait->code, 30, (uint8_t)finish->code };
    Json ins = decode(bytes);
    CHECK(ins.items.size() == 2);
    CHECK(str(arg(ins, 0, "op")) == "wait_frames" && num(arg(ins, 0, "frames")) == 30);
    CHECK(str(arg(ins, 0, "id")) == "i0000" && str(arg(ins, 1, "id")) == "i0002");
    CHECK(encode(ins) == bytes);
}

static void branch_by_id()
{
    // branch_on_cached_flag_case (4 bytes) over one wait_frames to finish_event_ff: distance 6.
    std::vector<uint8_t> bytes = { 0x47, 3, 6, 0, 0xF0, 10, 0xFF };
    Json ins = decode(bytes);
    CHECK(ins.items.size() == 3);
    CHECK(str(arg(ins, 0, "target")) == "i0006");
    Json extra = Json::object();
    extra.set("id", Json::str("n0"));
    extra.set("op", Json::str("wait_frames"));
    extra.set("frames", Json::num(5));
    ins.items.insert(ins.items.begin() + 2, extra);
    std::vector<uint8_t> out = encode(ins);
    std::vector<uint8_t> want = { 0x47, 3, 8, 0, 0xF0, 10, 0xF0, 5, 0xFF };
    CHECK(out == want);
}

static void reserved_bits_kept()
{
    // transform_palettes with byte 4's bits 5-7 set (no handler reads them).
    std::vector<uint8_t> bytes = { 0x70, 0x02, 0x01, 0x10, 0xA3, 0, 0, 0 };
    Json ins = decode(bytes);
    const Json* reserved = arg(ins, 0, "reserved");
    CHECK(reserved && num(reserved->get("4.5")) == 5);
    CHECK(num(arg(ins, 0, "duration_shift")) == 3);
    CHECK(encode(ins) == bytes);
    // No reserved key when the bits are zero.
    bytes[4] = 0x03;
    CHECK(decode(bytes).items.size() == 1 && !arg(decode(bytes), 0, "reserved"));
}

static void signed_args()
{
    std::vector<uint8_t> bytes = { 0x70, 0x00, 0, 0, 0, 0xF8, 0x08, 0 };
    Json ins = decode(bytes);
    CHECK(num(arg(ins, 0, "red")) == -8 && num(arg(ins, 0, "green")) == 8);
    ins.items[0].set("red", Json::num(-8));
    CHECK(encode(ins) == bytes);
}

static void enum_names()
{
    std::vector<uint8_t> bytes = { 0x70, 0x16, 0, 0, 0, 0, 0, 0 };
    Json ins = decode(bytes);
    CHECK(str(arg(ins, 0, "mode")) == "grey_base");
    CHECK(str(arg(ins, 0, "target")) == "scene");
    CHECK(encode(ins) == bytes);
    // A value-shifted enum (branch_unless_flag_compares_immediate's test is b1 & 0xF0).
    std::vector<uint8_t> branch = { 0x40, 0x20, 0x08, 7, 6, 0, 0xFF };
    Json b = decode(branch);
    CHECK(str(arg(b, 0, "test")) == "equal" && num(arg(b, 0, "flag")) == 2);
    CHECK(encode(b) == branch);
}

static void out_of_range_errors()
{
    std::vector<uint8_t> bytes = { 0x70, 0x00, 0, 0, 0, 0, 0, 0 };
    Json ins = decode(bytes);
    ins.items[0].set("mode", Json::num(16));
    std::string error;
    CHECK(encode(ins, &error).empty());
    CHECK(error == "i0000.mode: 16 does not fit 4 bits");
    ins.items[0].set("mode", Json::str("no_such_mode"));
    CHECK(encode(ins, &error).empty() && error.find("no_such_mode") != std::string::npos);
    Json unknown = decode(bytes);
    unknown.items[0].set("op", Json::str("no_such_op"));
    CHECK(encode(unknown, &error).empty() && error == "i0000: unknown op no_such_op");
}

static void branch_into_instruction_errors()
{
    std::vector<uint8_t> bytes = { 0x47, 3, 5, 0, 0xF0, 10, 0xFF };
    std::string error;
    CHECK(decode(bytes, &error).type == Json::Null);
    CHECK(error == "i0000: branch to 0x0005 is not an instruction");
    std::vector<uint8_t> good = { 0x47, 3, 6, 0, 0xF0, 10, 0xFF };
    Json ins = decode(good);
    ins.items[0].set("target", Json::str("i0099"));
    CHECK(encode(ins, &error).empty() && error == "i0000.target: no instruction i0099");
}

static void block_offset_ids()
{
    std::vector<uint8_t> bytes = { 0x42, 3, 0, 0xFF };
    Json out;
    std::string error;
    CHECK(evt::decode_instructions(catalog, identity(), bytes.data(), bytes.size(), 16, &out, &error));
    CHECK(str(arg(out, 0, "id")) == "i0010" && str(arg(out, 0, "target")) == "i0013");
    size_t end = 0;
    std::vector<uint8_t> padded = { 0xF0, 1, 0xFF, 0, 0, 0 };
    CHECK(evt::instruction_extent(catalog, padded.data(), padded.size(), 0, &end, &error) && end == 3);
}

// ---- blocks (Task 7) ----

static void markup_lossless()
{
    int bad = 0;
    auto check = [&](const std::vector<uint8_t>& bytes) {
        size_t used = 0;
        std::string markup;
        bool read = evt::text_to_markup(bytes.data(), bytes.size(), &markup, &used);
        std::vector<uint8_t> back;
        std::string error;
        bool ok = read && evt::markup_to_text(markup, &back, &error);
        if (!ok || back != bytes || used != bytes.size()) {
            if (bad++ < 8)
                fprintf(stderr, "markup_lossless: %02x %02x -> \"%s\" (%s)\n", bytes[0], bytes.size() > 2 ? bytes[1] : 0,
                        markup.c_str(), error.c_str());
        }
    };
    for (int b = 0; b <= 0xE6; b++)
        check({ (uint8_t)b, 0xE7 });
    for (int b = 0xE8; b < 0xEC; b++)
        check({ (uint8_t)b, 0xE7 });
    // From 0xEC a control takes the next byte as its parameter, whatever it is, 0xE7 included (as the game's
    // printer does): the text ends at the next 0xE7 after it.
    for (int c = 0xEC; c <= 0xFF; c++)
        for (int x = 0; x < 256; x++)
            check({ (uint8_t)c, (uint8_t)x, 0xE7 });
    CHECK(bad == 0);
    size_t used = 0;
    std::string markup;
    const uint8_t hi[] = { 0x11, 0x2C, 0xE8, 0xAB, 0xE6, 0xE7, 0xEB };
    CHECK(evt::text_to_markup(hi, sizeof hi, &markup, &used) && markup == "Hi\n{{{confirm}" && used == 6);
    // A control whose parameter is the last byte has no terminator: the 0xE7 there is the parameter.
    for (int c = 0xEC; c <= 0xFF; c++) {
        const uint8_t last[] = { 0x11, (uint8_t)c, 0xE7 };
        CHECK(!evt::text_to_markup(last, sizeof last, &markup, &used));
        CHECK(!evt::text_to_markup(last, 2, &markup, &used));
    }
    const uint8_t open[] = { 0x11, 0x2C };
    CHECK(!evt::text_to_markup(open, sizeof open, &markup, &used));
    std::vector<uint8_t> out;
    std::string error;
    CHECK(!evt::markup_to_text("{nonsense}", &out, &error) && !error.empty());
    // {glyph:XX} below 0xE5 only; {code:XX} from 0xE5, never the terminator, with a parameter exactly from 0xEC;
    // two hex digits, nothing else.
    for (const char* refused : { "{glyph:E5}", "{glyph:FF}", "{code:41}", "{code:E4}", "{code:E7}", "{code:EC}",
                                 "{code:FF}", "{code:E5,00}", "{code:EB,01}", "{code:41,00}", "{code:EC,}",
                                 "{code:EC,1}", "{code:EC,100}", "{glyph: 1}", "{glyph:+1}", "{glyph:-1}", "{glyph:1}",
                                 "{glyph:0x}", "{code:EC,+1}", "{code:EC, 1}", "{code:EC,00,00}" }) {
        out.clear();
        if (evt::markup_to_text(refused, &out, &error)) {
            fprintf(stderr, "markup_lossless: %s accepted\n", refused);
            CHECK(false);
        }
    }
    for (const char* taken : { "{glyph:00}", "{glyph:e4}", "{code:E5}", "{code:EB}", "{code:EC,E7}", "{code:ff,00}" })
        CHECK(evt::markup_to_text(taken, &out, &error));
    CHECK(evt::markup_to_text("{code:EC,E7}", &out, &error) && out == (std::vector<uint8_t>{ 0xEC, 0xE7, 0xE7 }));
}

// A 6,144-byte EVT laid out as the game's are: header, code, the dialogue table, one frame style, one vibration
// pattern, each 4-aligned; `gap` puts a non-zero word between the text and the frame styles.
static std::vector<uint8_t> synthetic_evt(bool gap)
{
    std::vector<uint8_t> b(16, 0);
    auto align = [&]() { while (b.size() % 4) b.push_back(0); };
    auto put16 = [&](size_t at, size_t v) { b[at] = (uint8_t)v; b[at + 1] = (uint8_t)(v >> 8); };
    for (uint8_t x : { 0xF0, 0x1E, 0x42, 0x03, 0x00, 0xFF }) // wait_frames 30; jump +3; finish_event_ff
        b.push_back(x);
    align();
    size_t dia = b.size();
    for (uint8_t x : { 2, 0, 4, 0, 0x11, 0x2C, 0xE7, 0xEB, 0x00, 0xE8, 0x01, 0xE7 }) // "Hi", "0\n1"
        b.push_back(x);
    align();
    if (gap)
        for (uint8_t x : { 0x5A, 0, 0, 0 })
            b.push_back(x);
    size_t fr = b.size();
    b.resize(fr + 16, 0);
    put16(fr + 2, b.size() - fr); // style 9
    for (uint8_t x : { 3, 0, 3, 1, 0, 0, 255, 0, 0, 255, 0, 1, 2, 255 })
        b.push_back(x);
    align();
    size_t vib = b.size();
    b.resize(vib + 16, 0);
    put16(vib, b.size() - vib); // pattern 0
    for (uint8_t x : { 1, 0, 0, 0, 8, 0, 0, 0, 5, 10, 200, 0, 0, 0, 50 })
        b.push_back(x);
    align();
    put16(0, b.size());
    put16(2, dia);
    put16(4, fr);
    put16(6, vib);
    b.resize(6144, 0);
    return b;
}

static void block_roundtrip_synthetic()
{
    std::vector<uint8_t> bytes = synthetic_evt(false);
    Json doc;
    std::string error;
    CHECK(evt::import_block(catalog, identity(), evt::DocKind::Evt, "evt-test", "EVENT/TEST.EVT", bytes.data(),
                            bytes.size(), &doc, &error));
    if (!error.empty())
        fprintf(stderr, "import: %s\n", error.c_str());
    const Json* script = doc.get("script");
    CHECK(script && script->get("instructions") && script->get("instructions")->items.size() == 3);
    const Json* text = script ? script->get("text") : nullptr;
    CHECK(text && text->items.size() == 2 && str(text->items[0].get("markup")) == "Hi" &&
          str(text->items[1].get("markup")) == "0\n1" && str(text->items[1].get("id")) == "line-1");
    CHECK(script && script->get("frame_styles") && script->get("frame_styles")->get("9"));
    CHECK(script && script->get("vibrations") && script->get("vibrations")->get("0"));
    CHECK(str(doc.get("kind")) == "evt" && str(doc.get("schema")) == "rood.event-script");
    std::vector<uint8_t> out;
    CHECK(evt::compile_block(catalog, identity(), doc, 6144, &out, &error));
    CHECK(out == bytes);
    // An edit moves everything after it and keeps the layout's alignment.
    Json edited = doc;
    edited.get("script")->get("text")->items[0].set("markup", Json::str("Hello"));
    CHECK(evt::compile_block(catalog, identity(), edited, 6144, &out, &error));
    Json again;
    CHECK(evt::import_block(catalog, identity(), evt::DocKind::Evt, "evt-test", "EVENT/TEST.EVT", out.data(), out.size(),
                            &again, &error));
    CHECK(str(again.get("script")->get("text")->items[0].get("markup")) == "Hello");
}

static void block_nonzero_gap_kept()
{
    std::vector<uint8_t> bytes = synthetic_evt(true);
    Json doc;
    std::string error;
    CHECK(evt::import_block(catalog, identity(), evt::DocKind::Evt, "evt-gap", "EVENT/GAP.EVT", bytes.data(),
                            bytes.size(), &doc, &error));
    const Json* gaps = doc.get("layout") ? doc.get("layout")->get("gaps") : nullptr;
    CHECK(gaps && str(gaps->get("after_text")) == "5a000000");
    std::vector<uint8_t> out;
    CHECK(evt::compile_block(catalog, identity(), doc, 6144, &out, &error));
    CHECK(out == bytes);
}

static void capacity_refused()
{
    std::vector<uint8_t> bytes = synthetic_evt(false);
    Json doc;
    std::string error;
    CHECK(evt::import_block(catalog, identity(), evt::DocKind::Evt, "evt-test", "EVENT/TEST.EVT", bytes.data(),
                            bytes.size(), &doc, &error));
    std::vector<uint8_t> out;
    CHECK(!evt::compile_block(catalog, identity(), doc, 50, &out, &error));
    CHECK(error == "evt-test: 100 bytes, the buffer holds 50");
}

static void subroutine_block()
{
    std::vector<uint8_t> bytes = { 0xF0, 0x02, 0xFF, 0, 0, 0, 0, 0 };
    Json doc;
    std::string error;
    CHECK(evt::import_block(catalog, identity(), evt::DocKind::Subroutine, "subroutine", "BATTLE/BATTLE.PRG",
                            bytes.data(), bytes.size(), &doc, &error));
    CHECK(!doc.get("header") && doc.get("script") && !doc.get("script")->get("text"));
    std::vector<uint8_t> out;
    CHECK(evt::compile_block(catalog, identity(), doc, bytes.size(), &out, &error) && out == bytes);
}

// ---- review fixes ----

static Json synthetic_doc()
{
    std::vector<uint8_t> bytes = synthetic_evt(false);
    Json doc;
    std::string error;
    if (!evt::import_block(catalog, identity(), evt::DocKind::Evt, "evt-test", "EVENT/TEST.EVT", bytes.data(),
                           bytes.size(), &doc, &error))
        fprintf(stderr, "synthetic_doc: %s\n", error.c_str());
    return doc;
}

// Sizes and gaps from a document are numbers in range before anything is allocated: no abort, no 2 GB.
static void gap_and_size_checked()
{
    for (double bad : { -1.0, 2e9, 1e20, 1.5 }) {
        Json doc = synthetic_doc();
        Json zeros = Json::object();
        zeros.set("zeros", Json::num(bad));
        doc.get("layout")->get("gaps")->set("after_text", zeros);
        std::vector<uint8_t> out;
        std::string error;
        CHECK(!evt::compile_block(catalog, identity(), doc, 6144, &out, &error));
        CHECK(error.find("after_text") != std::string::npos);
        Json sized = synthetic_doc();
        sized.get("layout")->set("size", Json::num(bad));
        error.clear();
        CHECK(!evt::compile_block(catalog, identity(), sized, 6144, &out, &error));
        CHECK(error.find("layout.size") != std::string::npos);
    }
    Json doc = synthetic_doc();
    doc.get("layout")->set("size", Json::num(7000));
    std::vector<uint8_t> out;
    std::string error;
    CHECK(!evt::compile_block(catalog, identity(), doc, 6144, &out, &error)); // larger than the buffer
    Json sub;
    std::vector<uint8_t> code = { 0xF0, 0x02, 0xFF, 0, 0, 0, 0, 0 };
    CHECK(evt::import_block(catalog, identity(), evt::DocKind::Subroutine, "subroutine", "BATTLE/BATTLE.PRG",
                            code.data(), code.size(), &sub, &error));
    Json zeros = Json::object();
    zeros.set("zeros", Json::num(-1));
    sub.get("layout")->get("gaps")->set("after_instructions", zeros);
    CHECK(!evt::compile_block(catalog, identity(), sub, 132, &out, &error));
}

static std::string catalog_text(const std::string& code, const std::string& name, const std::string& segment,
                                const std::string& reserved = "")
{
    return R"({"schema": "rood.event-opcodes", "schema_version": 1, "opcodes": [)" + std::string(
               R"({"code": "0xf1", "name": "other", "length": 2, "args": [], "reserved": []},)") +
           "{" + code + R"("name": ")" + name + R"(", "length": 3, "args": [{"name": "a", "kind": "unsigned",
           "signed": false, "segments": [)" + segment + R"(], "values": {}, "names": null, "duration": false}],
           "reserved": [)" + reserved + "]}]}";
}

static bool loads(const std::string& text, std::string* error)
{
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / ("event_codec_test-" + std::to_string(getpid()) + ".json");
    std::ofstream(path, std::ios::binary) << text;
    evt::Catalog c;
    bool ok = evt::Catalog::load(path.string(), &c, error);
    std::filesystem::remove(path);
    return ok;
}

// The catalog's numbers are checked: segments inside the instruction, widths 1..8, at least one bit, the bits
// inside the width; names and codes once each.
static void catalog_fields_checked()
{
    const std::string code = R"("code": "0xf0", )";
    const std::string good = R"({"offset": 1, "width": 1, "shift": 0, "bits": 8, "value_shift": 0})";
    std::string error;
    CHECK(loads(catalog_text(code, "op", good), &error));
    if (!error.empty())
        fprintf(stderr, "catalog_fields_checked: %s\n", error.c_str());
    for (const char* bad : {
             R"({"offset": 1e20, "width": 1, "shift": 0, "bits": 8, "value_shift": 0})",
             R"({"offset": 1, "width": -1, "shift": 0, "bits": 8, "value_shift": 0})",
             R"({"offset": 1, "width": 9, "shift": 0, "bits": 8, "value_shift": 0})",
             R"({"offset": 1, "width": 1, "shift": 0, "bits": 0, "value_shift": 0})",
             R"({"offset": 1, "width": 1, "shift": 4, "bits": 8, "value_shift": 0})",
             R"({"offset": 2, "width": 2, "shift": 0, "bits": 8, "value_shift": 0})",
             R"({"offset": 1, "width": 1, "shift": 0, "bits": 8, "value_shift": 1e20})",
             R"({"offset": 1, "width": 1, "shift": 0.5, "bits": 8, "value_shift": 0})",
         })
        CHECK(!loads(catalog_text(code, "op", bad), &error));
    CHECK(!loads(catalog_text(code, "op", good, R"({"offset": 2, "width": 2, "shift": 0, "bits": 1})"), &error));
    CHECK(!loads(catalog_text(code, "op", good, R"({"offset": 2, "width": 1, "shift": 7, "bits": 2})"), &error));
    CHECK(!loads(catalog_text(code, "other", good), &error) && error.find("other") != std::string::npos);
    CHECK(!loads(catalog_text("", "op", good), &error));
    CHECK(!loads(catalog_text(R"("code": "0xzz", )", "op", good), &error));
    CHECK(!loads(catalog_text(R"("code": "0x1f0", )", "op", good), &error));
}

static Json show(const char* id, const char* line)
{
    Json j = Json::object();
    j.set("id", Json::str(id));
    j.set("op", Json::str("show_dialog_text"));
    j.set("box", Json::num(0));
    j.set("text", Json::str(line));
    j.set("no_wait", Json::boolean_(false));
    return j;
}

static std::string markup_of(const Json& doc, const std::string& line)
{
    for (const Json& l : doc.get("script")->get("text")->items)
        if (str(l.get("id")) == line)
            return str(l.get("markup"));
    return "?";
}

// Dialogue is addressed by line id: show_dialog_text holds "line-N", and reordering the lines keeps every
// instruction showing the same line. Unknown, repeated or numeric ids are refused.
static void lines_keyed_by_id()
{
    Json doc = synthetic_doc();
    Json& ins = *doc.get("script")->get("instructions");
    Json finish = ins.items.back();
    ins.items = { show("i0010", "line-1"), show("n0", "line-0"), finish };
    std::vector<uint8_t> bytes, swapped;
    std::string error;
    CHECK(evt::compile_block(catalog, identity(), doc, 6144, &bytes, &error));
    Json back;
    CHECK(evt::import_block(catalog, identity(), evt::DocKind::Evt, "evt-test", "EVENT/TEST.EVT", bytes.data(),
                            bytes.size(), &back, &error));
    const Json& shown = *back.get("script")->get("instructions");
    CHECK(str(shown.items[0].get("text")) == "line-1" && str(shown.items[1].get("text")) == "line-0");
    std::vector<std::string> before = { markup_of(back, "line-1"), markup_of(back, "line-0") };
    // Swap the two lines in the document: the instructions name the same lines.
    Json reordered = back;
    std::vector<Json>& lines = reordered.get("script")->get("text")->items;
    std::swap(lines[0], lines[1]);
    CHECK(evt::compile_block(catalog, identity(), reordered, 6144, &swapped, &error));
    CHECK(swapped != bytes);
    Json again;
    CHECK(evt::import_block(catalog, identity(), evt::DocKind::Evt, "evt-test", "EVENT/TEST.EVT", swapped.data(),
                            swapped.size(), &again, &error));
    const Json& now = *again.get("script")->get("instructions");
    CHECK(markup_of(again, str(now.items[0].get("text"))) == before[0]);
    CHECK(markup_of(again, str(now.items[1].get("text"))) == before[1]);
    // Refusals.
    Json unknown = back;
    unknown.get("script")->get("instructions")->items[0].set("text", Json::str("line-9"));
    CHECK(!evt::compile_block(catalog, identity(), unknown, 6144, &bytes, &error) && error.find("line-9") != std::string::npos);
    Json number = back;
    number.get("script")->get("instructions")->items[0].set("text", Json::num(0));
    CHECK(!evt::compile_block(catalog, identity(), number, 6144, &bytes, &error));
    Json twice = back;
    twice.get("script")->get("text")->items[1].set("id", Json::str("line-0"));
    CHECK(!evt::compile_block(catalog, identity(), twice, 6144, &bytes, &error) && error.find("line-0") != std::string::npos);
}

// A section of the wrong type is refused with its path, never skipped.
static void wrong_types_refused()
{
    struct Case {
        const char* section; // "a.b": doc[a][b]
        Json value;
        const char* path;
    };
    Json list = Json::array(), object = Json::object(), text = Json::str("x"), number = Json::num(1);
    Json shape = Json::object(); // a frame style missing its fields
    const Case cases[] = {
        { "script.text", object, "evt-test.script.text" },
        { "script.text", text, "evt-test.script.text" },
        { "script.frame_styles", list, "evt-test.script.frame_styles" },
        { "script.frame_styles", text, "evt-test.script.frame_styles" },
        { "script.vibrations", list, "evt-test.script.vibrations" },
        { "script.vibrations", number, "evt-test.script.vibrations" },
        { "script.instructions", object, "evt-test" },
        { "header", list, "evt-test.header" },
        { "header.reserved", number, "evt-test.header.reserved" },
        { "layout.gaps", list, "evt-test.layout.gaps" },
        { "layout.gaps.after_text", number, "evt-test.layout.gaps.after_text" },
        { "script", list, "evt-test" },
        { "layout", list, "evt-test" },
    };
    auto put = [](Json& doc, std::string section, const Json& value) {
        Json* at = &doc;
        for (size_t dot; (dot = section.find('.')) != std::string::npos; section = section.substr(dot + 1))
            at = at->get(section.substr(0, dot).c_str());
        at->set(section.c_str(), value);
    };
    for (const Case& c : cases) {
        Json doc = synthetic_doc();
        put(doc, c.section, c.value);
        std::vector<uint8_t> out;
        std::string error;
        bool ok = evt::compile_block(catalog, identity(), doc, 6144, &out, &error);
        if (ok || error.find(c.path) == std::string::npos) {
            fprintf(stderr, "wrong_types_refused: %s -> %s\n", c.section, ok ? "accepted" : error.c_str());
            CHECK(false);
        }
    }
    // Keys outside a table, and entries of the wrong type, are refused too.
    for (const char* key : { "8", "16", "x" }) {
        Json doc = synthetic_doc();
        doc.get("script")->get("frame_styles")->set(key, shape);
        std::vector<uint8_t> out;
        std::string error;
        CHECK(!evt::compile_block(catalog, identity(), doc, 6144, &out, &error) &&
              error.find("frame_styles") != std::string::npos);
        Json vib = synthetic_doc();
        vib.get("script")->get("vibrations")->set(key == std::string("8") ? "-1" : key, object);
        CHECK(!evt::compile_block(catalog, identity(), vib, 6144, &out, &error) &&
              error.find("vibrations") != std::string::npos);
    }
    {
        Json doc = synthetic_doc();
        doc.get("script")->get("vibrations")->set("1", list);
        std::vector<uint8_t> out;
        std::string error;
        CHECK(!evt::compile_block(catalog, identity(), doc, 6144, &out, &error) &&
              error.find("vibrations.1") != std::string::npos);
        Json head = synthetic_doc();
        for (auto& kv : head.get("script")->get("vibrations")->members)
            kv.second.set("pad", number);
        CHECK(!evt::compile_block(catalog, identity(), head, 6144, &out, &error) && error.find(".pad") != std::string::npos);
    }
    // A subroutine has no header, text, frame styles or vibrations; its gap is a gap.
    std::vector<uint8_t> code = { 0xF0, 0x02, 0xFF, 0, 0, 0, 0, 0 };
    for (const char* section : { "header", "script.text", "script.frame_styles", "script.vibrations" }) {
        Json sub;
        std::string error;
        CHECK(evt::import_block(catalog, identity(), evt::DocKind::Subroutine, "subroutine", "BATTLE/BATTLE.PRG",
                                code.data(), code.size(), &sub, &error));
        put(sub, section, std::string(section) == "header" ? object : (std::string(section) == "script.text" ? list : object));
        std::vector<uint8_t> out;
        if (evt::compile_block(catalog, identity(), sub, 132, &out, &error) || error.find("subroutine") == std::string::npos) {
            fprintf(stderr, "wrong_types_refused: subroutine %s -> %s\n", section, error.c_str());
            CHECK(false);
        }
        Json gap;
        CHECK(evt::import_block(catalog, identity(), evt::DocKind::Subroutine, "subroutine", "BATTLE/BATTLE.PRG",
                                code.data(), code.size(), &gap, &error));
        gap.get("layout")->get("gaps")->set("after_instructions", number);
        CHECK(!evt::compile_block(catalog, identity(), gap, 132, &out, &error) &&
              error.find("after_instructions") != std::string::npos);
    }
}

int main(int argc, char** argv)
{
    std::string error;
    const char* path = argc > 1 ? argv[1] : "pc/assets/events/opcodes.json";
    if (!evt::Catalog::load(path, &catalog, &error)) {
        fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    roundtrip_simple();
    branch_by_id();
    reserved_bits_kept();
    signed_args();
    enum_names();
    out_of_range_errors();
    branch_into_instruction_errors();
    block_offset_ids();
    markup_lossless();
    block_roundtrip_synthetic();
    block_nonzero_gap_kept();
    capacity_refused();
    subroutine_block();
    gap_and_size_checked();
    catalog_fields_checked();
    lines_keyed_by_id();
    wrong_types_refused();
    if (failures)
        fprintf(stderr, "%d failures\n", failures);
    else
        printf("event_codec: ok\n");
    return failures ? 1 : 0;
}
