// Modern menu drawing: the shell (ui_shell.cpp) on ImGui's background draw
// list, inside the game picture (pc_gl_view), in 1280x720 / 960x720 layout
// units. The tabs, the command rows and their card, the hints and the pointer
// are here; screens with their own layout draw in their own files
// (ui_equip_draw.cpp, ui_ashley_draw.cpp, ui_system_draw.cpp, ui_abilities_draw.cpp, ui_magick_draw.cpp).
#include "view.h"
#include "ui/ui_draw_internal.h"
#include "ui/ui_setup_state.h"
#include "ui/ui_present_fade.h"
#include "ui/ui_score.h"
#include "ui/ui_workshop.h"
#include <algorithm>
#include "display_confirm.h"
#include "quit_options.h"
#include "ui/map_frame.h"
#include "ui/data_frame.h"
#include "ui/container_frame.h"
#include "ui/ui_settings.h"
#include "button_prompts.h"
#include "imgui_internal.h" /* ImTextCharFromUtf8 */
#include <cmath>
#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <vector>

extern "C" int pc_gl_view[4];
extern "C" int pc_ui_scale __attribute__((weak));         // project_settings.cpp: settings ui_scale (percent)
extern "C" float pc_ui_layout_scale(void);
extern "C" float pc_ui_text_min __attribute__((weak));    // settings ui_text_min (percent of the height)
extern "C" unsigned pc_vsync_count(void) __attribute__((weak));
// gpu_hw.c: the presented picture is the Ashley tab's model view (the presenter shows the world behind it)
extern "C" int pc_hw_present_menu_model(void) __attribute__((weak));
// button prompts' look (project_settings.cpp ui_prompt_*), shared with the Travel prompt
extern "C" float pc_ui_prompt_icon __attribute__((weak)), pc_ui_prompt_gap __attribute__((weak)),
    pc_ui_prompt_tracking __attribute__((weak));

namespace uidraw {

Fonts fonts;

// The layout audit (RPC ui_menu "layout"; pc/tests/ui_scale_smoke.py): every text drawn by a full build, its box in
// layout units as far as the clip rectangle it is drawn under shows it. Off the canvas: a box past the frame's
// W x H; overlapping: two boxes of different strings sharing more than a sliver (both mostly opaque).
struct AuditBox {
    float x0, y0, x1, y1;
    unsigned hash;
    std::string str;
    float line_h = 0; // the line's height before a clip cut it (0: the box's own)
    float h() const { return line_h > 0 ? line_h : y1 - y0; }
};
std::vector<AuditBox> audit_boxes;
// The footer's hints as drawn, right to left: the buttons, the left edge, between the two icons, the right edge, the middle's y.
struct AuditHint {
    int b0, b1;
    float x0, split, x1, y;
};
std::vector<AuditHint> audit_hints;
float audit_w = 0, audit_h = 0, audit_scale = 1;
// Text a clip rectangle cuts at the side (a label wider than the box it is drawn in, or past its edge): a defect,
// counted and reported ("clipped"). Cut above or below is a list's rows scrolling under its edge. The tab strip scrolls
// sideways to keep its current tab in view: audit_side_scroll is on while it draws.
int audit_clipped = 0;
std::string audit_first_clipped;
bool audit_side_scroll = false;

// ---- the page (page_begin / page_end) ----
struct PageState {
    bool on = false;
    int vtx0 = 0, cmd0 = 0, key = -1;
    size_t audit0 = 0;
    ImVec4 window;           // the clip rectangle pushed: the whole page below top (window pixels, unscrolled)
    ImVec4 shown;            // what shows of it: top to bottom (window pixels)
    float top = 0, bottom = 0; // the window in the frame's units
    float scroll = 0, target = 0;
    float fy0 = -1, fy1 = -1; // the focus this build (page units)
    float extent = 0;        // the content's bottom when past 720 (page_extend)
} page;
bool page_window_is(const ImVec4& c)
{
    return page.on && c.x == page.window.x && c.y == page.window.y && c.z == page.window.z && c.w == page.window.w;
}
unsigned audit_hash(const char* s)
{
    unsigned h = 2166136261u;
    for (; *s; ++s)
        h = (h ^ (unsigned char)*s) * 16777619u;
    return h;
}
void frame_h_set(float h);
void audit_text(const Frame& f, float x, float y, float w, float h, unsigned col, const char* str)
{
    if (visual_pass() || (col >> 24) < 128)
        return;
    AuditBox b{x, y, x + w, y + h, audit_hash(str), str, h};
    if (!f.dl->_ClipRectStack.empty() && !page_window_is(f.dl->_ClipRectStack.back())) {
        // what the clip rectangle shows of it (a list's rows scrolled under its edge)
        const ImVec4& c = f.dl->_ClipRectStack.back();
        float cx0 = (c.x - f.ox) / f.k, cy0 = (c.y - f.oy) / f.k, cx1 = (c.z - f.ox) / f.k, cy1 = (c.w - f.oy) / f.k;
        if (!audit_side_scroll && b.y1 > cy0 && b.y0 < cy1 && (b.x0 < cx0 - 0.5f || b.x1 > cx1 + 0.5f)
            && b.x1 > b.x0 + 0.5f && (cx0 > -1e5f && cx1 < 1e5f)
            && !(cx0 <= 0 && cy0 <= 0 && cx1 >= f.W && cy1 >= f.H) && audit_clipped++ == 0)
            audit_first_clipped = str;
        b.x0 = std::fmax(b.x0, cx0), b.y0 = std::fmax(b.y0, cy0), b.x1 = std::fmin(b.x1, cx1), b.y1 = std::fmin(b.y1, cy1);
        // (the outermost clip is the whole window: text past the picture stays counted as past the canvas)
        if (cx0 <= 0 && cy0 <= 0 && cx1 >= f.W && cy1 >= f.H)
            b.x0 = std::fmax(x, -1e6f), b.y0 = y, b.x1 = x + w, b.y1 = y + h;
    }
    if (b.x1 - b.x0 <= 0.5f || b.y1 - b.y0 <= 0.5f)
        return; // clipped away
    if (audit_boxes.size() < 4096)
        audit_boxes.push_back(b);
}

float page_scroll() { return page.on ? page.scroll : 0.0f; }
// the last page's state, for the RPC (ui_menu "layout".page): its scroll, its target, the focus it kept in view
void page_state(float o[6]) { o[0] = page.scroll, o[1] = page.target, o[2] = page.fy0, o[3] = page.fy1, o[4] = page.top, o[5] = page.bottom; }
void note_focus(float y0, float y1)
{
    if (page.on)
        page.fy0 = y0, page.fy1 = y1;
}

void page_begin(const Frame& f, Pointer& m, float top, float bottom, int key)
{
    if (key != page.key)
        page.scroll = page.target = 0;
    page.key = key;
    page.on = f.H < 719.5f;
    if (!page.on) {
        page.scroll = page.target = 0;
        return;
    }
    frame_h_set(720.0f); // (the screens lay out on the page they are designed for)
    page.top = top, page.bottom = bottom;
    page.extent = 0;
    // the whole page (past the window's bottom, not cut to the picture), so the clip rectangles the screen opens
    // inside it keep their full extent until page_end moves them with the scroll and cuts them to the window
    // (page_max_h deep: a page_extend'ed one, the Ashley card under its row, goes past 720)
    ImVec2 a = f.p(0, top), b = f.p(f.W, ui::theme().page_max_h);
    f.dl->PushClipRect(a, b, false);
    page.window = f.dl->_ClipRectStack.back();
    ImVec2 c = f.p(0, bottom);
    page.shown = ImVec4(a.x, a.y, b.x, c.y);
    page.vtx0 = f.dl->VtxBuffer.Size;
    page.cmd0 = f.dl->CmdBuffer.Size - 1; // (the command PushClipRect opened)
    page.audit0 = audit_boxes.size();
    page.fy0 = page.fy1 = -1;
    if (m.ok)
        m.y += page.scroll;
}

void page_extend(float bottom)
{
    if (page.on)
        page.extent = std::fmax(page.extent, std::fmin(bottom, ui::theme().page_max_h - 56.0f));
}

void page_end(const Frame& f, Pointer& m, float dt)
{
    if (!page.on)
        return;
    frame_h_set(f.H);
    if (m.ok)
        m.y -= page.scroll;
    // the focus in view (a margin around it), within the page's body (720 - 56: the screens' lowest bottom)
    float view = page.bottom - page.top;
    float most = std::fmax(std::fmax(720.0f - 56.0f, page.extent) - page.bottom, 0.0f);
    if (page.fy1 > page.fy0) {
        if (page.fy1 + 12 - page.target > page.bottom)
            page.target = page.fy1 + 12 - page.bottom;
        if (page.fy0 - 12 - page.target < page.top)
            page.target = page.fy0 - 12 - page.top;
        if (page.fy1 - page.fy0 + 24 > view) // (taller than the window with its margins: its top, flush)
            page.target = page.fy0 - page.top;
    }
    page.target = std::clamp(page.target, 0.0f, most);
    page.scroll = approach(page.scroll, page.target, dt, ui::theme().focus_grow);
    if (std::fabs(page.scroll - page.target) < 0.25f)
        page.scroll = page.target;
    float shift = page.scroll * f.k;
    for (int i = page.vtx0; i < f.dl->VtxBuffer.Size; ++i)
        f.dl->VtxBuffer[i].pos.y -= shift;
    // the page's clip rectangles (its own, and the lists' inside it) move with it, cut to what shows
    const ImVec4& w = page.shown;
    for (int i = page.cmd0 < 0 ? 0 : page.cmd0; i < f.dl->CmdBuffer.Size; ++i) {
        ImVec4& c = f.dl->CmdBuffer[i].ClipRect;
        c.y = std::fmax(c.y - shift, w.y), c.w = std::fmin(c.w - shift, w.w);
        c.x = std::fmax(c.x, w.x), c.z = std::fmin(c.z, w.z);
        if (c.w < c.y)
            c.w = c.y;
    }
    f.dl->PopClipRect(); // (after: the command it opens for what follows keeps its own rectangle)
    // the audit's boxes: where they show
    size_t keep = page.audit0;
    for (size_t i = page.audit0; i < audit_boxes.size(); ++i) {
        AuditBox b = audit_boxes[i];
        b.y0 -= page.scroll, b.y1 -= page.scroll;
        b.y0 = std::fmax(b.y0, page.top), b.y1 = std::fmin(b.y1, page.bottom);
        if (b.y1 - b.y0 > 0.5f)
            audit_boxes[keep++] = b;
    }
    audit_boxes.resize(keep);
    page.on = false;
}

float text(const Frame& f, ImFont* font, float size, float x, float y, unsigned col, const char* str, float tracking,
    bool measure_only)
{
    if (!font)
        font = ImGui::GetFont();
    float px = std::fmax(f.s(size), text_min_px()), adv = 0;
    for (const char* c = str; *c;) {
        unsigned cp;
        int n = ImTextCharFromUtf8(&cp, c, nullptr);
        if (n <= 0)
            break;
        char one[8] = {};
        for (int i = 0; i < n; ++i)
            one[i] = c[i];
        if (!measure_only)
            f.dl->AddText(font, px, f.p(x + adv, y), col, one);
        adv += font->CalcTextSizeA(px, 1e9f, 0, one).x / f.k + tracking * size;
        c += n;
    }
    if (!measure_only && adv > 0)
        audit_text(f, x, y, adv, px / f.k, col, str);
    return adv;
}

float paragraph_text(const Frame& f, ImFont* font, float size, float x, float y, float max_w, unsigned col, const char* str)
{
    if (!font)
        font = ImGui::GetFont();
    float px = std::fmax(f.s(size), text_min_px()); // (measured at the size it is drawn)
    ImVec2 extent = font->CalcTextSizeA(px, 1e9f, f.s(max_w), str);
    f.dl->AddText(font, px, f.p(x, y), col, str, nullptr, f.s(max_w));
    if (extent.x > 0)
        audit_text(f, x, y, extent.x / f.k, extent.y / f.k, col, str);
    return extent.y / f.k;
}

float text_right(const Frame& f, ImFont* font, float size, float x, float y, unsigned col, const char* str,
    float tracking)
{
    float w = measure(f, font, size, str, tracking);
    text(f, font, size, x - w, y, col, str, tracking);
    return w;
}

std::string fit(const Frame& f, ImFont* font, float size, const char* str, float max_w, float tracking)
{
    if (measure(f, font, size, str, tracking) <= max_w)
        return str;
    std::string s = str;
    const char* dots = "\xe2\x80\xa6";
    while (!s.empty()) {
        // drop one UTF-8 character
        size_t n = s.size() - 1;
        while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80)
            --n;
        s.erase(n);
        while (!s.empty() && s.back() == ' ')
            s.pop_back();
        if (measure(f, font, size, (s + dots).c_str(), tracking) <= max_w)
            break;
    }
    return s + dots;
}

