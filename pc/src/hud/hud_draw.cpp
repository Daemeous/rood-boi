// The HUD layer's renderer (hud_internal.h): the command buffer claims filled
// (lua_api_hud.cpp) drawn over the presented picture (pc_gl_view: not the
// window's side bars) in the foreground draw list, under the modern menus
// (dev_overlay.cpp calls pc_hud_frame before them). Coordinates are the
// game's screen (its display area: 320 x 224 in the field); in widescreen
// the game's 2D is drawn 3/4 as wide about the screen's centre, or about
// the edge its element is anchored to (pc_hw_anchor_packets), and so are
// these; PC_HUD_ANCHOR_PICTURE (the Travel prompt) maps them over the whole picture with square pixels. Text: a
// ui_text style's font file loaded into the dynamic atlas (as the Travel
// prompt's, fast_travel_prompt.cpp), letter-spaced, stretched, and outlined
// by copies around two rings under the fill; fitted text shrinks to keep that
// outline inside its box. Prompt icons: button_prompts.h's images, outlined
// the same way (tinted copies).
#include "view.h"
#include "hud/hud_internal.h"
#include "button_prompts.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "ui_text.h"
#include "ui/ui_draw_internal.h" // the modern menus' fonts and the Items list's icons (read only)
#include "ui/option_peek.h"
#include "ui/option_style.h"
extern "C" float pc_ui_layout_scale(void) __attribute__((weak)); // ui_draw.cpp: the Interface size

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>

extern "C" int pc_gl_view[4], pc_gl_display[4], pc_present_view_n;

