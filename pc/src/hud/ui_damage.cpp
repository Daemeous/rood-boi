#include "hud/ui_damage.h"
#include "hud/ui_look.h"
#include "view.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace {
using prefab::Json;

const Json& field(const Json& object, const char* key)
{
    static const Json missing;
    const Json* value = object.get(key);
    return value ? *value : missing;
}

int number(const Json& object, const char* key)
{
    return static_cast<int>(field(object, key).number);
}

struct Texture {
    unsigned tpage, clut;
    bool raw;
};

Texture texture(const Json& object)
{
    const int bits = number(object, "bits");
    return { static_cast<unsigned>(number(object, "page_x") / 64
                 | number(object, "page_y") / 256 << 4 | number(object, "abr") << 5 | (bits == 16 ? 2 : bits == 8 ? 1 : 0) << 7),
        static_cast<unsigned>(number(object, "clut_x") / 16 | number(object, "clut_y") << 6),
        field(object, "raw").boolean };
}

const Json* damage_look()
{
    static const Json* look = pc_ui_look("damage");
    return look;
}
}

extern "C" int pc_ui_damage_ready(void)
{
    return damage_look() != nullptr;
}

extern "C" int pc_ui_damage_cells(const pc_ui_damage* damage, float age, int narrowing,
    const float shift[2], pc_ui_cell cells[PC_UI_DAMAGE_CELLS])
{
    const Json* look = damage_look();
    if (!look || damage->value < 0 || damage->pool < 0 || damage->pool > 2)
        return 0;
    const Json& font = field(*look, "digits");
    const Json& place = field(*look, "place");
    const Json& stat = field(*look, "stat");
    const bool caption = damage->pool == 2;
    const bool gain = damage->sign > 0;
    const auto& icons = field(stat, "icons").items;
    const auto& bounce = field(*look, "bounce").items;
    const int last = number(*look, "last_frame");
    const int bias = gain ? 0 : number(*look, "loss_frame");
    if (caption && (damage->stat < 0 || static_cast<size_t>(damage->stat) >= icons.size()
                    || icons[damage->stat].items.size() < 3))
        return 0;
    if (!caption && (last < 0 || bias < 0 || static_cast<size_t>(last + bias) >= bounce.size()))
        return 0;

    const int w = number(font, "w"), h = number(font, "h"), step = number(font, "step");
    const int half = number(font, "half"), u = number(font, "u"), v = number(font, "v");
    const int u_step = number(font, "u_step"), clip = number(font, "clip");
    int digits = 1, divisor = 1;
    for (int value = damage->value; value >= 10; value /= 10)
        ++digits, divisor *= 10;

    const int tick = static_cast<int>(std::floor(age));
    const float fraction = age - tick;
    const float k = pc_view_k(narrowing);
    const int margin = pc_view_margin(narrowing);
    const int centre = PC_VIEW_BASE_W / 2;
    const auto& anchor = field(place, "anchor").string;
    const float origin = anchor == "left" ? 0 : anchor == "right" ? PC_VIEW_BASE_W : centre;
    const float x = damage->x + number(place, "dx");
    float y = damage->y + number(place, "dy");
    int count = 0;
    auto cell = [&](float cx, float cy, int cw, int ch, int cu, int cv, Texture tex, unsigned bgr) {
        cells[count++] = { origin + (cx - origin) * k + shift[0], cy + shift[1],
            cw * k, static_cast<float>(ch), cu, cv, cw, ch, tex.tpage, tex.clut, bgr, tex.raw, 0, 0, 0 };
    };
    const char* const pools[] = { "hp", "mp", "stat" };
    const Json& colours = field(field(*look, "colours"), pools[damage->pool]);
    const unsigned colour = number(colours, gain ? "gain" : "loss");
    int width = digits * number(font, "centre"), icon_w = 0;
    if (caption) {
        icon_w = static_cast<int>(icons[damage->stat].items[2].number);
        width = (digits * step + icon_w + number(stat, "padding")) / 2;
        const int drift = tick / 2, next = (tick + 1) / 2;
        y += (gain ? -1 : 1) * (drift + (next - drift) * fraction);
    }
    const Texture figures = texture(field(*look, "figures"));
    for (int rank = digits - 1; rank >= 0; --rank, divisor /= 10) {
        const float dx = x + width - (rank + 1) * step;
        if (dx + w < -margin || dx + w >= clip + margin)
            continue;
        float offset = 0;
        if (!caption) {
            const int a = static_cast<int>(bounce[std::clamp(tick, 0, last) + bias].number) / (1 << rank);
            const int b = static_cast<int>(bounce[std::clamp(tick + 1, 0, last) + bias].number) / (1 << rank);
            offset = a + (b - a) * fraction;
        }
        cell(dx, y + offset - half, w, h, u + (damage->value / divisor % 10) * u_step, v, figures, colour);
    }
    if (caption) {
        const Json& sign = field(stat, "sign");
        cell(x - width + icon_w + number(sign, "gap"), y + number(sign, "dy"), number(sign, "w"),
            number(sign, "h"), number(sign, gain ? "gain_u" : "loss_u"), number(sign, "v"), texture(sign), 0);
        const auto& icon = icons[damage->stat].items;
        cell(x - width, y - number(stat, "half"), icon_w, number(stat, "h"),
            static_cast<int>(icon[0].number), static_cast<int>(icon[1].number), texture(field(stat, "icon")), 0);
    }
    return count;
}