std::string upper(const char* str)
{
    std::string s = str;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 'a' && c <= 'z')
            s[i] = (char)(c - 32);
        else if (c == 0xC3 && i + 1 < s.size()) {
            unsigned char d = (unsigned char)s[i + 1];
            if (d >= 0xA0 && d <= 0xBE && d != 0xB7) // not the division sign
                s[i + 1] = (char)(d - 0x20);
            ++i;
        }
    }
    return s;
}

// The largest distance an approach() of the frame being drawn has still to go
// (pc_ui_draw_at_rest): the glides run on real time, so tests wait for them
// to end instead of counting vsyncs.
static float frame_motion = 0;

float approach(float cur, float target, float dt, float seconds)
{
    if (seconds <= 0)
        return target;
    float a = 1.0f - std::exp(-dt / (seconds / 3.0f));
    float next = cur + (target - cur) * a;
    float left = std::fabs(target - next);
    if (left > frame_motion)
        frame_motion = left;
    return next;
}

float glyph(const Frame& f, int button, float size, float x, float cy, bool measure_only, unsigned tint)
{
    pc_prompt_image g = pc_prompt_glyph(button, f.s(size));
    if (!g.texture || g.h <= 0)
        return 0;
    float w = g.w / f.k, h = g.h / f.k;
    if (!measure_only)
        // ImTextureRef has no ImTextureData* constructor (a pointer would
        // become a raw ImTextureID through the legacy void* one): GetTexRef.
        f.dl->AddImage(((ImTextureData*)g.texture)->GetTexRef(), f.p(x, cy - h * 0.5f), f.p(x + w, cy + h * 0.5f),
            ImVec2(g.uv0[0], g.uv0[1]), ImVec2(g.uv1[0], g.uv1[1]), tint);
    return w;
}

void spinner(const Frame& f, float cx, float cy, float r, unsigned col)
{
    float a = (float)ui_time() * 5.0f;
    f.dl->PathArcTo(f.p(cx, cy), f.s(r), a, a + 4.4f, 20);
    f.dl->PathStroke(col, 0, f.s(1.5f));
}

unsigned fade(unsigned col, float a)
{
    unsigned alpha = (unsigned)((col >> 24) * (a < 0 ? 0 : a > 1 ? 1 : a) + 0.5f);
    return (col & 0x00FFFFFFu) | (alpha << 24);
}