namespace {
using hud::Command;
using hud::Style;

// A font file in the dynamic atlas (NULL when missing: ImGui's own font).
ImFont* font_file(const char* path)
{
    struct Loaded {
        std::string path;
        ImFont* font;
    };
    static Loaded loaded[8];
    static int count;
    for (int i = 0; i < count; ++i)
        if (loaded[i].path == path)
            return loaded[i].font;
    ImFont* font = nullptr;
    struct stat st;
    if (stat(path, &st) == 0) {
        ImFontConfig cfg;
        cfg.OversampleH = 2;
        cfg.Flags |= ImFontFlags_NoLoadError;
        font = ImGui::GetIO().Fonts->AddFontFromFileTTF(path, 0.0f, &cfg);
    } else {
        std::fprintf(stderr, "[hud] font %s missing (ImGui's own used)\n", path);
    }
    if (count < 8)
        loaded[count++] = { path, font };
    return font;
}
ImFont* font_of(const Style& st)
{
    if (st.font >= PC_UI_TEXT_STYLES) { // the modern menus' fonts (theme.json's name, label and data files)
        uidraw::ensure_fonts(ui::theme());
        ImFont* f = st.font == PC_UI_TEXT_STYLES ? uidraw::fonts.name
            : st.font == PC_UI_TEXT_STYLES + 1   ? uidraw::fonts.label
                                                 : uidraw::fonts.data;
        return f ? f : ImGui::GetFont();
    }
    int i = st.font >= 0 && st.font < PC_UI_TEXT_STYLES ? st.font : PC_UI_TEXT_LABELS;
    ImFont* f = font_file(pc_ui_text_styles[i].font);
    return f ? f : ImGui::GetFont();
}

// The game's screen in the window: its display area (the field's 320 x 224) is the picture;
// PC_HUD_ANCHOR_PICTURE's coordinates are fractions of it in 320 x 240 with square pixels.
struct Map {
    float vx, vy, vw, vh, gw, gh;
    bool wide;
    float k; // the squeeze (view.h)
    Map()
    {
        vx = (float)pc_gl_view[0], vy = (float)pc_gl_view[1], vw = (float)pc_gl_view[2], vh = (float)pc_gl_view[3];
        const int w = pc_gl_display[2], h = pc_gl_display[3];
        gw = w >= 64 && w <= 1024 ? (float)w : 320.0f;
        gh = h >= 64 && h <= 512 ? (float)h : 224.0f;
        wide = pc_present_view_n != 0, k = pc_view_k(pc_present_view_n);
    }
    float x(float px, int anchor) const
    {
        if (anchor == PC_HUD_ANCHOR_SCREEN)
            return vx + px * vh / 240.0f;
        if (anchor == PC_HUD_ANCHOR_PICTURE)
            return vx + px / 320.0f * vw;
        float f = px / gw;
        if (wide)
            f = anchor == 1 ? f * k : anchor == 2 ? 1.0f - (1.0f - f) * k : 0.5f + (f - 0.5f) * k;
        return vx + f * vw;
    }
    static bool square(int anchor) { return anchor == PC_HUD_ANCHOR_PICTURE || anchor == PC_HUD_ANCHOR_SCREEN; }
    float y(float py, int anchor) const { return vy + py / (square(anchor) ? 240.0f : gh) * vh; }
    // window pixels per game pixel down, and across (widescreen's 3/4 for the game's 2D)
    float down(int anchor) const { return vh / (square(anchor) ? 240.0f : gh); }
    float across(int anchor) const { return square(anchor) ? down(anchor) : vw / gw * k; }
};

// The Interface size (ui_scale; ui_draw.cpp pc_ui_layout_scale) on a claimed element: its commands scaled
// together about a pivot, in window pixels: across, its left edge when it sits in the picture's left third,
// its right edge in the right third, its middle between (down the same), so an element in a corner keeps its
// corner and one in the middle grows about its middle. Text and icons are drawn at the larger size.
struct Xf {
    float px = 0, py = 0, s = 1;
    float x(float v) const { return px + (v - px) * s; }
    float y(float v) const { return py + (v - py) * s; }
};

unsigned rgba(unsigned rgb, float a)
{
    a = a < 0 ? 0 : a > 1 ? 1 : a;
    return ((rgb >> 16) & 255u) | (rgb & 0xFF00u) | ((rgb & 255u) << 16) | ((unsigned)(a * 255.0f + 0.5f) << 24);
}

// The text's advance at `px` (tracking included between letters), in pixels.
float advance(ImFont* font, float px, const char* s, size_t n, float tracking)
{
    float w = 0;
    int letters = 0;
    for (const char* c = s; c < s + n;) {
        unsigned cp;
        int k = ImTextCharFromUtf8(&cp, c, s + n);
        if (k <= 0)
            break;
        w += font->CalcTextSizeA(px, 1e9f, 0, c, c + k).x;
        ++letters;
        c += k;
    }
    return w + (letters > 1 ? (float)(letters - 1) * tracking * px : 0.0f);
}

// One copy of the text with its top-left at (x, y), letter by letter.
void letters(ImDrawList* dl, ImFont* font, float px, float x, float y, unsigned col, const char* s, size_t n,
    float tracking)
{
    for (const char* c = s; c < s + n;) {
        unsigned cp;
        int k = ImTextCharFromUtf8(&cp, c, s + n);
        if (k <= 0)
            break;
        dl->AddText(font, px, ImVec2(x, y), col, c, c + k);
        x += font->CalcTextSizeA(px, 1e9f, 0, c, c + k).x + tracking * px;
        c += k;
    }
}

// A capital H's ink height per pixel of font size (cap: a style's size from a cap height).
float cap_ratio(ImFont* font)
{
    ImFontBaked* baked = font->GetFontBaked(64.0f);
    ImFontGlyph* h = baked ? baked->FindGlyphNoFallback('H') : nullptr;
    return h && h->Y1 > h->Y0 ? (h->Y1 - h->Y0) / 64.0f : 0.7f;
}

// Copies of draw(dx, dy) around two rings r wide (squeezed across), for an outline under the fill.
template <class Draw> void rings(float r, float squeeze, Draw draw)
{
    const int n = 16;
    for (float ring : { r, r * 0.5f })
        for (int i = 0; i < n; ++i) {
            float a = (float)i * 6.2831853f / n;
            draw(std::cos(a) * ring / squeeze, std::sin(a) * ring);
        }
}

void draw_text(ImDrawList* dl, const Map& m, const Command& c, const Style& st, const char* s, const Xf& xf)
{
    ImFont* font = font_of(st);
    float ratio = cap_ratio(font);
    float ky = m.down(c.anchor), kx = m.across(c.anchor);
    float px = (st.cap > 0 ? st.cap / ratio : st.size) * ky;
    float r = st.stroke * ky; // the outline's width
    if (c.fit && c.h > 0) // the capitals and the outline inside the box's height
        px = std::fmin(px, (c.h * ky - 2.0f * r) / ratio);
    if (px < 1)
        return;
    float w = advance(font, px, s, c.length, st.tracking); // at ky in both directions
    float squeeze = st.stretch * kx / ky;                 // then across: the stretch and widescreen's 3/4
    if (c.fit && c.w > 0 && w > 0) // ... and its width (condensed, never wider)
        squeeze = std::fmin(squeeze, std::fmax(c.w * kx - 2.0f * r, 1.0f) / w);
    ImFontBaked* baked = font->GetFontBaked(px);
    float ascent = baked ? baked->Ascent : px * 0.8f, line = baked ? baked->Ascent - baked->Descent : px;
    // middle: the capitals' middle (an H's ink), not the line's
    ImFontGlyph* cap = baked ? baked->FindGlyphNoFallback('H') : nullptr;
    float middle = cap && cap->Y1 > cap->Y0 ? (cap->Y0 + cap->Y1) * 0.5f : line * 0.5f;
    float left, top;
    if (c.fit) { // placed in the box: across by the style's align, the capitals' middle on its middle
        float x0 = m.x(c.x, c.anchor) + r, x1 = m.x(c.x, c.anchor) + c.w * kx - r, ww = w * squeeze;
        left = st.align == hud::ALIGN_CENTRE ? (x0 + x1 - ww) * 0.5f : st.align == hud::ALIGN_RIGHT ? x1 - ww : x0;
        top = m.y(c.y + c.h * 0.5f, c.anchor) - middle;
    } else {
        float gw = w * squeeze / kx; // its width in the game's pixels
        float gx = c.x - (st.align == hud::ALIGN_CENTRE ? gw * 0.5f : st.align == hud::ALIGN_RIGHT ? gw : 0.0f);
        left = m.x(gx, c.anchor), top = m.y(c.y, c.anchor);
        top -= st.anchor == hud::V_MIDDLE ? middle : st.anchor == hud::V_BASELINE ? ascent
            : st.anchor == hud::V_BOTTOM                ? line
                                                        : 0.0f;
    }
    left = std::round(xf.x(left)), top = std::round(xf.y(top));
    px *= xf.s, r *= xf.s;
    int start = dl->VtxBuffer.Size;
    if (r > 0 && st.stroke_alpha > 0) {
        unsigned sc = rgba(st.stroke_color, st.stroke_alpha * c.alpha);
        rings(r, squeeze, [&](float dx, float dy) {
            letters(dl, font, px, left + dx, top + dy, sc, s, c.length, st.tracking);
        });
    }
    letters(dl, font, px, left, top, rgba(c.color, c.alpha), s, c.length, st.tracking);
    for (int i = start; i < dl->VtxBuffer.Size; ++i)
        dl->VtxBuffer[i].pos.x = left + (dl->VtxBuffer[i].pos.x - left) * squeeze;
}

// A prompt icon: left at x, middle at y, h high; the style's stroke outlines it (tinted copies).
void draw_glyph(ImDrawList* dl, const Map& m, const Command& c, const Style* st, const Xf& xf)
{
    float ky = m.down(c.anchor) * xf.s;
    pc_prompt_image g = pc_prompt_glyph(c.button, c.h * ky);
    if (!g.texture || g.h <= 0)
        return;
    ImTextureRef tex = ((ImTextureData*)g.texture)->GetTexRef();
    float left = std::round(xf.x(m.x(c.x, c.anchor))), top = std::round(xf.y(m.y(c.y, c.anchor)) - g.h * 0.5f);
    ImVec2 uv0(g.uv0[0], g.uv0[1]), uv1(g.uv1[0], g.uv1[1]);
    float r = st ? st->stroke * ky : 0.0f;
    if (r > 0 && st->stroke_alpha > 0) {
        unsigned sc = rgba(st->stroke_color, st->stroke_alpha * c.alpha);
        rings(r, 1.0f, [&](float dx, float dy) {
            dl->AddImage(tex, ImVec2(left + dx, top + dy), ImVec2(left + dx + g.w, top + dy + g.h), uv0, uv1, sc);
        });
    }
    dl->AddImage(tex, ImVec2(left, top), ImVec2(left + g.w, top + g.h), uv0, uv1, rgba(c.color, c.alpha));
}

void render(const Command* cmds, int count, const char* text)
{
    if (pc_gl_view[2] <= 0 || pc_gl_view[3] <= 0)
        return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    Map m;
    dl->PushClipRect(ImVec2(m.vx, m.vy), ImVec2(m.vx + m.vw, m.vy + m.vh), true);
    const hud::StyleSlot* styles = hud::styles();
    // the Interface size: each claimed element's pivot from its commands' extent (Xf)
    float scale = pc_ui_layout_scale ? pc_ui_layout_scale() : 1.0f;
    static Xf xfs[PC_HUD_POOL + 1];
    if (scale != 1.0f) {
        static float box[PC_HUD_POOL + 1][4];
        for (auto& b : box)
            b[0] = b[1] = 1e9f, b[2] = b[3] = -1e9f;
        for (int i = 0; i < count; ++i) {
            const Command& c = cmds[i];
            if (!c.group || c.group > PC_HUD_POOL)
                continue;
            float x0 = m.x(c.x, c.anchor), y0 = m.y(c.y, c.anchor);
            float x1 = x0 + std::fmax(c.w, 0.0f) * m.across(c.anchor), y1 = m.y(c.y + std::fmax(c.h, 0.0f), c.anchor);
            if (c.type == hud::CMD_GLYPH) // (y its middle)
                y0 -= c.h * 0.5f * m.down(c.anchor), y1 = y0 + c.h * m.down(c.anchor), x1 = x0 + c.h * m.down(c.anchor);
            else if (c.type == hud::CMD_CIRCLE || c.type == hud::CMD_ICON) { // (x, y the centre; w the radius, h the size)
                float half = (c.type == hud::CMD_CIRCLE ? c.w : c.h * 0.5f) * m.down(c.anchor);
                x1 = x0 + half, y1 = y0 + half, x0 -= half, y0 -= half;
            }
            float* b = box[c.group];
            b[0] = std::fmin(b[0], x0), b[1] = std::fmin(b[1], y0), b[2] = std::fmax(b[2], x1), b[3] = std::fmax(b[3], y1);
        }
        for (int g = 0; g <= PC_HUD_POOL; ++g) {
            const float* b = box[g];
            xfs[g] = Xf{};
            if (g == 0 || b[2] < b[0])
                continue;
            float cx = (b[0] + b[2]) * 0.5f, cy = (b[1] + b[3]) * 0.5f;
            xfs[g].s = scale;
            xfs[g].px = cx < m.vx + m.vw / 3 ? b[0] : cx > m.vx + m.vw * 2 / 3 ? b[2] : cx;
            xfs[g].py = cy < m.vy + m.vh / 3 ? b[1] : cy > m.vy + m.vh * 2 / 3 ? b[3] : cy;
        }
    }
    for (int i = 0; i < count; ++i) {
        const Command& c = cmds[i];
        const Xf& xf = scale != 1.0f && c.group <= PC_HUD_POOL ? xfs[c.group] : xfs[0];
        if (c.type == hud::CMD_TEXT)
            draw_text(dl, m, c, styles[c.style].style, text + c.text, xf);
        else if (c.type == hud::CMD_GLYPH)
            draw_glyph(dl, m, c, c.style < HUD_STYLES ? &styles[c.style].style : nullptr, xf);
        else if (c.type == hud::CMD_CIRCLE && c.w > 0) {
            ImVec2 centre(xf.x(m.x(c.x, c.anchor)), xf.y(m.y(c.y, c.anchor)));
            float r = c.w * m.down(c.anchor) * xf.s, line = c.h * m.down(c.anchor) * xf.s;
            if (line > 0)
                dl->AddCircle(centre, r, rgba(c.color, c.alpha), 0, line);
            else
                dl->AddCircleFilled(centre, r, rgba(c.color, c.alpha));
        } else if (c.type == hud::CMD_ICON && c.h > 0) { // the Items list's icon (window pixels; Frame{dl, 0, 0, 1})
            uidraw::Frame frame{ dl, 0, 0, 1 };
            uidraw::bag_icon(frame, c.button, 0, text + c.text, "", xf.x(m.x(c.x, c.anchor)),
                xf.y(m.y(c.y, c.anchor)), c.h * m.down(c.anchor) * xf.s, rgba(c.color, c.alpha));
        } else if (c.type == hud::CMD_RECT && c.w > 0 && c.h > 0)
            dl->AddRectFilled(ImVec2(xf.x(m.x(c.x, c.anchor)), xf.y(m.y(c.y, c.anchor))),
                ImVec2(xf.x(m.x(c.x, c.anchor) + c.w * m.across(c.anchor)), xf.y(m.y(c.y + c.h, c.anchor))),
                rgba(c.color, c.alpha));
        else if (c.type == hud::CMD_GRADIENT && c.w > 0 && c.h > 0) {
            unsigned a = rgba(c.color, c.alpha), b = rgba(c.color2, c.alpha);
            dl->AddRectFilledMultiColor(ImVec2(xf.x(m.x(c.x, c.anchor)), xf.y(m.y(c.y, c.anchor))),
                ImVec2(xf.x(m.x(c.x, c.anchor) + c.w * m.across(c.anchor)), xf.y(m.y(c.y + c.h, c.anchor))), a,
                c.vertical ? a : b, b, c.vertical ? b : a);
        }
    }
    dl->PopClipRect();
}

void measure(const Style& st, const char* s, size_t n, float* w, float* h)
{
    if (!GImGui || !GImGui->WithinFrameScope) { // (an RPC eval between frames: the atlas is not ours then)
        float size = st.cap > 0 ? st.cap / 0.7f : st.size;
        *w = (float)n * size * (0.55f + st.tracking) * st.stretch;
        *h = size;
        return;
    }
    ImFont* font = font_of(st);
    float size = st.cap > 0 ? st.cap / cap_ratio(font) : st.size;
    float px = 64.0f; // measured large, given in the game's pixels
    *w = advance(font, px, s, n, st.tracking) * (size / px) * st.stretch;
    ImFontBaked* baked = font->GetFontBaked(px);
    *h = (baked ? baked->Ascent - baked->Descent : px) * (size / px);
}

// The icon's width in the game's pixels (square: the picture's).
float glyph_width(int button, float h)
{
    if (!GImGui || !GImGui->WithinFrameScope || pc_gl_view[3] <= 0)
        return h;
    float ky = (float)pc_gl_view[3] / 240.0f;
    pc_prompt_image g = pc_prompt_glyph(button, h * ky);
    return g.texture && g.h > 0 ? g.w / ky : 0.0f;
}

struct Register {
    Register()
    {
        hud::render = ::render;
        hud::measure = ::measure;
        hud::glyph_width = ::glyph_width;
    }
} register_renderer;
} // namespace

