// A C view of the modern menus' live theme (ui::theme(): tinted, at the menus' opacity), for the Lua API
// (rood.draw.theme(), lua_api_hud.cpp), which links it weakly. Read-only: nothing here changes how a menu draws.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

enum { PC_UI_THEME_COLORS = 15 };
/* ground panel rule rule2 bone ash dim accent accent_soft gold hp mp risk up down */
extern const char* const pc_ui_theme_color_names[PC_UI_THEME_COLORS];

typedef struct {
    unsigned rgb[PC_UI_THEME_COLORS]; /* 0xRRGGBB */
    float alpha[PC_UI_THEME_COLORS];  /* 0..1 */
    float tab_size, label_size, name_size, body_size, hint_size, margin_x, top, tab_height, row_height, rail_width,
        layout_min_w, focus_grow; /* layout units (1280 x 720 or 960 x 720); focus_grow in seconds */
} pc_ui_theme_view;

/* 1: filled from the live theme. */
int pc_ui_theme_view_get(pc_ui_theme_view* out);

#ifdef __cplusplus
}
#endif