// The model column of the Ashley screen (ui_ashley_draw.cpp lays the screen
// out around it; ashley_bridge.c centres the model on it and sizes it to the
// height). 16:9: between the left rail and the right card, 3/4 of the body's
// height, centred in it: the model is 0.8 of that tall and, a weapon held out
// at his side, about half that wide on each side of his axis, which keeps the
// weapon off the rail's text. 4:3: everything right of the rail, its upper 60%
// (the card goes below it).
// With the card under its row (ashley_card_under, a page): everything right of the rail, down to the
// window's bottom (as it shows unscrolled).
void model_column(const ui::Theme& t, float W, float out[4])
{
    float x0 = t.margin_x + t.rail_width, y0 = t.top + t.tab_height + 22, x1, y1;
    if (ashley_card_under()) {
        x1 = W - t.margin_x;
        y1 = 720.0f / pc_ui_layout_scale() - 52 - 16;
    } else if (W >= 1100) {
        x1 = W - t.margin_x - card_width(W);
        y1 = layout_h() - 40 - 16;
        float h = (y1 - y0) * 0.75f;
        y0 += (y1 - y0 - h) * 0.5f;
        y1 = y0 + h;
    } else {
        x1 = W - t.margin_x;
        y1 = y0 + (layout_h() - 64 - y0) * 0.6f;
    }
    out[0] = x0, out[1] = y0, out[2] = x1 - x0, out[3] = y1 - y0;
}

// (a page, the body shorter than its designed 720, has no room for the card beside the model)
bool ashley_card_under() { return 720.0f / pc_ui_layout_scale() < 719.5f; }

} // namespace uidraw

namespace {
using namespace uidraw;

std::string loaded_name, loaded_label, loaded_data;

// The renderer backends set ImGuiBackendFlags_RendererHasTextures, so the
// atlas is dynamic: fonts load here, inside the frame, at size 0 (any size
// is baked on first use). A theme naming another file swaps that font; a
// missing file keeps ImGui's default font (no assert: NoLoadError).
void load_font(ImFont** font, std::string* loaded, const std::string& path)
{
    if (*loaded == path)
        return;
    *loaded = path;
    ImGuiIO& io = ImGui::GetIO();
    if (*font)
        io.Fonts->RemoveFont(*font);
    *font = nullptr;
    struct stat st;
    if (stat(path.c_str(), &st) != 0) {
        fprintf(stderr, "[ui] font %s missing (default font used)\n", path.c_str());
        return;
    }
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.Flags |= ImFontFlags_NoLoadError;
    *font = io.Fonts->AddFontFromFileTTF(path.c_str(), 0.0f, &cfg);
}
void load_fonts(const ui::Theme& t)
{
    load_font(&fonts.name, &loaded_name, t.font_name);
    load_font(&fonts.label, &loaded_label, t.font_label);
    load_font(&fonts.data, &loaded_data, t.font_data);
}

float ink_x, ink_w, focus_y;
int last_tab = -1;
bool forced = false; // pc_ui_draw_pointer: the next frame's pointer
Pointer forced_pointer;

// The images between two overlay builds (pc_ui_draw_phase): the menus are drawn again,
// visual only, at the image's time. Such a pass reads no input and sends nothing: it takes the last full
// build's pointer with its events spent (hover stays, clicks, moves and the wheel are not repeated).
bool visual = false;
Pointer phase_pointer;
// The menus' own draw list when the presenter takes one picture of them per image (on
// Vulkan): pc_ui_draw_attach puts it right after the background list, where they drew before.
ImDrawList* own_list = nullptr;
bool own_used = false;
// What the last full build drew can be drawn again at an image's time (any shown screen; the Map frame's
// drags, clicks and wheel go to the game from inside its draw, so a visual pass stops before them).
bool phasable = false;
double ahead = 0; // uidraw::phase_ahead
// (not `clock`: the C library's clock() under MinGW makes it ambiguous) The menus' own clock (uidraw::ui_time): the full builds' steps (the simulated display's, not the wall's), for what moves on time alone.
double menu_clock = 0;

} // namespace

void uidraw::ensure_fonts(const ui::Theme& t) { load_fonts(t); }

// The tab strip (the shell's, and the Map frame's with its own pointer
// kinds: a click is a request for the map screen). steps_lit false: the
// L1 / R1 icons dimmed (the pad's L1 / R1 do something else there; the
// clicks still step). Returns its base line.
float uidraw::draw_tabs(const Frame& f, const ui::Theme& t, int cur, Pointer& m, float dt, int mode, bool steps_lit)
{
    bool map = mode == 1, data = mode == 2;
    int tab_kind = map ? (int)PC_UI_MOUSE_MAP_TAB : data ? (int)PC_UI_MOUSE_DATA_TAB : (int)PC_UI_MOUSE_TAB;
    float left = t.margin_x + 44, right = f.W - t.margin_x - 44, y = t.top + 13;
    enum { MAX_TABS = 16 };
    int n = pc_ui_shell_tab_count();
    if (n > MAX_TABS)
        n = MAX_TABS;
    std::string titles[MAX_TABS];
    float widths[MAX_TABS], total = 0;
    for (int i = 0; i < n; ++i)
        titles[i] = upper(pc_ui_shell_tab_title(i));
    // too narrow (a large ui_scale): the letters closer (down to 0.12 em), then the capitals smaller (down to 80 %);
    // what still does not fit scrolls: the tabs at their least gap, the strip moved so the current one shows, and
    // only the tabs that show whole are drawn (none cut at the strip's ends)
    const float least = 22;
    float size = t.tab_size, track = 0.3f;
    auto width_at = [&](float sz, float tr) {
        float w = 0;
        for (int i = 0; i < n; ++i)
            w += measure(f, fonts.label, sz, titles[i].c_str(), tr);
        return w + least * (n - 1);
    };
    if (n > 1 && width_at(size, track) > right - left) {
        while (track > 0.12f + 1e-4f && width_at(size, track) > right - left)
            track = std::fmax(track - 0.03f, 0.12f);
        while (size > t.tab_size * 0.8f + 1e-4f && width_at(size, track) > right - left)
            size = std::fmax(size - 0.5f, t.tab_size * 0.8f);
    }
    for (int i = 0; i < n; ++i)
        total += widths[i] = measure(f, fonts.label, size, titles[i].c_str(), track);
    float gap = n > 1 ? ((right - left) - total) / (n - 1) : 0, x = left;
    float ty = y + (t.tab_size - size) * 0.5f; // (smaller capitals: on the same middle)
    bool strip = n > 1 && gap < least - 1e-3f;
    if (strip) {
        gap = least;
        float cx = left, cur_x0 = left, cur_x1 = left;
        for (int i = 0; i < n; ++i) {
            if (i == cur)
                cur_x0 = cx, cur_x1 = cx + widths[i];
            cx += widths[i] + gap;
        }
        float span = cx - gap - left, room = right - left;
        float shift = std::clamp((cur_x0 + cur_x1) * 0.5f - left - room * 0.5f, 0.0f, std::fmax(span - room, 0.0f));
        x = left - shift;
        f.dl->PushClipRect(f.p(left - 4, t.top), f.p(right + 4, t.top + t.tab_height), true);
        audit_side_scroll = true;
    }
    for (int i = 0; i < n; ++i) {
        if (strip && i != cur && (x < left - 0.5f || x + widths[i] > right + 0.5f)) { // (cut at an end: not drawn)
            x += widths[i] + gap;
            continue;
        }
        bool over = m.hit(tab_kind, i, x - gap * 0.5f, t.top, x + widths[i] + gap * 0.5f, t.top + t.tab_height);
        if (map && m.record && i != cur && !visual)
            pc_ui_map_hit_record(PC_UI_MOUSE_MAP_TAB, i, x - gap * 0.5f, t.top, x + widths[i] + gap * 0.5f,
                t.top + t.tab_height);
        if (data && !visual)
            pc_ui_data_hit_record(PC_UI_MOUSE_DATA_TAB, i, x - gap * 0.5f, t.top, x + widths[i] + gap * 0.5f,
                t.top + t.tab_height);
        if ((map || data) && i == cur && over)
            m.kind = PC_UI_MOUSE_NONE; // the tab the frame is on: nothing to do
        text(f, fonts.label, size, x, ty, i == cur ? t.bone : over ? t.ash : t.dim, titles[i].c_str(), track);
        if (i == cur) {
            if (last_tab < 0)
                ink_x = x, ink_w = widths[i];
            ink_x = approach(ink_x, x, dt, t.tab_slide);
            ink_w = approach(ink_w, widths[i], dt, t.tab_slide);
        }
        x += widths[i] + gap;
    }
    if (strip) {
        f.dl->PopClipRect();
        audit_side_scroll = false;
    }
    float base = t.top + t.tab_height;
    f.dl->AddLine(f.p(t.margin_x, base), f.p(f.W - t.margin_x, base), t.rule, f.s(1));
    f.dl->AddRectFilled(f.p(ink_x, base - 1), f.p(ink_x + ink_w, base + 1), t.accent);
    float tab_cy = y + t.tab_size * 0.5f + 1;
    unsigned step_tint = steps_lit ? 0xFFFFFFFFu : (t.dim | 0xFF000000u), step_text = steps_lit ? t.ash : t.dim;
    float lw = glyph(f, PC_PROMPT_L1, 20, 0, 0, true);
    if (map || data)
        m.hit(tab_kind, pc_ui_shell_step_tab(-1), t.margin_x - 6, t.top, t.margin_x + 34, t.top + t.tab_height);
    else
        m.hit(PC_UI_MOUSE_BUTTON, PC_UI_TAB_PREV, t.margin_x - 6, t.top, t.margin_x + 34, t.top + t.tab_height);
    if (lw > 0)
        glyph(f, PC_PROMPT_L1, 20, t.margin_x + (34 - lw) * 0.5f, tab_cy, false, step_tint);
    else
        text(f, fonts.data, 10, t.margin_x, y + 3, step_text, "L1");
    float rw = glyph(f, PC_PROMPT_R1, 20, 0, 0, true);
    if (map || data)
        m.hit(tab_kind, pc_ui_shell_step_tab(1), f.W - t.margin_x - 34, t.top, f.W - t.margin_x + 6,
            t.top + t.tab_height);
    else
        m.hit(PC_UI_MOUSE_BUTTON, PC_UI_TAB_NEXT, f.W - t.margin_x - 34, t.top, f.W - t.margin_x + 6,
            t.top + t.tab_height);
    if (rw > 0)
        glyph(f, PC_PROMPT_R1, 20, f.W - t.margin_x - 34 + (34 - rw) * 0.5f, tab_cy, false, step_tint);
    else
        text(f, fonts.data, 10, f.W - t.margin_x - 14, y + 3, step_text, "R1");
    return base;
}