// ---- the quick menu's own text (weapon_slots.c) ----
// The weapon slots' labels and hint are text the port adds (no baked image behind them). With ui_text font they are
// set in the labels style, the face the L2 overlay's own words (ITEMS, CHAIN, ...) have: its font, stretch, tracking
// and outline come from the style (pc_ui_text_styles, settings ui_text_labels_*), the cap height is the original
// label's (7) times its size, and the colours are qol_weapon_slots_color0..3. weapon_slots.c queues each line as the
// game draws the overlay; the lines are drawn in the next present (pc_weapon_slots_text_draw, dev_overlay.cpp) and
// last a few vsyncs, so a present between two game frames keeps them.
extern "C" {
extern float pc_qol_weapon_slots_text_cap, pc_qol_weapon_slots_text_dy;
extern int pc_qol_weapon_slots_color[4][3];
unsigned pc_vsync_count(void) __attribute__((weak));
}
namespace {
struct Line {
    char text[64];
    int x, y, align, palette;
    unsigned stamp;
};
Line lines[16];
unsigned drawn_total; // presents that drew the lines
int line_count;
unsigned line_stamp;
const unsigned LINE_LIFE = 3; // vsyncs a line stays drawn after the game last set it
unsigned now() { return pc_vsync_count ? pc_vsync_count() : 0; }
// The labels style's typography (ui_text_labels_*) in the HUD renderer's terms.
hud::Style text_style()
{
    const pc_ui_text_style& labels = pc_ui_text_styles[PC_UI_TEXT_LABELS];
    hud::Style st;
    st.font = PC_UI_TEXT_LABELS;
    st.cap = pc_qol_weapon_slots_text_cap * (labels.size > 0.1f ? labels.size : 0.1f);
    st.stroke = labels.outline ? labels.stroke : 0.0f;
    st.stroke_color = 0;
    st.tracking = labels.tracking;
    st.stretch = labels.stretch > 0.25f ? labels.stretch : 1.0f;
    st.anchor = hud::V_MIDDLE;
    return st;
}
} // namespace