namespace {
const Json* word_look()
{
    static const Json* look = pc_ui_look("actor_word");
    return look;
}

struct WordPose {
    int dx, step;
};

WordPose word_pose(const Json& look, int age)
{
    const int enter = number(look, "enter"), leave = number(look, "leave");
    const auto& slide = field(look, "slide").items;
    if (age < enter || age >= leave) {
        const int step = age < enter ? age : number(look, "life") - age;
        if (step >= 0 && static_cast<size_t>(step) < slide.size())
            return { (age < enter ? 1 : -1) * static_cast<int>(slide[step].number), step };
    }
    return { 0, age < number(look, "lit_until") || age >= number(look, "lit_from") ? 5 : 4 };
}

int word_channel(int colour, int step, const Json& look)
{
    if (step == 5)
        return colour / 2 + number(look, "lit");
    if (step == 4)
        return colour / 2;
    const auto& fade = field(look, "fade").items;
    return static_cast<size_t>(step) < fade.size() ? colour * static_cast<int>(fade[step].number) / 32 : 0;
}
}

extern "C" int pc_ui_actor_word_ready(void)
{
    return word_look() != nullptr;
}

extern "C" int pc_ui_actor_word_cells(const pc_ui_actor_word* word, float age, int narrowing,
    const float shift[2], pc_ui_cell cells[PC_UI_WORD_CELLS], pc_ui_word_line* line)
{
    if (line)
        *line = {};
    const Json* look = word_look();
    if (!look)
        return 0;
    const Json& place = field(*look, "place");
    const int life = number(*look, "life");
    age = std::clamp(age, 0.0f, static_cast<float>(life));
    const int tick = static_cast<int>(age), next = std::min(tick + 1, life);
    const float t = age - tick;
    const float k = pc_view_k(narrowing);
    const auto& anchor = field(place, "anchor").string;
    const float origin = anchor == "left" ? 0 : anchor == "right" ? PC_VIEW_BASE_W : PC_VIEW_BASE_W / 2;
    float x = word->x + number(place, "dx"), y = word->y + number(place, "dy");
    int count = 0;
    auto emit = [&](float left, float top, int w, float h, int u, int v, int tex_h,
                    const Json& sprite, unsigned bgr, bool semi) {
        if (count == PC_UI_WORD_CELLS || w <= 0 || h <= 0 || left >= PC_VIEW_BASE_W || left + w < 0)
            return;
        const Texture tex = texture(sprite);
        cells[count++] = { origin + (left - origin) * k + shift[0], top + shift[1],
            w * k, h, u, v, w, tex_h, tex.tpage, tex.clut, bgr, tex.raw, semi, 0, 0 };
    };
    if (word->miss) {
        const Json& miss = field(*look, "miss");
        const auto& squash = field(miss, "squash").items;
        const int enter = number(*look, "enter"), leave = number(*look, "leave");
        auto half = [&](int tick) {
            const int step = tick < enter ? tick : tick >= leave ? life - tick : enter;
            return static_cast<size_t>(step) < squash.size() ? static_cast<float>(squash[step].number) : 0.0f;
        };
        const float h = half(tick) + (half(next) - half(tick)) * t;
        const auto& letters = field(miss, "letters").items;
        float right = x + number(miss, "dx");
        for (const auto& letter : letters)
            if (letter.items.size() == 3)
                right += letter.items[2].number;
        for (auto it = letters.rbegin(); it != letters.rend(); ++it) {
            if (it->items.size() != 3)
                continue;
            const int w = it->items[2].number;
            right -= w;
            emit(right, y - h, w, h * 2, it->items[0].number, it->items[1].number, number(miss, "h"),
                field(miss, "sprite"), 0x808080, field(miss, "alpha").number < 1);
        }
        return count;
    }

    const auto& labels = field(*look, "labels").items;
    const auto& pieces = field(*look, "pieces").items;
    const auto& colours = field(*look, "colours").items;
    if (static_cast<size_t>(word->label) >= labels.size())
        return 0;
    const auto& label = labels[word->label].items;
    if (label.size() < 2)
        return 0;
    const size_t colour = word->lowered ? 0 : label[0].number;
    if (colour >= colours.size() || colours[colour].items.size() != 3)
        return 0;
    const auto a = word_pose(*look, tick), b = word_pose(*look, next);
    if (!word->lowered)
        x += a.dx + (b.dx - a.dx) * t;
    int width = 0;
    for (size_t i = 1; i < label.size(); ++i) {
        const size_t piece = label[i].number;
        if (piece >= pieces.size() || pieces[piece].items.size() != 3)
            return 0;
        width += pieces[piece].items[2].number;
    }
    unsigned bgr = 0;
    for (int i = 0; i < 3; ++i) {
        const int c = colours[colour].items[i].number;
        const int from = word_channel(c, a.step, *look), to = word_channel(c, b.step, *look);
        bgr |= static_cast<unsigned>(std::clamp(std::lround(from + (to - from) * t), 0L, 255L)) << (i * 8);
    }
    const auto& sprite = field(*look, a.step == 4 ? "held" : "fading");
    const int h = number(*look, "h");
    const float left = x - width / 2;
    float right = left + width;
    for (size_t i = label.size() - 1; i > 0; --i) {
        const auto& piece = pieces[static_cast<size_t>(label[i].number)].items;
        const int w = piece[2].number;
        right -= w;
        emit(right, y - number(*look, "half"), w, h, piece[0].number, piece[1].number, h,
            sprite, bgr, field(*look, "alpha").number < 1);
    }
    // The words the pieces show (the look's "words", one per piece: a space kept where the game leaves a gap between two).
    const auto& words = field(*look, "words").items;
    if (line && label.size() - 1 <= 2) {
        char text[sizeof line->text];
        size_t length = 0;
        int at = 0;
        for (size_t i = 1; i < label.size(); ++i) {
            const size_t index = static_cast<size_t>(label[i].number);
            const auto& piece = pieces[index].items;
            static const std::string none;
            const std::string& word = index < words.size() ? words[index].string : none;
            if (length + word.size() >= sizeof text)
                return count;
            std::copy(word.begin(), word.end(), text + length);
            length += word.size();
            line->piece[i - 1][0] = at, line->piece[i - 1][1] = piece[0].number;
            line->piece[i - 1][2] = piece[1].number, line->piece[i - 1][3] = piece[2].number;
            at += piece[2].number;
        }
        while (length && text[length - 1] == ' ')
            --length;
        if (length) {
            std::copy(text, text + length, line->text);
            line->text[length] = 0;
            line->count = static_cast<int>(label.size() - 1);
            line->cells = count;
            line->h = h;
            line->k = k, line->origin = origin;
            line->x = origin + (left - origin) * k + shift[0];
            line->y = y - number(*look, "half") + shift[1];
        }
    }
    const auto& arrow = field(*look, "arrow");
    const int from = number(arrow, "from");
    if (word->lowered && tick >= from) {
        const int cell = std::min(tick - from, number(arrow, "steps"));
        const int h = number(arrow, "h");
        emit(x + number(arrow, "dx"), y + number(arrow, "dy"), number(arrow, "w"), h,
            number(arrow, "u") + cell * number(arrow, "u_step"), number(arrow, "v"), h,
            field(arrow, "sprite"), 0x808080, false);
    }
    return count;
}

