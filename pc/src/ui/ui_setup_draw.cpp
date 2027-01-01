// The setup screen's picture (ui_setup.h): the step list on the left, one panel on the right, QUIT / BACK / NEXT at the bottom. Drawn with the
// modern menus' helpers and theme, over the whole window. What can be used is collected while it draws (Item), and the pad, the keys and the
// pointer act on that at the next full build: a pass for a picture between two frames (visual_pass) only draws.
#include "ui/ui_setup_state.h"
#include "pad_input.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>

using namespace uidraw;

namespace setup {
namespace {

struct Item {
    std::string id;
    float x0, y0, x1, y1;
    bool footer, enabled;
    std::function<void()> press;     // Circle, a click
    std::function<void(int)> change; // Left / Right, and a click on that side; none: they move the focus
};
std::vector<Item> items, last_items;


struct Draw {
    const Frame& f;
    const ui::Theme& t;
    const Data& d;
    Pointer& m;
    float x0, x1; // the panel
    bool footer = false;
    bool in_body = true; // the pointer is over the page's window (what is scrolled away under the footer is not there to be hit)
    float end = 0;       // the page's content ends here

    bool focused(const std::string& id) const { return view.focus == id; }
    // Registers an item; true while the pointer is on it.
    bool item(const std::string& id, float ax, float ay, float bx, float by, bool enabled, std::function<void()> press,
        std::function<void(int)> change = nullptr)
    {
        bool over = (footer || in_body) && m.over(ax, ay, bx, by);
        if (!visual_pass()) {
            items.push_back({id, ax, ay, bx, by, footer, enabled, press, change});
            if (over && enabled)
                m.kind = PC_UI_MOUSE_ROW; // (the hand)
            if (over && (m.moved || m.clicked))
                view.focus = id;
            if (over && m.clicked && enabled) {
                if (change && m.x > bx - d.l("value_w"))
                    change(m.x < bx - d.l("value_w") * 0.5f ? -1 : 1);
                else if (press)
                    press();
            }
        }
        return over;
    }
    float button(const char* id, const char* words, float x, float y, bool right_aligned, bool enabled, bool main, std::function<void()> press)
    {
        float size = d.l("button_size"), h = d.l("button_h"), pad = d.l("button_pad");
        std::string s = upper(words);
        float w = measure(f, fonts.label, size, s.c_str(), 0.18f) + pad * 2;
        float ax = right_aligned ? x - w : x;
        bool over = item(id, ax, y, ax + w, y + h, enabled, press), on = focused(id);
        unsigned edge = on ? t.accent : over && enabled ? t.ash : t.rule2;
        f.dl->AddRectFilled(f.p(ax, y), f.p(ax + w, y + h), main && enabled ? fade(t.accent, on ? 1.0f : 0.55f) : on ? t.accent_soft : t.panel);
        f.dl->AddRect(f.p(ax, y), f.p(ax + w, y + h), edge, 0, f.s(on ? 2.0f : 1.0f));
        text(f, fonts.label, size, ax + pad, y + (h - size) * 0.5f - 1, enabled ? t.bone : t.dim, s.c_str(), 0.18f);
        return w;
    }
    void chevron(float cx, float cy, int dir, unsigned col)
    {
        ImVec2 p[3] = {f.p(cx - 2.5f * (float)dir, cy - 5), f.p(cx + 2.5f * (float)dir, cy), f.p(cx - 2.5f * (float)dir, cy + 5)};
        f.dl->AddPolyline(p, 3, col, 0, f.s(1.6f));
    }
    // A row: its name on the left, the value between chevrons on the right.
    // `help`: its sentence under the name (or why it is off).
    float value_row(const std::string& id, const std::string& name, const std::string& value, const std::string& note, bool enabled, float y,
        std::function<void(int)> change, const std::string& help = "")
    {
        float h = d.l(help.empty() ? "row_h" : "option_h"), size = d.l("row_size"), vw = d.l("value_w"), cy = y + h * 0.5f;
        bool over = item(id, x0, y, x1, y + h, enabled, [change] { change(1); }, change), on = focused(id);
        if (on)
            focus_band(f, t, x0, y, x1, y + h);
        f.dl->AddLine(f.p(x0, y + h), f.p(x1, y + h), t.rule, f.s(1));
        float name_y = help.empty() ? cy - size * 0.5f - 2 : y + 6;
        if (!help.empty())
            text(f, fonts.name, d.l("help_size"), x0 + 14, name_y + size + 6, enabled ? t.ash : t.gold,
                fit(f, fonts.name, d.l("help_size"), (enabled ? help : note).c_str(), x1 - x0 - vw - 20).c_str());
        float used = text(f, fonts.name, size, x0 + 14, name_y, enabled ? t.bone : t.dim,
            fit(f, fonts.name, size, name.c_str(), x1 - x0 - vw - 20).c_str());
        if (!note.empty() && enabled) {
            float nx = x0 + 14 + used + 14, room = x1 - vw - nx - 8, small = d.l("check_size");
            if (measure(f, fonts.name, small, note.c_str()) <= room)
                text(f, fonts.name, small, nx, name_y + (size - small) * 0.7f, t.gold, note.c_str());
        }
        unsigned arrow = !enabled ? t.dim : on || over ? t.bone : t.ash;
        chevron(x1 - vw + 10, cy, -1, arrow);
        chevron(x1 - 10, cy, 1, arrow);
        std::string v = fit(f, fonts.name, size, value.c_str(), vw - 40);
        float w = measure(f, fonts.name, size, v.c_str());
        text(f, fonts.name, size, x1 - vw * 0.5f - w * 0.5f, cy - size * 0.5f - 2, enabled ? t.bone : t.dim, v.c_str());
        return y + h;
    }
    float words(float y, const char* s, unsigned col) { return y + paragraph_text(f, fonts.name, d.l("text_size"), x0, y, x1 - x0, col, s); }
    void tick_mark(float cx, float cy, int state)
    {
        if (state > 0) {
            ImVec2 p[3] = {f.p(cx - 5, cy), f.p(cx - 1, cy + 4), f.p(cx + 6, cy - 5)};
            f.dl->AddPolyline(p, 3, t.up, 0, f.s(2));
        } else if (state == 0) {
            f.dl->AddLine(f.p(cx - 5, cy - 5), f.p(cx + 5, cy + 5), t.down, f.s(2));
            f.dl->AddLine(f.p(cx - 5, cy + 5), f.p(cx + 5, cy - 5), t.down, f.s(2));
        } else
            f.dl->AddCircle(f.p(cx, cy), f.s(4), t.dim, 0, f.s(1.2f));
    }
    // The message under a heading: a bar in its colour on the left.
    float message(float y, const std::string& s, unsigned col)
    {
        float h = paragraph_text(f, fonts.name, d.l("text_size"), x0 + 14, y, x1 - x0 - 14, t.bone, s.c_str());
        f.dl->AddRectFilled(f.p(x0, y), f.p(x0 + 2, y + h), col);
        return y + h;
    }