// 1 when the line is queued (the caller does not draw the game's glyphs): ui_text font and a picture to draw in.
// align: 0 left, 1 centre, 2 right; palette 0..3 (white, yellow, orange, dim).
extern "C" int pc_weapon_slots_text_add(const char* utf8, int x, int y, int align, int palette)
{
    if (pc_ui_text != PC_UI_TEXT_FONT || pc_gl_view[2] <= 0 || pc_gl_view[3] <= 0 || !utf8)
        return 0;
    unsigned t = now();
    if (t != line_stamp) { // a new game frame: the lines of the last one are replaced
        line_count = 0;
        line_stamp = t;
    }
    if (line_count == (int)(sizeof lines / sizeof lines[0]))
        return 1;
    Line& l = lines[line_count++];
    std::snprintf(l.text, sizeof l.text, "%s", utf8);
    l.x = x, l.y = y, l.align = align, l.palette = palette < 0 ? 0 : palette > 3 ? 3 : palette;
    l.stamp = t;
    return 1;
}

extern "C" void pc_weapon_slots_text_draw(void)
{
    if (!line_count || pc_ui_text != PC_UI_TEXT_FONT || pc_gl_view[2] <= 0 || pc_gl_view[3] <= 0)
        return;
    if (now() - line_stamp > LINE_LIFE)
        return;
    hud::Style st = text_style();
    ++drawn_total;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    Map m;
    dl->PushClipRect(ImVec2(m.vx, m.vy), ImVec2(m.vx + m.vw, m.vy + m.vh), true);
    for (int i = 0; i < line_count; ++i) {
        const Line& l = lines[i];
        hud::Command c = {};
        c.type = hud::CMD_TEXT;
        c.anchor = 0; // the shortcut overlay is anchored with the centre (BATTLE 5BF94.c)
        c.x = (float)l.x, c.y = (float)l.y + pc_qol_weapon_slots_text_dy;
        c.alpha = 1.0f;
        c.length = (unsigned)std::strlen(l.text);
        const int* rgb = pc_qol_weapon_slots_color[l.palette];
        c.color = (unsigned)(rgb[0] & 255) << 16 | (unsigned)(rgb[1] & 255) << 8 | (unsigned)(rgb[2] & 255);
        st.align = l.align == 1 ? hud::ALIGN_CENTRE : l.align == 2 ? hud::ALIGN_RIGHT : hud::ALIGN_LEFT;
        draw_text(dl, m, c, st, l.text, Xf{});
    }
    dl->PopClipRect();
}

