// The name resolver (data_names.h).
#include "data_names.h"

#include "data_layers.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

namespace fs = std::filesystem;
using prefab::Json;

namespace names {
namespace {

/* A path as '/'-separated UTF-8, for messages. */
std::string content_path(const fs::path& path)
{
    const auto text = path.generic_u8string();
    return std::string(text.begin(), text.end());
}

const std::set<std::string>& kinds()
{
    static const std::set<std::string> known = { "flag", "actor", "zone", "room", "item", "music", "sound_bank",
                                                 "splash", "effect", "event" };
    return known;
}

/* A name: a letter, then letters, digits, '-' and '_'. */
bool valid_name(const std::string& name)
{
    if (name.empty() || !isalpha((unsigned char)name[0]))
        return false;
    for (char c : name)
        if (!isalnum((unsigned char)c) && c != '-' && c != '_')
            return false;
    return true;
}

/* 0x hex or decimal, the whole text; no sign. */
bool parse_number(const std::string& text, long long* out)
{
    if (text.empty() || !isdigit((unsigned char)text[0]) || text.size() > 18)
        return false;
    const bool hex = text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
    const std::string digits = hex ? text.substr(2) : text;
    if (digits.empty())
        return false;
    for (char c : digits)
        if (hex ? !isxdigit((unsigned char)c) : !isdigit((unsigned char)c))
            return false;
    *out = strtoll(digits.c_str(), nullptr, hex ? 16 : 10);
    return true;
}

std::string hex(long long v)
{
    static const char digits[] = "0123456789abcdef";
    std::string out;
    unsigned long long u = (unsigned long long)v;
    do {
        out.insert(out.begin(), digits[u & 15]);
        u >>= 4;
    } while (u);
    return "0x" + out;
}

/* A numeric fallback's value (the part after "<kind>."), or false. */
bool fallback(const std::string& kind, const std::string& part, long long* out)
{
    long long a = 0, b = 0;
    if (kind == "room") {
        const size_t dash = part.find('-');
        if (dash == std::string::npos || !parse_number(part.substr(0, dash), &a) ||
            !parse_number(part.substr(dash + 1), &b) || a > 255 || b > 255)
            return false;
        *out = (a << 8) | b;
        return true;
    }
    if (kind == "actor") {
        if (part.rfind("model-", 0) == 0 || part.rfind("slot-", 0) == 0) {
            const bool model = part[0] == 'm';
            if (!parse_number(part.substr(model ? 6 : 5), &a) || a > 0xFFF)
                return false;
            *out = (model ? 0 : 0x1000) | a;
            return true;
        }
    }
    return parse_number(part, out);
}

bool read_table(const fs::path& path, const std::string& kind, std::map<std::string, long long>* out, std::string* error)
{
    std::ifstream f(path, std::ios::binary);
    std::stringstream text;
    text << f.rdbuf();
    Json j;
    std::string why;
    if (!f || !prefab::json_parse(text.str().c_str(), j, &why, true)) {
        *error = content_path(path) + ": " + (why.empty() ? "cannot read" : why);
        return false;
    }
    const Json* schema = j.get("schema");
    const Json* table = j.get("names");
    const Json* k = j.get("kind");
    if (!schema || schema->string != "rood.names" || !table || table->type != Json::Object || !k || k->string != kind) {
        *error = content_path(path) + ": not a rood.names table of kind " + kind;
        return false;
    }
    for (const auto& kv : table->members) {
        if (!valid_name(kv.first) || kv.second.type != Json::Number || kv.second.number < 0 ||
            kv.second.number != (double)(long long)kv.second.number) {
            *error = content_path(path) + ": " + kv.first + ": a name starts with a letter and maps to a number >= 0";
            return false;
        }
        if (kind == "actor" && (kv.first.rfind("model-", 0) == 0 || kv.first.rfind("slot-", 0) == 0)) {
            *error = content_path(path) + ": " + kv.first + ": model-N and slot-N are the actor fallbacks, not names";
            return false;
        }
        (*out)[kv.first] = (long long)kv.second.number;
    }
    return true;
}

} // namespace

bool Resolver::load(std::string* error)
{
    names_.clear();
    vs_by_value_.clear();
    warnings_.clear();
    std::error_code ec;
    for (const std::string& kind : kinds()) {
        const fs::path path = fs::path(vs_dir_) / (kind + ".json");
        if (!fs::exists(path, ec))
            continue;
        std::map<std::string, long long> table;
        if (!read_table(path, kind, &table, error))
            return false;
        for (const auto& kv : table) {
            auto [it, fresh] = vs_by_value_[kind].emplace(kv.second, kv.first);
            if (!fresh) {
                *error = content_path(path) + ": " + kv.first + " and " + it->second + " name the same number";
                return false;
            }
        }
        names_[kind]["vs"] = std::move(table);
    }
    for (const data::Layer& layer : data::layers()) {
        if (layer.name.rfind("plugin:", 0) != 0 || !layer.enabled)
            continue;
        const std::string ns = layer.name.substr(7);
        for (const std::string& kind : kinds()) {
            const fs::path path = layer.dir / "names" / (kind + ".json");
            if (!fs::exists(path, ec))
                continue;
            std::map<std::string, long long> table;
            std::string why;
            if (!read_table(path, kind, &table, &why)) {
                warnings_.push_back(ns + ": " + why);
                continue;
            }
            names_[kind][ns] = std::move(table);
        }
    }
    return true;
}

bool Resolver::to_number(const std::string& kind, const std::string& name, const std::string& writer_ns, long long* out,
                         std::string* error) const
{
    // <ns>/<kind>.<name>, or the short <kind>.<name>.
    const size_t slash = name.find('/');
    const std::string ns = slash == std::string::npos ? "" : name.substr(0, slash);
    const std::string rest = slash == std::string::npos ? name : name.substr(slash + 1);
    const size_t dot = rest.find('.');
    if (dot == std::string::npos || (slash != std::string::npos && ns.empty())) {
        *error = name + " is not a name (<namespace>/<kind>.<name>)";
        return false;
    }
    const std::string named_kind = rest.substr(0, dot), part = rest.substr(dot + 1);
    if (named_kind != kind) {
        *error = name + ": kind " + named_kind + ", expected " + kind;
        return false;
    }
    const std::string full = (ns.empty() ? std::string("vs") : ns) + "/" + kind + "." + part;
    const bool actor_ref = kind == "actor" && (part.rfind("model-", 0) == 0 || part.rfind("slot-", 0) == 0);
    if ((!part.empty() && isdigit((unsigned char)part[0])) || actor_ref) {
        if (!ns.empty() && ns != "vs") {
            *error = name + ": numbers are written in vs/ (vs/" + kind + "." + part + ")";
            return false;
        }
        if (!fallback(kind, part, out)) {
            *error = name + " is not a " + kind + " number";
            return false;
        }
        return true;
    }
    auto by_kind = names_.find(kind);
    auto lookup = [&](const std::string& space, long long* value) {
        if (by_kind == names_.end())
            return false;
        auto table = by_kind->second.find(space);
        if (table == by_kind->second.end())
            return false;
        auto it = table->second.find(part);
        if (it == table->second.end())
            return false;
        *value = it->second;
        return true;
    };
    if (!ns.empty()) {
        if (lookup(ns, out))
            return true;
        *error = "no " + kind + " named " + full;
        return false;
    }
    if ((!writer_ns.empty() && lookup(writer_ns, out)) || lookup("vs", out))
        return true;
    std::vector<std::string> candidates;
    long long found = 0;
    if (by_kind != names_.end())
        for (const auto& space : by_kind->second)
            if (space.second.count(part)) {
                candidates.push_back(space.first + "/" + kind + "." + part);
                found = space.second.at(part);
            }
    if (candidates.size() == 1) {
        *out = found;
        return true;
    }
    if (candidates.empty()) {
        *error = "no " + kind + " named " + name;
    } else {
        *error = name + " is ambiguous: write one of";
        for (const std::string& c : candidates)
            *error += " " + c;
    }
    return false;
}

std::string Resolver::to_name(const std::string& kind, long long value) const
{
    auto by_kind = vs_by_value_.find(kind);
    if (by_kind != vs_by_value_.end()) {
        auto it = by_kind->second.find(value);
        if (it != by_kind->second.end())
            return "vs/" + kind + "." + it->second;
    }
    if (kind == "room")
        return "vs/room." + std::to_string((value >> 8) & 0xFF) + "-" + std::to_string(value & 0xFF);
    if (kind == "actor" && value >= 0 && value <= 0xFFFF) {
        if ((value >> 12) == 0)
            return "vs/actor.model-" + hex(value);
        if ((value >> 12) == 1)
            return "vs/actor.slot-" + std::to_string(value & 0xFFF);
    }
    return "vs/" + kind + "." + hex(value);
}

evt::NameFns make_name_fns(const Resolver& r, const std::string& writer_ns)
{
    const Resolver* resolver = &r;
    evt::NameFns fns;
    fns.to_name = [resolver](const std::string& kind, long long v) {
        if (v < 0 || kind == "room")
            return Json::num((double)v);
        return Json::str(resolver->to_name(kind, v));
    };
    fns.to_number = [resolver, writer_ns](const std::string& kind, const Json& v, long long* out, std::string* error) {
        if (v.type == Json::Number) {
            if (!evt::integer(v, out)) {
                *error = "not a whole number in range";
                return false;
            }
            return true;
        }
        if (v.type != Json::String) {
            *error = "not a name or a number";
            return false;
        }
        return resolver->to_number(kind, v.string, writer_ns, out, error);
    };
    return fns;
}

} // namespace names