    void disc(float y)
    {
        float gap = d.l("gap"), h = d.l("path_h"), size = d.l("text_size");
        if (view.mode == SETUP_FROM_OPTIONS && view.unpacked) {
            tick_mark(x0 + 8, y + 9, 1);
            char line[160];
            std::snprintf(line, sizeof line, d.s("tree_right"), pc_setup_tree_files());
            text(f, fonts.name, size, x0 + 26, y, t.bone, line);
            y += size + gap;
            if (view.running == View::VERIFY)
                bar(y, total_bytes ? (float)((double)done_bytes / (double)total_bytes) : 0.0f, t.accent);
            else {
                button("check_again", d.s("check_again"), x0, y, false, true, false, check_again);
                if (view.report.result == PC_SETUP_OK && view.report.files)
                    text(f, fonts.name, size, x0 + 200, y + (d.l("button_h") - size) * 0.5f - 2, t.up, d.s("checked_again"));
            }
            return;
        }
        if (!view.repair.empty())
            y = message(y, view.repair, t.gold) + gap;
        else
            y = words(y, d.step_text[DISC].c_str(), t.ash) + gap;
        label(f, t, x0, y, d.s("path"));
        y += 20;
        std::string choose = upper(d.s("choose"));
        float bw = measure(f, fonts.label, d.l("button_size"), choose.c_str(), 0.18f) + d.l("button_pad") * 2;
        float px1 = x1 - bw - 10;
        item("path", x0, y, px1, y + h, true, [] {
            if (!view.typing)
                begin_typing();
        });
        bool on = focused("path");
        f.dl->AddRectFilled(f.p(x0, y), f.p(px1, y + h), t.panel);
        f.dl->AddRect(f.p(x0, y), f.p(px1, y + h), on || view.typing ? t.accent : t.rule2, 0, f.s(on || view.typing ? 2.0f : 1.0f));
        if (on)
            note_focus(y, y + h);
        const std::string& shown = view.typing ? view.typed : view.image;
        float ty = y + (h - size) * 0.5f - 2, room = px1 - x0 - 24;
        ImVec2 c0 = f.p(x0 + 8, y), c1 = f.p(px1 - 8, y + h);
        f.dl->PushClipRect(c0, c1, true);
        bool side = audit_side_scroll;
        audit_side_scroll = true; // (a long path runs past the field on the left: its end is what tells)
        if (shown.empty())
            text(f, fonts.name, size, x0 + 12, ty, t.dim, fit(f, fonts.name, size, d.s(view.typing ? "path_typing" : "path_empty"), room).c_str());
        else {
            float full = measure(f, fonts.name, size, shown.c_str());
            float at = view.typing ? measure(f, fonts.name, size, shown.substr(0, view.caret).c_str()) : full;
            float shift = std::fmax(0.0f, at - room);
            text(f, fonts.name, size, x0 + 12 - shift, ty, t.bone, shown.c_str());
        }
        if (view.typing && std::fmod(ui_time(), 1.0) < 0.55) {
            float at = measure(f, fonts.name, size, view.typed.substr(0, view.caret).c_str());
            float cx = x0 + 12 + std::fmin(at, room);
            f.dl->AddRectFilled(f.p(cx, y + 9), f.p(cx + 1.5f, y + h - 9), t.bone);
        }
        audit_side_scroll = side;
        f.dl->PopClipRect();
        button("choose", d.s("choose"), x1, y + (h - d.l("button_h")) * 0.5f, true, true, view.image.empty(), choose_file);
        y += h + gap;
        if (view.running == View::CHECK) {
            spinner(f, x0 + 8, y + 9, 7, t.gold);
            text(f, fonts.name, size, x0 + 26, y, t.ash, d.s("checking"));
            return;
        }
        if (view.checked) {
            static const char* const names[3] = {"check_format", "check_release", "check_startup"};
            int state[3];
            check_states(state);
            float row = d.l("check_row");
            if (view.report.result != PC_SETUP_NO_FILE)
                for (int i = 0; i < 3; ++i, y += row) {
                    tick_mark(x0 + 8, y + 9, state[i]);
                    text(f, fonts.name, size, x0 + 26, y, state[i] > 0 ? t.bone : state[i] == 0 ? t.down : t.dim,
                        fit(f, fonts.name, size, d.s(names[i]), x1 - x0 - 26).c_str());
                }
            if (view.report.result != PC_SETUP_OK)
                message(y + 4, view.message, t.down);
        }
    }