namespace {

// The pointer from ImGui's IO in layout units; nothing while an editor
// window or widget has it, or while the shell is held (not ticked).
Pointer read_pointer_live(const Frame& f);
Pointer read_pointer(const Frame& f)
{
    if (visual) {
        Pointer m = phase_pointer;
        m.moved = m.clicked = m.right = false;
        m.wheel = 0;
        m.kind = PC_UI_MOUSE_NONE, m.index = 0;
        return m;
    }
    phase_pointer = read_pointer_live(f);
    return phase_pointer;
}
Pointer read_pointer_live(const Frame& f)
{
    Pointer m;
    ImGuiIO& io = ImGui::GetIO();
    bool shown = pc_setup_active() || pc_ui_loot_visible() || pc_ui_map_visible() || pc_ui_data_visible() || pc_ui_container_visible()
        || (pc_ui_shell_visible() && !pc_ui_shell_holding());
    if (forced) {
        forced = false;
        if (!shown)
            return m;
        return forced_pointer;
    }
    if (!shown || !ImGui::IsMousePosValid()
        || ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) || ImGui::IsAnyItemActive())
        return m;
    m.ok = true;
    m.x = (io.MousePos.x - f.ox) / f.k;
    m.y = (io.MousePos.y - f.oy) / f.k;
    m.moved = io.MouseDelta.x != 0 || io.MouseDelta.y != 0;
    m.clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    m.down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    m.middle = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
    m.shift = io.KeyShift;
    m.right = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    m.wheel = io.MouseWheel;
    return m;
}

// What the pointer did this frame, for the shell's next tick. Hover only
// counts when the pointer moved: a still pointer does not take the focus
// from the keyboard or pad (or follow a list scrolling under it).
void send_pointer(const Pointer& m)
{
    if (!m.ok || visual)
        return;
    // the Loot screen (a direct session) has the pointer while it shows
    void (*mouse)(int, int, int, float) = pc_ui_loot_visible() ? pc_ui_loot_mouse : pc_ui_shell_mouse;
    if (m.kind != PC_UI_MOUSE_NONE)
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (m.right) { // right click: back, as Cross
        mouse(PC_UI_MOUSE_BUTTON, PC_UI_BACK, 1, 0);
        return;
    }
    if (m.clicked && m.kind != PC_UI_MOUSE_NONE)
        mouse(m.kind, m.index, 1, m.wheel);
    else if (m.moved && m.kind != PC_UI_MOUSE_NONE)
        mouse(m.kind, m.index, 0, m.wheel);
    else if (m.wheel != 0)
        mouse(PC_UI_MOUSE_NONE, 0, 0, m.wheel);
}

// The Data frame's pointer: goals and the soft highlight (ui_data.cpp). A
// footer hint is its button's verb.
void send_data_pointer(const Pointer& m)
{
    if (!m.ok || visual)
        return;
    int kind = m.kind == PC_UI_MOUSE_BUTTON ? (int)PC_UI_MOUSE_DATA_BUTTON : m.kind;
    if (kind != PC_UI_MOUSE_NONE && kind != PC_UI_MOUSE_DATA_PANEL)
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (m.right)
        pc_ui_data_mouse(PC_UI_MOUSE_NONE, 0, 0, 0, 1);
    else if (m.clicked)
        pc_ui_data_mouse(kind, m.index, 1, 0, 0);
    else if (m.moved || m.wheel != 0)
        pc_ui_data_mouse(kind, m.index, 0, m.wheel, 0);
}

// The Container screen's pointer: requests and goals, the soft highlight (ui_container.cpp). A
// footer hint is its button's press.
void send_container_pointer(const Pointer& m)
{
    if (!m.ok || visual)
        return;
    int kind = m.kind == PC_UI_MOUSE_BUTTON ? (int)PC_UI_MOUSE_CTR_BUTTON : m.kind;
    if (kind != PC_UI_MOUSE_NONE && kind != PC_UI_MOUSE_CTR_PANEL)
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (m.right)
        pc_ui_ctr_mouse(PC_UI_MOUSE_NONE, 0, 0, 1, 0);
    else if (m.clicked)
        pc_ui_ctr_mouse(kind, m.index, 1, 0, 0);
    else if (m.moved || m.wheel != 0)
        pc_ui_ctr_mouse(kind, m.index, 0, 0, m.wheel);
}

// The Loot screen (a direct session: no tabs): the backdrop, its title where
// the tabs go, its body (ui_loot_draw.cpp) and the footer.
void draw_footer(const Frame& f, const ui::Theme& t, const ScreenOut& out, bool held, Pointer& m);
bool direct_shown = false; // the Loot screen was drawn last frame
bool data_shown = false;   // the Data screen was drawn last frame
void draw_direct(const Frame& f, const ui::Theme& t, float dt)
{
    Pointer m = read_pointer(f);
    ImVec2 v0((float)pc_gl_view[0], (float)pc_gl_view[1]);
    ImVec2 v1((float)(pc_gl_view[0] + pc_gl_view[2]), (float)(pc_gl_view[1] + pc_gl_view[3]));
    f.dl->AddRectFilled(v0, v1, t.ground);
    const char* title = pc_ui_loot_model()->chest ? "CHEST" : "LOOT";
    float y = t.top + 13;
    float w = text(f, fonts.label, t.tab_size, t.margin_x, y, t.bone, title, 0.3f);
    float base = t.top + t.tab_height;
    f.dl->AddLine(f.p(t.margin_x, base), f.p(f.W - t.margin_x, base), t.rule, f.s(1));
    f.dl->AddRectFilled(f.p(t.margin_x, base - 1), f.p(t.margin_x + w, base + 1), t.accent);
    text_right(f, fonts.label, t.label_size, f.W - t.margin_x, y + 3, t.dim, "GADGET BAG", 0.26f);
    ScreenOut out;
    draw_loot(f, t, base + 22, dt, !direct_shown, m, out);
    draw_footer(f, t, out, false, m);
    send_pointer(m);
    direct_shown = true;
    last_tab = -1; // the shell after it places its ink at once
}