namespace {
const Json* gauges_look()
{
    static const Json* look = pc_ui_look("gauges");
    return look;
}

float gauge_fill(int value, int maximum, int width)
{
    // The endpoints use the classic filled-pixel width. Interpolate
    // between those widths so even a change of one pixel moves at 144 Hz.
    return maximum > 0 ? (std::clamp(value, 0, maximum) * width + maximum - 1) / maximum : 0;
}

unsigned gauge_colour(unsigned empty, unsigned full, float ratio)
{
    unsigned bgr = 0;
    for (int k = 0; k < 24; k += 8) {
        const int a = (empty >> k) & 255, b = (full >> k) & 255;
        bgr |= static_cast<unsigned>(a + (b - a) * ratio) << k;
    }
    return bgr;
}
}

extern "C" int pc_hw_interpolate __attribute__((weak));

extern "C" int pc_ui_gauges_ready(void)
{
    // With no in-between images, the tick's gauge items already have the
    // configured typography (including the typeset RISK ZERO).
    return &pc_hw_interpolate && pc_hw_interpolate && gauges_look() != nullptr;
}

extern "C" int pc_ui_gauge_cells(const pc_ui_gauges* before, const pc_ui_gauges* now, float time, int narrowing,
    pc_ui_cell cells[PC_UI_GAUGE_CELLS], pc_ui_gauge_word* word)
{
    *word = {};
    const Json* look = gauges_look();
    if (!look)
        return 0;
    const Json& place = field(*look, "place"), &bar = field(*look, "bar"), &font = field(*look, "font");
    const Json& zero = field(*look, "zero");
    const auto& pools = field(*look, "pools").items;
    const auto& stops = field(bar, "stops").items;
    const auto& fonts = field(font, "cells").items;
    if (pools.size() != 3 || stops.size() != 3 || fonts.size() != 3)
        return 0;

    const float scale = pc_view_k(narrowing);
    const auto& anchor = field(place, "anchor").string;
    const float origin = anchor == "right" ? PC_VIEW_BASE_W : anchor == "centre" ? PC_VIEW_BASE_W / 2 : 0;
    word->origin = origin, word->k = scale;
    const float dx = number(place, "dx");
    const float dy = number(place, "dy") - (before->slide + (now->slide - before->slide) * time) / 65536.0f;
    int count = 0, value_count = 0;
    pc_ui_cell values[PC_UI_GAUGE_CELLS];
    auto sprite = [&](float x, float y, int w, int h, int u, int v, const Json& art, unsigned bgr, bool value = false) {
        if (count + value_count == PC_UI_GAUGE_CELLS || w <= 0 || h <= 0)
            return;
        const Texture tex = texture(art);
        auto& cell = value ? values[value_count++] : cells[count++];
        cell = { origin + (x + dx - origin) * scale, y + dy, w * scale, static_cast<float>(h),
            u, v, w, h, tex.tpage, tex.clut, bgr, tex.raw, 0, 0, 0 };
    };
    auto rect = [&](float x, float y, float w, float h, unsigned left, unsigned right) {
        if (count + value_count == PC_UI_GAUGE_CELLS || w <= 0 || h <= 0)
            return;
        cells[count++] = { origin + (x + dx - origin) * scale, y + dy, w * scale, h,
            0, 0, 0, 0, 0, 0, left, 0, 0, 1, right };
    };
    auto digit = [&](unsigned face, int x, int y, int value) {
        const auto& cell = fonts[face].items;
        if (cell.size() == 6)
            sprite(x, y + cell[5].number, cell[0].number, cell[1].number,
                cell[2].number + value * cell[4].number, cell[3].number, font, 0x808080, face != 2);
    };
    auto value = [&](unsigned face, int x, int y, int amount) {
        int count = 1, divisor = 1;
        for (int rest = amount; rest >= 10; rest /= 10)
            ++count, divisor *= 10;
        const int step = number(*look, "digit_step") + face;
        for (int i = count - 1; i >= 0; --i, divisor /= 10)
            digit(face, x - i * step, y, amount / divisor % 10);
        return count * step;
    };

    const int risk_limit = number(*look, "risk_max");
    const int source[] = { before->hp, before->mp, before->risk };
    const int target[] = { now->hp, now->mp, now->risk };
    const int start_limit[] = { before->max_hp, before->max_mp, before->risk ? risk_limit : 0 };
    const int end_limit[] = { now->max_hp, now->max_mp, now->risk ? risk_limit : 0 };
    const int width = number(bar, "fill_w");
    for (int i = 2; i >= 0; --i) {
        const int limit = end_limit[i] > 0 ? end_limit[i] : time < 1 ? start_limit[i] : 0;
        if (limit <= 0) {
            if (i == 2) {
                const auto& glyphs = field(zero, "glyphs").items;
                const Json& art = field(zero, "sprite");
                word->first = count;
                for (auto it = glyphs.rbegin(); it != glyphs.rend(); ++it) {
                    const auto& g = it->items;
                    if (g.size() == 4)
                        sprite(number(zero, "x") + g[0].number, number(zero, "y"), g[3].number,
                            number(art, "h"), g[1].number, g[2].number, art, number(zero, "colour"));
                }
                word->count = count - word->first;
            }
            continue;
        }
        const auto& pool = pools[i];
        const auto& pos = field(pool, "bar").items;
        const auto& label = field(pool, "label").items;
        if (pos.size() != 2 || label.size() != 2)
            continue;
        const int x = pos[0].number, y = pos[1].number;
        const Json& art = field(pool, "sprite");
        sprite(label[0].number, label[1].number, number(art, "w"), number(art, "h"),
            number(art, "u"), number(art, "v"), art, 0x808080);

        // The offsets are packed game coordinates. The carry of a
        // negative x offset into y is part of the classic placement.
        auto coord = [](unsigned packed) {
            return std::pair<int, int>(static_cast<short>(packed), static_cast<int>(packed) >> 16);
        };
        const unsigned packed = static_cast<unsigned>(x + y * 65536);
        const int current = std::max(end_limit[i] > 0 ? target[i] : source[i], 0);
        if (i == 2) {
            const auto [cx, cy] = coord(packed + number(*look, "risk_value"));
            value(1, cx, cy, current);
        } else {
            const unsigned max_at = packed + number(*look, "maximum");
            const auto [mx, my] = coord(max_at);
            const unsigned separator = max_at - value(0, mx, my, limit);
            const auto [sx, sy] = coord(separator);
            digit(2, sx, sy, 0);
            const auto [cx, cy] = coord(separator + number(*look, "separator"));
            value(1, cx, cy, current);
        }

        const unsigned background = number(bar, "background"), stop = stops[i].number;
        const float start = gauge_fill(source[i], start_limit[i], width);
        const float end = gauge_fill(target[i], end_limit[i], width);
        const float fill = start + (end - start) * time;
        const int inset = number(bar, "inset");
        rect(x, y, number(bar, "w"), number(bar, "h"), background, background);
        if (width > 0)
            rect(x + inset, y + inset, fill, number(bar, "fill_h"),
                gauge_colour(stop, number(bar, "full"), fill / width), stop);
    }
    // The values' ordering-table slot draws over the bars and separator.
    std::copy_n(values, value_count, cells + count);
    return count + value_count;
}
