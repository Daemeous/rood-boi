// Dialogue markup (event_text.h). Glyph identities and control names are VS-NativePort's GameTextCodec (CC0, at
// 4b7495a7e), whose glyph table follows upstream tools/etc/vsString.py.
#include "event_text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace evt {
namespace {

constexpr uint8_t kFirstControl = 0xE5;
constexpr uint8_t kPage = 0xE5;
constexpr uint8_t kConfirm = 0xE6;
constexpr uint8_t kTerminator = 0xE7;
constexpr uint8_t kNewline = 0xE8;
constexpr uint8_t kFirstParameterized = 0xEC;
constexpr uint8_t kGlyphCost = 0xF8;
constexpr uint8_t kSoundSelector = 0xF9;
constexpr uint8_t kSpacing = 0xFA;
constexpr uint8_t kFont = 0xFB;
constexpr uint8_t kSpeakerPause = 0xFC;
constexpr uint8_t kPrintHex = 0xFD;
constexpr uint8_t kPrintDecimal = 0xFE;
constexpr uint8_t kPrintString = 0xFF;

constexpr uint8_t kFirstSign = 0x86;
constexpr uint8_t kFirstPunctuation = 0x8F;
constexpr uint8_t kFirstSymbol = 0xAD;
constexpr uint8_t kTilde = 0xB9;
constexpr uint8_t kOpenBrace = 0xAB;
constexpr uint8_t kCloseBrace = 0xAC;
constexpr int kSpacingBackLimit = 0xF0;
constexpr int kArguments = 10;

const char kAlphabet[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
const uint32_t kAccents[45] = {
    0x0152, 0x00C0, 0x00C1, 0x00C2, 0x00C4, 0x00C7, 0x00C8, 0x00C9, 0x00CA, 0x00CB, 0x00CC, 0x00CD, 0x00CE, 0x00CF, 0x00D2,
    0x00D3, 0x00D4, 0x00D6, 0x00D9, 0x00DA, 0x00DB, 0x00DC, 0x00DF, 0x0153, 0x00E0, 0x00E1, 0x00E2, 0x00E4, 0x00E7, 0x00E8,
    0x00E9, 0x00EA, 0x00EB, 0x00EC, 0x00ED, 0x00EE, 0x00EF, 0x00F2, 0x00F3, 0x00F4, 0x00F6, 0x00F9, 0x00FA, 0x00FB, 0x00FC,
};
const uint32_t kSigns[9] = { 0x201E, 0x203C, 0x2260, 0x2266, 0x2267, 0x00F7, 0x00B7, 0x2014, 0x22EF };
const char kPunctuation[] = " !\"#$%&'()=@[];:,./\\<>?_-+*`{}";
const char* const kSymbols[12] = { "music",      "btn:triangle", "btn:square", "btn:circle", "btn:cross", "arrow:left",
                                   "arrow:right", "arrow:up",     "arrow:down", "level",      "star",      "block" };

std::string utf8(uint32_t code)
{
    std::string text;
    if (code < 0x80) {
        text += (char)code;
    } else if (code < 0x800) {
        text += (char)(0xC0 | (code >> 6));
        text += (char)(0x80 | (code & 0x3F));
    } else {
        text += (char)(0xE0 | (code >> 12));
        text += (char)(0x80 | ((code >> 6) & 0x3F));
        text += (char)(0x80 | (code & 0x3F));
    }
    return text;
}

// The glyph's character, or "" when it has none.
std::string literal(uint8_t glyph)
{
    const size_t letters = sizeof kAlphabet - 1, accents = sizeof kAccents / sizeof kAccents[0];
    if (glyph < letters)
        return std::string(1, kAlphabet[glyph]);
    if (glyph < letters + accents)
        return utf8(kAccents[glyph - letters]);
    if (glyph >= kFirstSign && glyph < kFirstSign + 9)
        return utf8(kSigns[glyph - kFirstSign]);
    if (glyph >= kFirstPunctuation && glyph < kFirstPunctuation + sizeof kPunctuation - 1)
        return std::string(1, kPunctuation[glyph - kFirstPunctuation]);
    if (glyph == kTilde)
        return "~";
    return "";
}

std::string format(const char* fmt, int a, int b = 0)
{
    char buffer[64];
    snprintf(buffer, sizeof buffer, fmt, a, b);
    return buffer;
}

// The named markup of one element (a glyph, or a control and its parameter); "" when it has no name.
std::string named(uint8_t c, int parameter)
{
    if (c < kFirstControl) {
        if (c == kOpenBrace)
            return "{{";
        if (c == kCloseBrace)
            return "}}";
        if (c >= kFirstSymbol && c < kFirstSymbol + 12)
            return std::string("{") + kSymbols[c - kFirstSymbol] + "}";
        return literal(c);
    }
    if (c == kPage)
        return "{page}";
    if (c == kConfirm)
        return "{confirm}";
    if (c == kNewline)
        return "\n";
    if (parameter < 0)
        return "";
    switch (c) {
    case kGlyphCost: return format("{glyph-cost:%d}", parameter);
    case kSoundSelector: return format("{sound-selector:%d}", parameter);
    case kSpacing: return format("{spacing:%d}", parameter >= kSpacingBackLimit ? parameter - 256 : parameter);
    case kSpeakerPause: return format("{speaker-pause:%d}", parameter);
    case kFont:
        if (parameter >> 3)
            return format("{down:%d}", parameter >> 3); // the low bits are checked by the caller's round trip
        if (parameter == 6)
            return "{font:base}";
        if (parameter == 5)
            return "{font:alternate}";
        if (parameter == 4)
            return "{justify:toggle}";
        if (parameter == 7)
            return "{palette:slot=3,bank=upper}";
        return format("{palette:slot=%d,bank=current}", parameter);
    case kPrintHex:
    case kPrintDecimal: {
        std::string digits = parameter < kArguments ? "auto" : std::to_string(parameter / kArguments);
        return std::string(c == kPrintHex ? "{hex" : "{decimal") + format(":arg=%d", parameter % kArguments) +
               ",digits=" + digits + "}";
    }
    case kPrintString:
        return parameter < kArguments ? format("{string:arg=%d}", parameter) : "";
    }
    return "";
}

bool integer(std::string_view text, int lo, int hi, int* out)
{
    if (text.empty() || text.size() > 6)
        return false;
    std::string s(text);
    char* end = nullptr;
    long v = strtol(s.c_str(), &end, 10);
    if (*end || v < lo || v > hi)
        return false;
    *out = (int)v;
    return true;
}

int hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}

// Exactly two hex digits.
bool hex_byte(std::string_view text, int* out)
{
    if (text.size() != 2 || hex_digit(text[0]) < 0 || hex_digit(text[1]) < 0)
        return false;
    *out = hex_digit(text[0]) * 16 + hex_digit(text[1]);
    return true;
}

bool starts(std::string_view text, std::string_view prefix) { return text.substr(0, prefix.size()) == prefix; }

// The bytes of one {token} (its body, without braces); false when it names nothing.
bool token_bytes(std::string_view body, std::vector<uint8_t>* out)
{
    int a = 0, b = 0;
    // {glyph:XX}: a glyph, below 0xE5. {code:XX}: a control from 0xE5 to 0xEB, never the terminator.
    // {code:XX,YY}: a control from 0xEC and its parameter.
    if (starts(body, "glyph:"))
        return hex_byte(body.substr(6), &a) && a < kFirstControl && (out->push_back((uint8_t)a), true);
    if (starts(body, "code:")) {
        std::string_view rest = body.substr(5);
        size_t comma = rest.find(',');
        if (!hex_byte(rest.substr(0, comma), &a) || a < kFirstControl || a == kTerminator)
            return false;
        if ((comma != std::string_view::npos) != (a >= kFirstParameterized))
            return false;
        if (comma != std::string_view::npos && !hex_byte(rest.substr(comma + 1), &b))
            return false;
        out->push_back((uint8_t)a);
        if (comma != std::string_view::npos)
            out->push_back((uint8_t)b);
        return true;
    }
    if (body == "page" || body == "confirm") {
        out->push_back(body == "page" ? kPage : kConfirm);
        return true;
    }
    for (int i = 0; i < 12; i++)
        if (body == kSymbols[i]) {
            out->push_back((uint8_t)(kFirstSymbol + i));
            return true;
        }
    size_t colon = body.find(':');
    if (colon == std::string_view::npos)
        return false;
    std::string_view name = body.substr(0, colon), value = body.substr(colon + 1);
    auto two = [&](uint8_t code, int parameter) {
        out->push_back(code);
        out->push_back((uint8_t)parameter);
        return true;
    };
    if (name == "spacing" && integer(value, kSpacingBackLimit - 256, kSpacingBackLimit - 1, &a))
        return two(kSpacing, a < 0 ? a + 256 : a);
    if (name == "glyph-cost" && integer(value, 0, 255, &a))
        return two(kGlyphCost, a);
    if (name == "sound-selector" && integer(value, 0, 255, &a))
        return two(kSoundSelector, a);
    if (name == "speaker-pause" && integer(value, 0, 255, &a))
        return two(kSpeakerPause, a);
    if (name == "down" && integer(value, 1, 31, &a))
        return two(kFont, a << 3);
    if (name == "font" && (value == "base" || value == "alternate"))
        return two(kFont, value == "base" ? 6 : 5);
    if (name == "justify" && value == "toggle")
        return two(kFont, 4);
    if (name == "palette") {
        if (value == "slot=3,bank=upper")
            return two(kFont, 7);
        if (starts(value, "slot=") && value.size() > 18 && value.substr(value.size() - 13) == ",bank=current" &&
            integer(value.substr(5, value.size() - 18), 0, 3, &a))
            return two(kFont, a);
        return false;
    }
    if ((name == "hex" || name == "decimal") && starts(value, "arg=")) {
        size_t split = value.find(",digits=");
        if (split == std::string_view::npos || !integer(value.substr(4, split - 4), 0, kArguments - 1, &a))
            return false;
        std::string_view digits = value.substr(split + 8);
        if (digits == "auto")
            b = 0;
        else if (!integer(digits, 1, 255 / kArguments, &b))
            return false;
        if (b * kArguments + a > 255)
            return false;
        return two(name == "hex" ? kPrintHex : kPrintDecimal, b * kArguments + a);
    }
    if (name == "string" && starts(value, "arg=") && integer(value.substr(4), 0, kArguments - 1, &a))
        return two(kPrintString, a);
    return false;
}

// Appends the markup's bytes (no terminator); false with why.
bool encode(std::string_view markup, std::vector<uint8_t>* out, std::string* error)
{
    for (size_t at = 0; at < markup.size();) {
        std::string_view rest = markup.substr(at);
        if (starts(rest, "{{") || starts(rest, "}}")) {
            out->push_back(rest[0] == '{' ? kOpenBrace : kCloseBrace);
            at += 2;
        } else if (rest[0] == '{') {
            size_t close = rest.find('}');
            if (close == std::string_view::npos || !token_bytes(rest.substr(1, close - 1), out)) {
                if (error)
                    *error = "text byte " + std::to_string(at) + ": " +
                             (close == std::string_view::npos ? std::string("unclosed markup")
                                                              : "unknown markup " + std::string(rest.substr(0, close + 1)));
                return false;
            }
            at += close + 1;
        } else if (rest[0] == '}') {
            if (error)
                *error = "text byte " + std::to_string(at) + ": a closing brace must be written }}";
            return false;
        } else if (rest[0] == '\n') {
            out->push_back(kNewline);
            at++;
        } else {
            bool found = false;
            for (int code = 0; code < kFirstControl && !found; code++) {
                if (code == kOpenBrace || code == kCloseBrace)
                    continue;
                std::string lit = literal((uint8_t)code);
                if (!lit.empty() && starts(rest, lit)) {
                    out->push_back((uint8_t)code);
                    at += lit.size();
                    found = true;
                }
            }
            if (!found) {
                if (error)
                    *error = "text byte " + std::to_string(at) + ": no glyph for this character";
                return false;
            }
        }
    }
    return true;
}

} // namespace