// The command rows (left rail) and the focused row's card (right).
void draw_commands(const Frame& f, const ui::Theme& t, float top, float dt, bool fresh, Pointer& m, ScreenOut& out)
{
    float rail = t.rail_width;
    int focus = pc_ui_shell_focus();
    if (fresh)
        focus_y = top + focus * t.row_height;
    focus_y = approach(focus_y, top + focus * t.row_height, dt, t.focus_grow);
    f.dl->AddRectFilledMultiColor(f.p(t.margin_x, focus_y), f.p(t.margin_x + rail, focus_y + t.row_height),
        t.accent_soft, t.accent_soft & 0x00FFFFFFu, t.accent_soft & 0x00FFFFFFu, t.accent_soft);
    f.dl->AddRectFilled(f.p(t.margin_x, focus_y + 8), f.p(t.margin_x + 2, focus_y + t.row_height - 8), t.accent);
    const char *label, *help, *value, *reason, *focus_label = "", *focus_help = "", *focus_reason = nullptr;
    int enabled;
    for (int i = 0; pc_ui_shell_row(i, &label, &help, &value, &enabled, &reason); ++i) {
        float ry = top + i * t.row_height;
        m.hit(PC_UI_MOUSE_ROW, i, t.margin_x, ry, t.margin_x + rail, ry + t.row_height);
        text(f, fonts.name, t.name_size, t.margin_x + 16, ry + (t.row_height - t.name_size) * 0.5f - 2,
            enabled ? t.bone : t.dim, label);
        if (value)
            text(f, fonts.data, 13, t.margin_x + rail - 90, ry + (t.row_height - 13) * 0.5f, t.bone, value);
        f.dl->AddLine(f.p(t.margin_x, ry + t.row_height), f.p(t.margin_x + rail, ry + t.row_height), t.rule, f.s(1));
        if (i == focus)
            focus_label = label, focus_help = help ? help : "", focus_reason = reason;
    }
    float cw = card_width(f.W), cx = f.W - t.margin_x - cw;
    ImFont* body = fonts.name ? fonts.name : ImGui::GetFont();
    // laid out from the text as drawn (larger with ui_text_min or the Interface size): the rule and the reason
    // sit under the help, and the card is as tall as they need; at the defaults the fixed 150 / 200 hold
    float body_px = std::fmax(f.s(t.body_size), text_min_px());
    float help_h = *focus_help ? body->CalcTextSizeA(body_px, 1e9f, f.s(cw - 40), focus_help).y / f.k : 0.0f;
    float rule_y = std::fmax(top + 140, top + 58 + help_h + 12);
    float reason_h = focus_reason ? body->CalcTextSizeA(body_px, 1e9f, f.s(cw - 50), focus_reason).y / f.k : 0.0f;
    float ch = focus_reason ? std::fmax(200.0f, rule_y + 16 + reason_h + 14 - top) : std::fmax(150.0f, 58 + help_h + 16);
    f.dl->AddRectFilled(f.p(cx, top), f.p(cx + cw, top + ch), t.panel);
    f.dl->AddRect(f.p(cx, top), f.p(cx + cw, top + ch), t.rule, 0.0f, f.s(1));
    text(f, fonts.name, 25, cx + 20, top + 18, t.bone, focus_label);
    paragraph_text(f, body, t.body_size, cx + 20, top + 58, cw - 40, t.ash, focus_help);
    if (focus_reason) {
        // a greyed row still opens (the game's screen greys what is off); say why it is greyed
        f.dl->AddLine(f.p(cx + 20, rule_y), f.p(cx + cw - 20, rule_y), t.rule, f.s(1));
        f.dl->AddRectFilled(f.p(cx + 20, rule_y + 16), f.p(cx + 22, rule_y + 16 + std::fmax(t.body_size + 4, reason_h)), t.gold);
        paragraph_text(f, body, t.body_size, cx + 30, rule_y + 16, cw - 50, t.gold, focus_reason);
    }
    out.hint(PC_PROMPT_CIRCLE, -1, "Select", PC_UI_CONFIRM);
    out.hint(PC_PROMPT_CROSS, -1, "Close", PC_UI_BACK);
    out.hint(PC_PROMPT_TRIANGLE, -1, "Exit menu", PC_UI_EXIT);
}

// Turning the model: a left drag that starts over it (the mouse), or test
// pointers sent with the button down (one drag per source).
struct Drag {
    bool on = false;
    float x = 0, y = 0;
} mouse_drag, rpc_drag;
void drag_model(const Pointer& m, const float r[4])
{
    if (visual)
        return; // (the full build turned the model)
    Drag& d = m.rpc ? rpc_drag : mouse_drag;
    bool inside = m.ok && m.x >= r[0] && m.x < r[0] + r[2] && m.y >= r[1] && m.y < r[1] + r[3];
    if (inside || d.on)
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    if (!m.ok || !m.down) {
        if (m.ok || m.rpc)
            d.on = false;
        return;
    }
    if (!d.on) {
        if (inside && (m.rpc || m.clicked))
            d.on = true, d.x = m.x, d.y = m.y;
        return;
    }
    pc_ui_shell_model_drag(m.x - d.x, m.y - d.y);
    d.x = m.x, d.y = m.y;
}

// A hint's icon (x the text size), its gap to the verb and the verb's tracking: settings ui_prompt_icon, _gap,
// _tracking (project_settings.cpp; the Travel prompt shares them). Probes without the settings: their defaults.
float prompt_icon() { return &pc_ui_prompt_icon ? std::fmin(std::fmax(pc_ui_prompt_icon, 0.5f), 4.0f) : 1.6f; }
float prompt_gap() { return &pc_ui_prompt_gap ? std::fmin(std::fmax(pc_ui_prompt_gap, 0.0f), 200.0f) : 9.0f; }
float prompt_tracking() { return &pc_ui_prompt_tracking ? pc_ui_prompt_tracking : 0.22f; }

