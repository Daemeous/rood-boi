// Lossless dialogue markup for event scripts (E1). The grammar is ported from VS-NativePort's GameTextCodec (CC0, at
// 4b7495a7e): printable characters for the English glyphs ("{{" and "}}" for the brace glyphs), "\n" for a new line,
// named symbols ({music}, {btn:circle}, ...) and controls ({page}, {confirm}, {spacing:N}, {down:N}, {font:base},
// {glyph-cost:N}, {speaker-pause:N}, {decimal:arg=A,digits=D}, ...). Any byte the names do not give back exactly is
// written {glyph:XX} (a glyph, below 0xE5) or {code:XX} / {code:XX,YY} (a control: 0xE5..0xEB alone, never the
// terminator; from 0xEC always with its parameter), so every terminated byte sequence survives
// text -> markup -> text.
//
// The one exception to "the text ends at 0xE7": as in the game's printers (vs_battle_printVariableWidthFont and the
// fixed-width and immediate ones), a control from 0xEC takes the next byte as its parameter whatever it is, so an
// 0xE7 straight after one is a parameter ({code:EC,E7}, {glyph-cost:231}) and the text goes on to the next 0xE7.
#ifndef ROOD_EVENT_TEXT_H
#define ROOD_EVENT_TEXT_H

#include <stddef.h>
#include <stdint.h>
#include <string>
#include <string_view>
#include <vector>

namespace evt {

// The markup of the text at s, up to and including its 0xE7; *used is the bytes read. False when the text has no
// terminator within `max` bytes (a control's parameter past the end counts as none).
bool text_to_markup(const uint8_t* s, size_t max, std::string* markup, size_t* used);
// The markup's bytes, 0xE7 appended. False with "text byte <n>: <why>" (n counts markup bytes).
bool markup_to_text(std::string_view markup, std::vector<uint8_t>* out, std::string* error);

} // namespace evt

#endif