bool text_to_markup(const uint8_t* s, size_t max, std::string* out, size_t* used)
{
    std::string markup;
    size_t p = 0;
    for (;;) {
        if (p >= max)
            return false; // no terminator
        uint8_t c = s[p];
        if (c == kTerminator) {
            p++;
            break;
        }
        const size_t n = c >= kFirstParameterized ? 2 : 1;
        if (p + n > max)
            return false; // the parameter lies past the end
        std::string piece = named(c, n == 2 ? s[p + 1] : -1);
        std::vector<uint8_t> check;
        if (piece.empty() || !encode(piece, &check, nullptr) || check.size() != n || memcmp(check.data(), s + p, n)) {
            if (c < kFirstControl)
                piece = format("{glyph:%02X}", c);
            else if (n == 2)
                piece = format("{code:%02X,%02X}", c, s[p + 1]);
            else
                piece = format("{code:%02X}", c);
        }
        markup += piece;
        p += n;
    }
    *out = std::move(markup);
    if (used)
        *used = p;
    return true;
}

bool markup_to_text(std::string_view markup, std::vector<uint8_t>* out, std::string* error)
{
    std::vector<uint8_t> bytes;
    if (!encode(markup, &bytes, error))
        return false;
    bytes.push_back(kTerminator);
    *out = std::move(bytes);
    return true;
}

} // namespace evt