    void bar(float y, float part, unsigned col)
    {
        float h = d.l("bar_h");
        f.dl->AddRectFilled(f.p(x0, y), f.p(x1, y + h), t.rule);
        f.dl->AddRectFilled(f.p(x0, y), f.p(x0 + (x1 - x0) * part, y + h), col);
    }
    void unpack(float y)
    {
        float gap = d.l("gap"), size = d.l("text_size");
        y = words(y, d.step_text[UNPACK].c_str(), t.ash) + gap;
        if (view.failed) {
            y = message(y, view.message, t.down) + gap;
            button("retry", d.s("retry"), x0, y, false, true, true, [] {
                view.step = DISC;
                setup::next();
            });
            return;
        }
        double total = (double)total_bytes, done = view.unpacked ? total : (double)done_bytes;
        float part = view.unpacked ? 1.0f : total > 0 ? (float)(done / total) : 0.0f;
        static float shown = 0;
        shown = part < shown ? part : approach(shown, part, visual_pass() ? 0.0f : 1 / 60.0f, 0.12f);
        if (view.unpacked)
            shown = 1;
        bar(y, shown, view.unpacked ? t.up : t.accent);
        y += d.l("bar_h") + 12;
        char line[128];
        if (view.unpacked) {
            y = message(y, view.message.empty() ? d.s("already") : view.message, t.up) + gap;
            words(y, d.s("disc_done"), t.ash);
            return;
        }
        std::snprintf(line, sizeof line, "%.0f MB %s %.0f MB", done / 1e6, d.s("of"), total / 1e6);
        text(f, fonts.name, size, x0, y, t.bone, line);
        std::snprintf(line, sizeof line, "%d%%", (int)(part * 100));
        text_right(f, fonts.name, size, x1, y, t.bone, line);
        int left = seconds_left();
        if (left > 60)
            std::snprintf(line, sizeof line, d.s("minutes_left"), (left + 59) / 60);
        else if (left >= 0)
            std::snprintf(line, sizeof line, d.s("seconds_left"), std::max(5, (left + 4) / 5 * 5));
        std::string note = left < 0 ? d.s("unpacked_note") : std::string(line) + " " + d.s("unpacked_note");
        words(y + size + gap, note.c_str(), t.ash);
    }

