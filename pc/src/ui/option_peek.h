/* The Option pages' preview, a "peek" (pc/src/ui/option_peek.c): while a row
 * that offers one (pc_ui_setting_row.preview: every choice, toggle and slider
 * but the few ui_settings.cpp opts out; a page row's `preview` says otherwise)
 * is focused and Square is held,
 * the menu steps aside: its layers (the game's 2D layer: windows, text, the
 * information box; the HUD, kept for a row that changes it
 * (pc_ui_setting_row.hud: the Interface page's); the modern menu and its
 * backdrop) are hidden, so the live game shows the value. The room's own dim (the game scales the
 * room's palettes down when a menu opens: main.c roomDimSlots) fades out over
 * ui_preview_fade seconds and back in on release. Left / Right still
 * change it; a small readout names the row and its value. Releasing Square
 * (or leaving the row, the page, the menu) brings the menu back exactly. The
 * field does not advance: the menu keeps the game paused, and the 3D view it
 * shows is redrawn every frame (occlusion, post and lighting included). Both
 * Option screens drive it (classic_options.c, ui_shell.cpp). */
#ifndef PC_OPTION_PEEK_H
#define PC_OPTION_PEEK_H
#ifdef __cplusplus
extern "C" {
#endif

/* Every frame a page is up: whether the peek is on now, and the focused
 * row's label and value (copied). Off hides nothing. */
void pc_option_peek(int on, const char* label, const char* value);
/* Before pc_option_peek in the same frame: the focused row changes the HUD (pc_ui_setting_row.hud), so the
 * preview hides only the menu and keeps the HUD drawn. Once: a pc_option_peek without it hides both. */
void pc_option_peek_keep_hud(int keep);
/* Whether the preview on now keeps the HUD (RPC options reports it as peek_hud). */
int pc_option_peek_hud(void);
/* On now (and fresh: an Option screen said so within the last frames). */
int pc_option_peek_active(void);
/* The readout's text (label, value) while on; 0 when off. */
int pc_option_peek_text(const char** label, const char** value);
/* The readout (hud_draw.cpp pc_option_peek_draw, over the presented picture) records the font file it was set in
 * and its size in window pixels; RPC options / ui_menu report them as peek_font, peek_size ("" / 0 before it drew). */
void pc_option_peek_drawn(const char* font, float size);
const char* pc_option_peek_font(void);
float pc_option_peek_size(void);
/* How far the room's own dim (the game dims the field's palettes while a menu is open) is faded out for the preview:
 * 0 the menu's, 1 the field as in play; eased, moving over `pc_ui_preview_fade` seconds toward the preview's state.
 * Asked once a frame by the game thread (main.c vs_main_commitClut). */
float pc_option_peek_level(void);
/* The level the last ask returned (RPC options / ui_menu report it as peek_level). */
float pc_option_peek_shown(void);
/* Setting ui_preview_fade: that time in seconds (default 0.2; 0 at once). */
extern float pc_ui_preview_fade;
/* The classic look's readout (settings ui_preview_label_cap, _margin, _color; dev tools Display panel): the
 * capitals' height in PS1 pixels until ui_text has measured the game's menu capitals (and with ui_text original),
 * its baseline's distance above the picture's bottom in the game's pixels, and its colour (the game's menu text). */
extern float pc_option_peek_classic_cap, pc_option_peek_classic_margin;
extern int pc_option_peek_classic_rgb[3];
/* The help line's hint for a row that offers a preview. */
extern const char* const pc_option_peek_hint;

#ifdef __cplusplus
}
#endif
#endif