// Hints (bottom right, the main session's prompt icons and our own verbs) and
// the crumb (bottom left).
void draw_footer(const Frame& f, const ui::Theme& t, const ScreenOut& out, bool held, Pointer& m)
{
    float hx = f.W - t.margin_x, hy = f.H - 40, icon = t.hint_size * prompt_icon(), cy = hy + t.hint_size * 0.5f;
    unsigned col = held ? t.dim : t.ash;
    for (int i = out.hint_count - 1; i >= 0; --i) {
        const Hint& h = out.hints[i];
        // a hint without a verb is an icon of the group on its right ("○ △ □ SET ON THAT BUTTON")
        std::string verb = upper(h.verb);
        float right = hx;
        float vw = verb.empty() ? 0 : measure(f, fonts.label, t.hint_size, verb.c_str(), prompt_tracking());
        float sp = verb.empty() ? 0 : prompt_gap();
        float gw1 = h.b1 >= 0 ? glyph(f, h.b1, icon, 0, 0, true) : 0;
        float gw0 = glyph(f, h.b0, icon, 0, 0, true);
        float left = hx - vw - sp - gw1 - (gw1 > 0 ? 3 : 0) - gw0;
        // (the leftmost hints give way when the text is large: the crumb keeps a little room and nothing is drawn on it)
        if (i < out.hint_count - 1 && left < t.margin_x + 120)
            break;
        bool over = m.over(left - 4, hy - 8, right + 4, hy + t.hint_size + 8);
        unsigned c = over ? t.bone : col;
        float split = left + gw0 + 1.5f; // between the two icons
        if (over && h.pad)
            m.hit(PC_UI_MOUSE_WS_PAD, h.b1 >= 0 && m.x >= split ? h.b1 : h.b0, left - 4, hy - 8, right + 4, hy + t.hint_size + 8);
        else if (over)
            m.hit(PC_UI_MOUSE_BUTTON, (int)h.bits, left - 4, hy - 8, right + 4, hy + t.hint_size + 8);
        if (!visual)
            audit_hints.push_back({h.b0, h.b1, left, split, right, cy});
        hx -= vw;
        if (!verb.empty())
            text(f, fonts.label, t.hint_size, hx, hy, c, verb.c_str(), prompt_tracking());
        hx -= sp;
        if (h.b1 >= 0) {
            hx -= gw1;
            glyph(f, h.b1, icon, hx, cy);
            hx -= 3;
        }
        hx -= gw0;
        glyph(f, h.b0, icon, hx, cy);
        hx -= i > 0 && !out.hints[i - 1].verb[0] ? 8 : 26;
    }
    // the crumb: what fits left of the hints (the tail always shows)
    float x = t.margin_x;
    if (!out.crumb.empty() || !out.crumb_tail.empty()) {
        std::string tail = upper(out.crumb_tail.c_str());
        float tw = tail.empty() ? 0 : measure(f, fonts.label, t.hint_size, tail.c_str(), 0.18f);
        float room = hx + 26 - 24 - x - tw - (held || out.busy ? 90 : 0);
        std::string c = fit(f, fonts.label, t.hint_size, upper(out.crumb.c_str()).c_str(), room, 0.18f);
        x += text(f, fonts.label, t.hint_size, x, hy, t.dim, c.c_str(), 0.18f);
        x += text(f, fonts.label, t.hint_size, x, hy, t.dim, tail.c_str(), 0.18f) + 18;
    }
    if (held || out.busy) {
        spinner(f, x + 6, cy, 5.5f, t.gold);
        text(f, fonts.label, t.hint_size, x + 18, hy, t.gold, "LOADING", 0.22f);
    }
}

} // namespace

extern "C" void pc_ui_draw_pointer(float x, float y, int click, int right, float wheel, int down, int middle,
    int shift)
{
    forced = true;
    forced_pointer = Pointer();
    forced_pointer.ok = true;
    forced_pointer.rpc = true;
    forced_pointer.down = down != 0;
    forced_pointer.middle = middle != 0;
    forced_pointer.shift = shift != 0;
    forced_pointer.x = x, forced_pointer.y = y;
    forced_pointer.moved = true;
    forced_pointer.clicked = click != 0;
    forced_pointer.right = right != 0;
    forced_pointer.wheel = wheel;
}

// The modern menus' scale (settings ui_scale) as far as the picture holds the smallest layout the screens are laid out
// for (theme layout_min_w x layout_min_h): 1 at 100 %; the layout is then 720 / scale high and the picture's width
// over that wide. A picture too narrow for the size asked for gets the largest that fits (4:3: about 133 %).
extern "C" float pc_ui_layout_scale(void)
{
    float s = &pc_ui_scale ? std::clamp(pc_ui_scale, 100, 175) / 100.0f : 1.0f;
    if (s <= 1.0f || pc_gl_view[2] <= 0 || pc_gl_view[3] <= 0)
        return 1.0f;
    const ui::Theme& t = ui::theme();
    float W = pc_gl_view[2] * 720.0f / pc_gl_view[3]; // the width at 100 %
    s = std::fmin(s, std::fmin(W / std::fmax(t.layout_min_w, 320.0f), 720.0f / std::fmax(t.layout_min_h, 240.0f)));
    return std::fmax(s, 1.0f);
}

namespace {
float frame_h = 720; // uidraw::layout_h: the frame being drawn
float last_page_scroll = 0; // the page scroll of the last full build (the model columns follow it)
}
float uidraw::last_scroll() { return last_page_scroll; }
float uidraw::layout_h() { return frame_h; }
void uidraw::frame_h_set(float h) { frame_h = h; }
float uidraw::text_min_px()
{
    float m = &pc_ui_text_min ? std::clamp(pc_ui_text_min, 0.0f, 10.0f) : 0.0f;
    return m > 0 && pc_gl_view[3] > 0 ? pc_gl_view[3] * m / 100.0f : 0.0f;
}

// The model column in 100 % layout units (ashley_bridge.c / model_host.c place the game's model from it).
extern "C" void pc_ui_draw_model_column(float out[4])
{
    float s = pc_ui_layout_scale(), keep = frame_h;
    frame_h = 720.0f / s;
    if (s > 1.0f && 720.0f / s < 719.5f)
        frame_h = 720.0f; // (the Ashley screen's body is a page then: laid out on 720, moved by its scroll)
    model_column(ui::theme(), pc_view_logical_w(pc_view_n()) / s, out);
    if (!uidraw::ashley_card_under()) // (else the column stands apart from the page: fixed)
        out[1] -= last_page_scroll;
    frame_h = keep;
    for (int i = 0; i < 4; ++i)
        out[i] *= s;
}

// The layout audit of the last full build (RPC ui_menu "layout").
extern "C" void pc_ui_draw_layout_json(char* out, unsigned size)
{
    int offscreen = 0, overlaps = 0;
    std::string first_off, first_overlap;
    for (size_t i = 0; i < audit_boxes.size(); ++i) {
        const AuditBox& a = audit_boxes[i];
        if (a.x0 < -1 || a.y0 < -1 || a.x1 > audit_w + 1 || a.y1 > audit_h + 1) {
            if (!offscreen++)
                first_off = a.str;
        }
        for (size_t j = i + 1; j < audit_boxes.size(); ++j) {
            const AuditBox& b = audit_boxes[j];
            if (a.hash == b.hash)
                continue;
            float w = std::fmin(a.x1, b.x1) - std::fmax(a.x0, b.x0), h = std::fmin(a.y1, b.y1) - std::fmax(a.y0, b.y0);
            // more than a sliver: the ink's boxes are the lines' (their leading touches the next line's);
            // measured against the whole lines, as a clip edge can leave a line only a sliver tall
            if (w > 2 && h > std::fmin(a.h(), b.h()) * 0.35f) {
                if (!overlaps++)
                    first_overlap = a.str + " / " + b.str;
            }
        }
    }
    std::string hints;
    for (const AuditHint& h : audit_hints) {
        char one[96];
        std::snprintf(one, sizeof one, "%s[%d,%d,%.1f,%.1f,%.1f,%.1f]", hints.empty() ? "" : ",", h.b0, h.b1, h.x0, h.split, h.x1, h.y);
        hints += one;
    }
    float pg[6];
    uidraw::page_state(pg);
    auto esc = [](const std::string& s) {
        std::string o;
        for (char c : s)
            if (c == '"' || c == '\\')
                o += '\\', o += c;
            else if ((unsigned char)c >= 32)
                o += c;
        return o;
    };
    std::snprintf(out, size,
        "{\"scale\":%g,\"w\":%g,\"h\":%g,\"text_min_px\":%g,\"texts\":%d,\"offscreen\":%d,\"overlaps\":%d,\"clipped\":%d,\"first_clipped\":\"%s\","
        "\"first_offscreen\":\"%s\",\"first_overlap\":\"%s\",\"page\":[%g,%g,%g,%g,%g,%g],\"hints\":[%s]}",
        audit_scale, audit_w, audit_h, uidraw::text_min_px(), (int)audit_boxes.size(), offscreen, overlaps, audit_clipped,
        esc(audit_first_clipped).substr(0, 80).c_str(), esc(first_off).substr(0, 80).c_str(), esc(first_overlap).substr(0, 120).c_str(), pg[0], pg[1], pg[2], pg[3],
        pg[4], pg[5], hints.c_str());
}