    void display(float y)
    {
        float gap = d.l("gap"), n = (float)std::max<size_t>(d.choices.size(), 1), between = d.l("card_gap");
        float w = (x1 - x0 - between * (n - 1)) / n, h = d.l("tile_h"), size = d.l("card_name_size");
        for (size_t i = 0; i < d.choices.size(); ++i) {
            const Choice& c = d.choices[i];
            float ax = x0 + (float)i * (w + between);
            std::string id = "look." + c.id;
            bool over = item(id, ax, y, ax + w, y + h, true, [&c] { select(c.id); }), on = focused(id), chosen = view.choice == c.id;
            f.dl->AddRectFilled(f.p(ax, y), f.p(ax + w, y + h), chosen ? fade(t.accent, 0.55f) : on ? t.accent_soft : t.panel);
            f.dl->AddRect(f.p(ax, y), f.p(ax + w, y + h), on ? t.accent : over || chosen ? t.ash : t.rule2, 0, f.s(on ? 2.0f : 1.0f));
            if (on)
                note_focus(y - d.l("heading_size") - gap, y + h); // (the heading above them too)
            float tw = measure(f, fonts.name, size, c.name.c_str());
            text(f, fonts.name, size, ax + (w - tw) * 0.5f, y + (h - size) * 0.5f - 3, t.bone, c.name.c_str());
        }
        y += h + 12;
        for (const Choice& c : d.choices)
            if (c.id == view.choice)
                y = words(y, choice_text(c).c_str(), t.bone);
        std::string chosen = view.choice == "enhanced" ? detected_words() : "";
        if (!chosen.empty())
            y = words(y + 4, chosen.c_str(), t.bone);
        if (view.choice != "custom")
            y = words(y + 4, d.step_text[DISPLAY].c_str(), t.ash);
        y += gap;
        if (view.choice == "custom") {
            float x = x0, th = d.l("tab_h"), ts = d.l("tab_size");
            for (size_t i = 0; i < d.pages.size(); ++i) {
                std::string id = "page." + d.pages[i].id, s = upper(d.pages[i].title.c_str());
                float tw = measure(f, fonts.label, ts, s.c_str(), 0.2f);
                bool over = item(id, x - 8, y, x + tw + 8, y + th, true, [i] { view.page = (int)i; }), cur = view.page == (int)i;
                text(f, fonts.label, ts, x, y + 9, cur || over || focused(id) ? t.bone : t.ash, s.c_str(), 0.2f);
                if (cur)
                    f.dl->AddRectFilled(f.p(x, y + th - 2), f.p(x + tw, y + th), t.accent);
                if (focused(id)) {
                    f.dl->AddRect(f.p(x - 8, y + 2), f.p(x + tw + 8, y + th - 3), t.accent, 0, f.s(2));
                    note_focus(y, y + th);
                }
                x += tw + 32;
            }
            y += th;
            f.dl->AddLine(f.p(x0, y), f.p(x1, y), t.rule, f.s(1));
            const Page& page = d.pages[(size_t)std::clamp(view.page, 0, (int)d.pages.size() - 1)];
            for (const Option& o : page.options) {
                Row r = row(o);
                std::string id = "option." + o.key;
                y = value_row(id, r.label, r.value, r.note, r.enabled, y, [&o](int delta) { setup::change(o, delta); }, r.help);
            }
            y += gap;
        }
        label(f, t, x0, y, d.s("window"));
        y += 18;
        bool full = fullscreen();
        y = value_row("window", d.s("window_mode"), d.s(full ? "fullscreen" : "windowed"), "", true, y, [full](int) { set_fullscreen(!full); });
        auto s = window_size();
        end = value_row("size", d.s("size"), full ? d.s("size_screen") : std::to_string(s.first) + " x " + std::to_string(s.second), "", !full, y,
            [](int delta) { step_window_size(delta); });
    }