// RPC weapon_slots: {drawn, font, stretch, tracking, stroke, cap, lines}: the labels-style typography the lines are set in
// now (tests: the same as ui_text's labels style), the lines the game set last, and how many presents drew them. Returns
// the length.
extern "C" int pc_weapon_slots_text_json(char* out, int size)
{
    hud::Style st = text_style();
    int n = std::snprintf(out, (size_t)size,
        "{\"drawn\":%u,\"font\":\"%s\",\"stretch\":%.4f,\"tracking\":%.4f,\"stroke\":%.4f,\"cap\":%.4f,\"lines\":[",
        drawn_total, pc_ui_text_styles[PC_UI_TEXT_LABELS].font, st.stretch, st.tracking, st.stroke, st.cap);
    for (int i = 0; i < line_count && now() - line_stamp <= LINE_LIFE && n < size - 100; ++i)
        n += std::snprintf(out + n, (size_t)(size - n), "%s\"%s\"", i ? "," : "", lines[i].text);
    n += std::snprintf(out + n, (size_t)(size - n), "]}");
    return n;
}

// ---- the Option pages' preview readout (option_peek.h) ----
// While Square holds a row's preview the menu's layers are hidden (the game's 2D layer with the classic page's rows,
// the modern shell), so the row's name and value are drawn here, over the presented picture, in the typography that
// page sets its row labels in: the classic look's in the ui_text menu style (its font file and stretch, at the cap
// height of the game's own menu capitals, in capitals when classic_uppercase says so, in the game's 2D proportions);
// the modern look's in the theme's name font at the System page's row-label size and colour. A dim band behind it
// keeps it legible over any room.
extern "C" int pc_ui_menus; // project_settings.cpp
extern "C" void pc_option_peek_draw(void)
{
    const char *label, *value;
    if (!pc_option_peek_text(&label, &value) || pc_gl_view[2] <= 0 || pc_gl_view[3] <= 0)
        return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const unsigned band = IM_COL32(10, 10, 12, 150);
    if (pc_ui_menus) { // the modern System page's row label (ui_system_draw.cpp: fonts.name, 17, bone)
        const ui::Theme& t = ui::theme();
        uidraw::ensure_fonts(t);
        ImFont* font = uidraw::fonts.name ? uidraw::fonts.name : ImGui::GetFont();
        float scale = pc_ui_layout_scale ? pc_ui_layout_scale() : 1.0f;
        uidraw::Frame f{ dl, (float)pc_gl_view[0], (float)pc_gl_view[1], pc_gl_view[3] / 720.0f * scale };
        f.W = pc_gl_view[2] / f.k, f.H = 720.0f / scale;
        const float size = 17, gap = 14;
        float lw = uidraw::measure(f, font, size, label), vw = uidraw::measure(f, font, size, value);
        float w = lw + (value[0] ? gap + vw : 0), x = (f.W - w) * 0.5f, y = f.H - 24 - size - 4;
        dl->AddRectFilled(f.p(x - 12, y - 6), f.p(x + w + 12, y + size + 10), band, f.s(4));
        uidraw::text(f, font, size, x, y, t.bone, label);
        if (value[0])
            uidraw::text(f, font, size, x + lw + gap, y, t.ash, value);
        pc_option_peek_drawn(uidraw::fonts.name ? t.font_name.c_str() : "", f.s(size));
        return;
    }
    // the classic page's row label (classic_options.c: the game's menu font, which ui_text sets in its menu style)
    const pc_ui_text_style& menu = pc_ui_text_styles[PC_UI_TEXT_MENU];
    hud::Style st;
    st.font = PC_UI_TEXT_MENU;
    float measured = pc_ui_text_original_cap(PC_UI_TEXT_MENU);
    st.cap = measured > 0 ? measured : pc_option_peek_classic_cap;
    st.stretch = menu.stretch > 0.25f ? menu.stretch : 1.0f;
    st.align = hud::ALIGN_CENTRE;
    st.anchor = hud::V_BOTTOM;
    std::string text = std::string(label) + (value[0] ? "   " : "") + value;
    if (pc_option_style_int(PC_STYLE_UPPERCASE))
        text = uidraw::upper(text.c_str());
    Map m;
    hud::Command c = {};
    c.type = hud::CMD_TEXT;
    c.anchor = 0; // centred, in the game's 2D proportions (widescreen's 3/4 across)
    c.x = m.gw * 0.5f, c.y = m.gh - pc_option_peek_classic_margin;
    c.alpha = 1.0f;
    c.length = (unsigned)text.size();
    c.color = (unsigned)(pc_option_peek_classic_rgb[0] & 255) << 16 | (unsigned)(pc_option_peek_classic_rgb[1] & 255) << 8
        | (unsigned)(pc_option_peek_classic_rgb[2] & 255);
    float w, h;
    measure(st, text.c_str(), text.size(), &w, &h);
    float pad = 4; // (the game's pixels; the band's width as the text's: measure's across, in the game's 2D proportions)
    dl->AddRectFilled(ImVec2(m.x(c.x - w * 0.5f - pad, 0), m.y(c.y - h - pad * 0.5f, 0)),
        ImVec2(m.x(c.x + w * 0.5f + pad, 0), m.y(c.y + pad * 0.5f, 0)), band, 2 * m.down(0));
    draw_text(dl, m, c, st, text.c_str(), Xf{});
    pc_option_peek_drawn(font_of(st) != ImGui::GetFont() ? menu.font : "", st.cap * m.down(0));
}