extern "C" int pc_ui_shell_wants_mouse(void)
{
    if ((!pc_ui_shell_drawn() && !pc_ui_loot_visible() && !pc_ui_map_visible() && !pc_ui_data_visible()
            && !pc_ui_container_visible())
        || pc_gl_view[2] <= 0
        || pc_gl_view[3] <= 0 || !ImGui::IsMousePosValid())
        return 0;
    ImVec2 p = ImGui::GetIO().MousePos;
    return p.x >= pc_gl_view[0] && p.y >= pc_gl_view[1] && p.x < pc_gl_view[0] + pc_gl_view[2]
        && p.y < pc_gl_view[1] + pc_gl_view[3];
}

extern "C" int pc_option_peek_active(void) __attribute__((weak)); // option_peek.h
static void draw_frame(float dt);
// The last drawn frame's glides (approach) were all within this of their targets.
static const float AT_REST = 0.01f;
static bool last_at_rest = true;

// The menus' own list, empty, for this build (its clip and texture as ImGui sets up the background list's).
static ImDrawList* begin_own_list()
{
    if (!own_list) {
        own_list = IM_NEW(ImDrawList)(ImGui::GetDrawListSharedData());
        own_list->_OwnerName = "##ModernMenus";
    }
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    own_list->_ResetForNewFrame();
    own_list->_SetPixelDensity(viewport->FramebufferScale.x);
    own_list->PushTexture(ImGui::GetIO().Fonts->TexRef);
    own_list->PushClipRect(viewport->Pos, ImVec2(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y), false);
    return own_list;
}

// A full build would draw a screen that can be drawn again at an image's time.
static bool phasable_now()
{
    if (pc_option_peek_active && pc_option_peek_active())
        return false;
    if ((!pc_setup_active() && !pc_ui_shell_drawn() && !pc_ui_loot_visible() && !pc_ui_map_visible() && !pc_ui_data_visible()
            && !pc_ui_container_visible())
        || pc_gl_view[2] <= 0 || pc_gl_view[3] <= 0)
        return false;
    return true; // (the Map frame too: its drags, clicks and wheel are the full build's, ui_map_draw.cpp)
}

extern "C" void pc_ui_draw_frame_ex(float dt, int own)
{
    own_used = own != 0;
    if (own_used)
        begin_own_list();
    phasable = own_used && phasable_now();
    menu_clock += ahead + dt; // (the phases' steps since the last build, then this one's: the build's step leaves out what they ran)
    ahead = 0;
    uidraw::frame_motion = 0;
    draw_frame(dt);
    last_at_rest = uidraw::frame_motion <= AT_REST;
}

extern "C" void pc_ui_draw_frame(float dt) { pc_ui_draw_frame_ex(dt, 0); }

bool uidraw::visual_pass() { return visual; }

double uidraw::phase_ahead() { return ahead; }

double uidraw::ui_time() { return menu_clock + ahead; }

extern "C" int pc_ui_draw_at_rest(void) { return last_at_rest; }

extern "C" int pc_ui_draw_phasable(void) { return phasable && own_used; }

// The overlay's context goes (dev_overlay.cpp pc_overlay_shutdown, before ImGui::DestroyContext): the menus' own list
// (made against the context's shared draw data) with it.
extern "C" void pc_ui_draw_shutdown(void)
{
    if (own_list)
        IM_DELETE(own_list);
    own_list = nullptr;
    own_used = false, phasable = false;
}

extern "C" const void* pc_ui_draw_own_list(void) { return own_used ? own_list : nullptr; }

extern "C" int pc_ui_draw_phase(float dt)
{
    if (!phasable || !own_used || !own_list)
        return 0;
    begin_own_list();
    float motion = uidraw::frame_motion;
    ahead += dt;
    visual = true;
    draw_frame(dt);
    visual = false;
    uidraw::frame_motion = motion; // (pc_ui_draw_at_rest is the full build's)
    own_list->_PopUnusedDrawCmd();
    return 1;
}

extern "C" void pc_ui_draw_attach(void)
{
    if (!own_used || !own_list)
        return;
    ImDrawData* data = ImGui::GetDrawData();
    if (!data || !data->Valid)
        return;
    int before = data->CmdLists.Size;
    data->AddDrawList(own_list); // (nothing when it is empty)
    if (data->CmdLists.Size == before)
        return;
    // Where the menus drew before: the first list after the background one (under the windows and the foreground).
    const ImDrawList* background = ((ImGuiViewportP*)ImGui::GetMainViewport())->BgFgDrawLists[0];
    int at = 0;
    for (int i = 0; i < before; i++)
        if (data->CmdLists[i] == background)
            at = i + 1;
    for (int i = data->CmdLists.Size - 1; i > at; i--)
        data->CmdLists[i] = data->CmdLists[i - 1];
    data->CmdLists[at] = own_list;
}

