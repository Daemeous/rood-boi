// A C view of ui::theme() (ui_theme_view.h).
#include "ui/ui_theme_view.h"
#include "ui/ui_theme.h"

extern "C" {

const char* const pc_ui_theme_color_names[PC_UI_THEME_COLORS] = { "ground", "panel", "rule", "rule2", "bone", "ash",
    "dim", "accent", "accent_soft", "gold", "hp", "mp", "risk", "up", "down" };

int pc_ui_theme_view_get(pc_ui_theme_view* out)
{
    if (!out)
        return 0;
    const ui::Theme& t = ui::theme();
    const unsigned abgr[PC_UI_THEME_COLORS] = { t.ground, t.panel, t.rule, t.rule2, t.bone, t.ash, t.dim, t.accent,
        t.accent_soft, t.gold, t.hp, t.mp, t.risk, t.up, t.down };
    for (int i = 0; i < PC_UI_THEME_COLORS; ++i) { // ImU32 0xAABBGGRR
        const unsigned c = abgr[i];
        out->rgb[i] = ((c & 0xFFu) << 16) | (c & 0xFF00u) | ((c >> 16) & 0xFFu);
        out->alpha[i] = (float)(c >> 24) / 255.0f;
    }
    out->tab_size = t.tab_size, out->label_size = t.label_size, out->name_size = t.name_size;
    out->body_size = t.body_size, out->hint_size = t.hint_size, out->margin_x = t.margin_x, out->top = t.top;
    out->tab_height = t.tab_height, out->row_height = t.row_height, out->rail_width = t.rail_width;
    out->layout_min_w = t.layout_min_w, out->focus_grow = t.focus_grow;
    return 1;
}

} // extern "C"