    void steps_list(float y)
    {
        float x = d.l("margin_x"), h = d.l("step_row"), size = d.l("step_size");
        for (int i = 0; i < STEPS; ++i, y += h) {
            bool cur = i == view.step, done = i < view.step;
            if (cur)
                f.dl->AddRectFilled(f.p(x, y + 8), f.p(x + 2, y + h - 8), t.accent);
            if (done)
                tick_mark(x + 20, y + h * 0.5f, 1);
            else
                text(f, fonts.name, d.l("number_size"), x + 16, y + (h - d.l("number_size")) * 0.5f - 2, cur ? t.bone : t.ash, std::to_string(i + 1).c_str());
            text(f, fonts.name, size, x + 40, y + (h - size) * 0.5f - 2, cur ? t.bone : t.ash, d.step_name[i].c_str());
        }
    }
    void steps_strip(float y)
    {
        float x = d.l("margin_x"), size = d.l("check_size");
        for (int i = 0; i < STEPS; ++i) {
            bool cur = i == view.step;
            std::string s = std::to_string(i + 1) + "  " + d.step_name[i];
            x += text(f, fonts.name, size, x, y, cur ? t.bone : i < view.step ? t.up : t.ash, s.c_str()) + 26;
        }
    }
    void footer_buttons()
    {
        footer = true;
        float y = f.H - d.l("foot_h") + (d.l("foot_h") - d.l("button_h")) * 0.5f, mx = d.l("margin_x");
        f.dl->AddLine(f.p(mx, f.H - d.l("foot_h")), f.p(f.W - mx, f.H - d.l("foot_h")), t.rule, f.s(1));
        bool later = view.mode == SETUP_FROM_OPTIONS;
        float left = mx + button("quit", d.s(later ? "close" : "quit"), mx, y, false, true, false, quit) + 24;
        bool writing = view.running == View::WRITE || view.running == View::VERIFY;
        float right = f.W - mx;
        if (!writing)
            right -= button("next", d.s(view.step != DISPLAY ? "next" : later ? "done" : "play"), right, y, true, can_next(), true, setup::next) + d.l("button_gap");
        if (writing)
            right -= button("cancel", d.s("cancel"), right, y, true, true, false, back) + d.l("button_gap");
        else if (view.step != DISC)
            right -= button("back", d.s("back"), right, y, true, true, false, back) + d.l("button_gap");
        // what the pad's buttons do, where there is room
        float size = d.l("check_size"), cy = y + d.l("button_h") * 0.5f, need = 0;
        std::string select = d.s("select"), go_back = d.s("back");
        need = 24 * 2 + 16 + measure(f, fonts.name, size, select.c_str()) + measure(f, fonts.name, size, go_back.c_str()) + 24;
        if (right - left > need + 24) {
            float x = left;
            x += glyph(f, PC_PROMPT_CIRCLE, 20, x, cy) + 6;
            x += text(f, fonts.name, size, x, cy - size * 0.5f - 1, t.ash, select.c_str()) + 22;
            if (view.step != DISC || view.typing) {
                x += glyph(f, PC_PROMPT_CROSS, 20, x, cy) + 6;
                text(f, fonts.name, size, x, cy - size * 0.5f - 1, t.ash, go_back.c_str());
            }
        }
        footer = false;
    }
};

const Item* find(const std::string& id)
{
    for (const Item& i : last_items)
        if (i.id == id)
            return &i;
    return nullptr;
}
// The nearest item in a direction: up and down by the row first, then by the middles; left and right within the row.
void move_focus(int dx, int dy)
{
    const Item* from = find(view.focus);
    if (!from)
        return;
    auto cy = [](const Item& i) { return (i.y0 + i.y1) * 0.5f + (i.footer ? 1e4f : 0.0f); };
    auto cx = [](const Item& i) { return (i.x0 + i.x1) * 0.5f; };
    const Item* best = nullptr;
    float best_d = 0;
    for (const Item& i : last_items) {
        if (&i == from)
            continue;
        float vy = cy(i) - cy(*from), vx = cx(i) - cx(*from), away;
        if (dy) {
            if (vy * (float)dy < 4)
                continue;
            float side = std::fmax(0.0f, std::fmax(i.x0 - from->x1, from->x0 - i.x1));
            away = std::fabs(vy) * 100 + side * 10 + std::fabs(vx) * 0.1f;
            if (i.footer && i.id == "next")
                away -= 1000; // (down from the page: NEXT rather than QUIT)
        } else {
            if (i.footer != from->footer || std::fabs(vy) > 14 || vx * (float)dx <= 0)
                continue;
            away = std::fabs(vx);
        }
        if (!best || away < best_d)
            best = &i, best_d = away;
    }
    if (best)
        view.focus = best->id;
}
void pad()
{
    unsigned p = pressed();
    if (!p || view.typing)
        return;
    const Item* on = find(view.focus);
    if (!on) {
        view.focus = find("next") ? "next" : last_items.empty() ? "" : last_items[0].id;
        on = find(view.focus);
    }
    if (p & PAD_CROSS)
        back();
    else if (p & PAD_START) {
        if (view.running != View::WRITE)
            next();
    } else if (p & PAD_CIRCLE) {
        if (on && on->enabled && on->press) {
            auto press = on->press;
            press();
        }
    } else if (p & (PAD_UP | PAD_DOWN))
        move_focus(0, p & PAD_UP ? -1 : 1);
    else if (p & (PAD_LEFT | PAD_RIGHT)) {
        int dir = p & PAD_LEFT ? -1 : 1;
        if (on && on->change) {
            if (on->enabled) {
                auto change = on->change;
                change(dir);
            }
        } else
            move_focus(dir, 0);
    }
}
} // namespace

void draw(const Frame& f, const ui::Theme& t, float dt, Pointer& m)
{
    const Data& d = data();
    if (!visual_pass()) {
        if (view.mode == SETUP_FROM_OPTIONS)
            poll(); // (over the game's own frames)
        pad();
        items.clear();
        if (view.typing && m.clicked)
            end_typing(true);
    }
    f.dl->AddRectFilled(f.p(0, 0), f.p(f.W, f.H), t.ground | 0xFF000000u);
    float mx = d.l("margin_x");
    text(f, fonts.name, d.l("title_size"), mx, d.l("head_y"), t.bone, d.title.c_str());
    bool wide = f.W >= d.l("steps_min_w");
    Step step = view.step;
    Draw s{f, t, d, m, wide ? mx + d.l("steps_w") + d.l("steps_gap") : mx, 0};
    s.x1 = std::fmin(f.W - mx, s.x0 + d.l("panel_max_w"));
    float top = wide ? d.l("body_y") : d.l("strip_body_y");
    if (wide)
        s.steps_list(top - 8);
    else
        s.steps_strip(d.l("strip_y"));
    const float y0 = top - 8, y1 = f.H - d.l("foot_h");
    s.in_body = m.y >= y0 && m.y < y1;
    page_begin(f, m, y0, y1, 0x5E00 + step);
    text(f, fonts.name, d.l("heading_size"), s.x0, top, t.bone, d.step_title[step].c_str());
    float y = top + d.l("heading_size") + d.l("gap");
    if (step == DISC)
        s.disc(y);
    else if (step == UNPACK)
        s.unpack(y);
    else
        s.display(y);
    const float room = y1 - y0, most = s.end + 12 - y1; // (12: page_end's margin around the focus)
    if (most > 0)
        page_extend(s.end + 12);
    page_end(f, m, dt);
    if (most > 0) { // where the page is: the modern menus' thin bar
        float page[6];
        page_state(page);
        const float thumb = room * room / (room + most), x = s.x1 + 10;
        const float at = y0 + (room - thumb) * std::clamp(page[0] / most, 0.0f, 1.0f);
        f.dl->AddRectFilled(f.p(x, y0), f.p(x + 2, y1), t.rule);
        f.dl->AddRectFilled(f.p(x, at), f.p(x + 2, at + thumb), t.ash);
        if (!visual_pass() && m.wheel != 0 && !view.typing)
            move_focus(0, m.wheel > 0 ? -1 : 1);
    }
    s.footer_buttons();
    if (visual_pass())
        return;
    if (m.kind != PC_UI_MOUSE_NONE)
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    last_items = items;
}

} // namespace setup