static void draw_frame(float dt)
{
    // the System pages' save debounce (ui_settings.cpp): every frame, shell up or not
    if (!visual)
        pc_ui_settings_tick(ImGui::GetTime());
    if (pc_option_peek_active && pc_option_peek_active())
        return; // the Option pages' preview: the menu steps aside for the live 3D view (option_peek.h)
    if ((!pc_setup_active() && !pc_ui_shell_drawn() && !pc_ui_loot_visible() && !pc_ui_map_visible() && !pc_ui_data_visible()
            && !pc_ui_container_visible())
        || pc_gl_view[2] <= 0
        || pc_gl_view[3] <= 0) {
        last_tab = -1; // the next open places the ink and focus at once
        direct_shown = false;
        data_shown = false;
        clear_system_confirm();
        forced = false; // a test pointer is for a shown shell only
        return;
    }
    const ui::Theme& t = ui::theme();
    load_fonts(t);
    if (pc_setup_active()) { // the first-run setup (ui_setup_draw.cpp): the whole window, no game picture yet
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        // (ui_scale as far as the window holds it: pc_ui_layout_scale goes by the game's picture)
        const float asked = &pc_ui_scale ? std::clamp(pc_ui_scale, 100, 175) / 100.0f : 1.0f;
        const float wide = std::fmax(size.x * 720.0f / std::fmax(size.y, 1.0f), 960.0f);
        const float scale = std::fmax(1.0f, std::fmin(asked, std::fmin(wide / std::fmax(t.layout_min_w, 320.0f), 720.0f / std::fmax(t.layout_min_h, 240.0f))));
        const float k = std::fmin(size.y / 720.0f, size.x / 960.0f) * scale;
        const Frame f{own_used ? own_list : ImGui::GetBackgroundDrawList(), 0, 0, k, size.x / k, size.y / k};
        frame_h = f.H;
        if (!visual) {
            audit_boxes.clear(), audit_hints.clear(), audit_clipped = 0, audit_first_clipped.clear();
            audit_w = f.W, audit_h = f.H, audit_scale = scale;
        }
        Pointer m = read_pointer(f);
        setup::draw(f, t, dt, m);
        last_tab = -1;
        return;
    }
    Frame f;
    f.dl = own_used ? own_list : ImGui::GetBackgroundDrawList();
    // the Map frame keeps 100 %: its cut-out is the game's own map picture's place (MENU5 draws it while it loads and fades)
    float scale = pc_ui_map_visible() && !pc_ui_shell_drawn() && !pc_ui_loot_visible() ? 1.0f : pc_ui_layout_scale();
    f.k = pc_gl_view[3] / 720.0f * scale;
    f.W = pc_gl_view[2] / f.k;
    f.H = 720.0f / scale;
    frame_h = f.H;
    if (!visual) {
        audit_boxes.clear();
        audit_hints.clear();
        audit_clipped = 0, audit_first_clipped.clear();
        audit_w = f.W, audit_h = f.H, audit_scale = scale;
    }
    f.ox = (float)pc_gl_view[0];
    f.oy = (float)pc_gl_view[1];
    if (!pc_ui_shell_drawn())
        clear_system_confirm();
    if (pc_ui_loot_visible()) {
        draw_direct(f, t, dt);
        return;
    }
    direct_shown = false;
    Pointer m = read_pointer(f);
    // the Map frame: the game's map screen with the shell's chrome around it
    // (ui_map_draw.cpp), while its MENU5 run is fresh
    if (pc_ui_map_visible() && !pc_ui_shell_drawn()) {
        int tab = pc_ui_shell_tab();
        draw_map_frame(f, t, dt, m);
        last_tab = tab;
        data_shown = false;
        return;
    }
    // the native Container screen: MENU7's container run framed and MENUD native
    // (ui_container_draw.cpp); its save list is the Data screen's (below)
    if (pc_ui_container_visible() && !pc_ui_shell_drawn()) {
        ScreenOut out;
        draw_container_frame(f, t, dt, m, out);
        draw_footer(f, t, out, false, m);
        send_container_pointer(m);
        data_shown = false;
        last_tab = -1;
        return;
    }
    // the native Data screen: the game's save / load screen (MENU7) drawn
    // natively from its published state (ui_data_draw.cpp), while fresh
    if (pc_ui_data_visible() && !pc_ui_shell_drawn()) {
        int tab = pc_ui_shell_tab();
        ScreenOut out;
        static float data_fade = 0;
        if (!data_shown) {
            last_tab = -1; // the tab ink at once
            data_fade = 0;
        }
        data_shown = true;
        draw_data_frame(f, t, dt, m, out);
        draw_footer(f, t, out, false, m);
        // Fade the picture and footer together at the file menu's gain.
        float duration = t.data_load_fade;
        bool vk_fade = fade_in_presenter(DataLoadFade, out.fade, duration, 0.0f);
        float step = duration > 0 ? dt / duration : 1.0f;
        data_fade += std::clamp(out.fade - data_fade, -step, step);
        if (vk_fade || data_fade > 0) {
            int first = f.dl->VtxBuffer.Size;
            f.dl->AddRectFilled(f.p(0, 0), f.p(f.W, f.H), fade(0xFF000000u, vk_fade ? 1.0f : data_fade));
            if (vk_fade)
                fade_vertices(DataLoadFade, f.dl, first, f.dl->VtxBuffer.Size);
        }
        send_data_pointer(m);
        last_tab = tab;
        return;
    }
    data_shown = false;
    bool held = pc_ui_shell_holding() && !pc_ui_shell_visible();

    // backdrop over the game picture: the ground colour at the menus' opacity (ui_menu_opacity; ui_theme.cpp).
    // The Ashley tab's model view: the bridge freezes the world and has the game draw the model alone
    // over a flat tile (ashley_bridge.c clear_behind); the presenter puts the picture of the world it
    // kept before under this same ground, in place of the tile, around the model (gl_present.c "The
    // modern menu's backdrop"; the post stack runs neutral on those pictures, so the model is never
    // graded). While the presented picture is one of those (gpu_hw.c pc_hw_present_menu_model) the
    // ground is already there: none here, the model at full strength, the tab as see-through as the
    // others. The drag works only while the bridge's snapshot is fresh (filled within the last few
    // vsyncs: the game ticks every 1 to 4).
    const pc_ui_ashley* ash = pc_ui_shell_ashley();
    bool fresh_snapshot = !pc_vsync_count || pc_vsync_count() - ash->tick <= 8;
    bool model = pc_ui_shell_visible() && pc_ui_shell_screen() == PC_UI_SCREEN_ASHLEY && ash->model == 2
        && fresh_snapshot && ash->model_rect[2] > 0 && ash->model_rect[3] > 0;
    ImVec2 v0((float)pc_gl_view[0], (float)pc_gl_view[1]);
    ImVec2 v1((float)(pc_gl_view[0] + pc_gl_view[2]), (float)(pc_gl_view[1] + pc_gl_view[3]));
    if (!(pc_hw_present_menu_model && pc_hw_present_menu_model()))
        f.dl->AddRectFilled(v0, v1, t.ground);
    float foe_rect[4], ash_rect[4];
    for (int i = 0; i < 4; ++i)
        ash_rect[i] = ash->model_rect[i] / pc_ui_layout_scale(); // (the host's rectangle is in 100 % units)
    if (model)
        drag_model(m, ash_rect);
    else if (pc_ui_shell_score_shown() && bestiary_model_shown(foe_rect)) // the Bestiary's viewer (ui_score_draw.cpp)
        drag_model(m, foe_rect);
    else
        mouse_drag.on = rpc_drag.on = false;

    // the Score screen (System > Score, ui_score_draw.cpp): the whole view, its sections where the tabs go
    if (pc_ui_shell_score_shown()) {
        ScreenOut out;
        pc_ui_score_view sv;
        pc_ui_score_view_get(&sv);
        page_begin(f, m, 0, f.H - 52, 0x7000 + sv.mode * 8 + sv.viewer); // (the whole screen scrolls when short)
        draw_score(f, t, dt, m, out);
        if (!visual)
            last_page_scroll = page_scroll();
        page_end(f, m, dt);
        draw_footer(f, t, out, held, m);
        send_pointer(m);
        last_tab = pc_ui_shell_tab();
        return;
    }
    // tabs
    int cur = pc_ui_shell_tab();
    float base = draw_tabs(f, t, cur, m, dt, false);
    float top = base + 22;
    bool fresh = cur != last_tab;
    ScreenOut out;
    page_begin(f, m, base + 1, f.H - 52, cur * 64 + pc_ui_shell_screen());
    if (pc_ui_shell_screen() == PC_UI_SCREEN_EQUIPMENT)
        draw_equipment(f, t, top, dt, fresh, m, out);
    else if (pc_ui_shell_screen() == PC_UI_SCREEN_ASHLEY)
        draw_ashley(f, t, top, dt, fresh, model, m, out);
    else if (pc_ui_shell_screen() == PC_UI_SCREEN_SYSTEM)
        draw_system(f, t, top, dt, fresh, m, out);
    else if (pc_ui_shell_screen() == PC_UI_SCREEN_ABILITIES)
        draw_abilities(f, t, top, dt, fresh, m, out);
    else if (pc_ui_shell_screen() == PC_UI_SCREEN_MAGICK)
        draw_magick(f, t, top, dt, fresh, m, out);
    else if (pc_ui_shell_screen() == PC_UI_SCREEN_ITEMS)
        draw_items(f, t, top, dt, fresh, m, out);
    else
        draw_commands(f, t, top, dt, fresh, m, out);
    if (!visual)
        last_page_scroll = page_scroll();
    page_end(f, m, dt);
    if (pc_ui_shell_screen() == PC_UI_SCREEN_ASHLEY)
        draw_ashley_model_notes(f, t, model);
    draw_system_confirm(f, t, dt, m, out);
    draw_footer(f, t, out, held, m);
    send_pointer(m);
    last_tab = cur;
}

extern "C" void pc_ui_menus_editor_row(void)
{
    static const char* modes[] = {"Original", "Modern (in progress)"};
    int mode = pc_ui_menus ? 1 : 0;
    if (ImGui::Combo("Menus", &mode, modes, 2))
        pc_ui_menus = mode;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Original: the game's own menus. Modern: Triangle opens the tabbed menu (pc/src/ui,\n"
                          "pc/docs/Modern_Menus.md); its rows still open the game's screens for now. Takes\n"
                          "effect the next time the menu opens. Settings key ui_menus.");
}
