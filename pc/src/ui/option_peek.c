/* The Option pages' preview (option_peek.h). */
#include "option_peek.h"
#include <stdio.h>
#include <string.h>

/* photo.h (the photo mode's hidden layers) and render.h, weak: probes link without them. */
extern void pc_photo_ui_hide(const char* owner, int flags) __attribute__((weak));
extern unsigned pc_vsync_count(void) __attribute__((weak));
enum { HIDE_HUD = 1, HIDE_GAME2D = 2, HIDE_MENU = 64 }; /* photo.h PC_PHOTO_HIDE_HUD, _GAME2D, _MENU */
#define OWNER "options.preview"

const char* const pc_option_peek_hint = "Hold SQUARE: preview.";

/* Seconds the room's command-menu dim takes to fade out when the preview starts, and back in when it ends
 * (setting ui_preview_fade, dev tools Display panel, RPC settings; 0 is at once). */
float pc_ui_preview_fade = 0.2f;
float pc_option_peek_classic_cap = 8.0f, pc_option_peek_classic_margin = 12.0f;
int pc_option_peek_classic_rgb[3] = { 255, 255, 255 };

static int on;
static unsigned last; /* the vsync of the latest call */
static float level, shown; /* how far the dim is faded out: 0 the menu's, 1 the field as in play */
static unsigned level_vsync; /* the vsync the level was last advanced at */
static char label[96], value[96];
static char drawn_font[256];
static float drawn_size;

static int keep_hud, keep_hud_next; /* the HUD kept drawn: now, and as asked for the next pc_option_peek */

static void hide(int yes)
{
    if (pc_photo_ui_hide)
        pc_photo_ui_hide(OWNER, !yes ? 0 : keep_hud ? HIDE_MENU : HIDE_HUD | HIDE_GAME2D);
}

void pc_option_peek_keep_hud(int keep) { keep_hud_next = keep != 0; }
int pc_option_peek_hud(void) { return pc_option_peek_active() && keep_hud; }

void pc_option_peek(int now, const char* l, const char* v)
{
    int hud = now && keep_hud_next;
    keep_hud_next = 0;
    last = pc_vsync_count ? pc_vsync_count() : 0;
    snprintf(label, sizeof label, "%s", l ? l : "");
    snprintf(value, sizeof value, "%s", v ? v : "");
    now = now != 0;
    if (now != on || hud != keep_hud) {
        on = now;
        keep_hud = hud;
        hide(on);
    }
}

int pc_option_peek_active(void)
{
    /* An Option screen that stopped calling (the menu closed under it): the menu is back. */
    if (on && pc_vsync_count && pc_vsync_count() - last > 8) {
        on = 0;
        hide(0);
    }
    return on;
}

int pc_option_peek_text(const char** l, const char** v)
{
    if (!pc_option_peek_active())
        return 0;
    *l = label, *v = value;
    return 1;
}

/* The room's dim, faded out (0..1, eased), advanced by the vsyncs since the last ask: the game thread asks once a frame,
 * where the room's palettes are committed (main.c vs_main_commitClut). */
float pc_option_peek_level(void)
{
    unsigned now = pc_vsync_count ? pc_vsync_count() : 0;
    unsigned elapsed = now - level_vsync;
    float target = pc_option_peek_active() ? 1.0f : 0.0f;
    level_vsync = now;
    if (elapsed > 600) /* a long pause (the game stopped, a snapshot resumed): no catching up */
        elapsed = 600;
    if (pc_ui_preview_fade <= 0.001f)
        level = target;
    else {
        float step = (float)elapsed / 59.94f / pc_ui_preview_fade;
        level = target > level ? (level + step > target ? target : level + step)
                               : (level - step < target ? target : level - step);
    }
    shown = level * level * (3.0f - 2.0f * level);
    return shown;
}

float pc_option_peek_shown(void) { return shown; }

void pc_option_peek_drawn(const char* font, float size)
{
    snprintf(drawn_font, sizeof drawn_font, "%s", font ? font : "");
    drawn_size = size;
}
const char* pc_option_peek_font(void) { return drawn_font; }
float pc_option_peek_size(void) { return drawn_size; }
