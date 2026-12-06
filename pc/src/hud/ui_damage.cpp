#include "hud/ui_damage.h"
#include "hud/ui_look.h"
#include "view.h"

#include <algorithm>
#include <cmath>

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
                 | number(object, "page_y") / 256 << 4 | (bits == 16 ? 2 : bits == 8 ? 1 : 0) << 7),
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
            cw * k, static_cast<float>(ch), cu, cv, cw, ch, tex.tpage, tex.clut, bgr, tex.raw };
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
