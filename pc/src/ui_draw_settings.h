#ifndef ROOD_UI_DRAW_SETTINGS_H
#define ROOD_UI_DRAW_SETTINGS_H

#include "render_thread.h"
#include "boot_controller.h"
#include "button_prompts.h"
#include "ui_text.h"

extern __thread int pc_present_inside;

/* Settings shared by the 2D command consumer and the presenter. The game
 * publishes them in command order before the draw walk and each present. */
typedef struct {
    int family, device, variant, style, dpad;
    float scale, dim_mix;
    unsigned actions, generation;
    unsigned colors[PC_PROMPTS_COLORS];
    SDL_Keycode keys[PC_BIND_SLOTS][PC_BIND_KEYS];
    int pad[PC_BIND_SLOTS];
} pc_prompt_draw_settings;

typedef struct {
    int text, layout, snap, overlay, upscale, subpixel, bubbles;
    int lines, outline_boost;
    float bubble_outline; /* pc_ui_bubble_outline: a vector bubble's outline (ui_bubbles.c pc_ui_bubble_outline_width) */
    float wire_width, glide_curve, glide_max;
    int text_field, bubble_align;
    unsigned text_generation;
    pc_ui_text_style styles[PC_UI_TEXT_STYLES];
    float word_space, edge_margin, word_gap, descender_lift;
    float line_slack, min_gap, box_margin, unboxed_room, align_tolerance, align_edge;
    float info_words, info_slack, info_tracking;
    float stem_darkening, darken_full, darken_none; /* pc_ui_text_darkening */
    float icon_height, icon_weight; /* pc_ui_text_icon_height, pc_ui_text_icon_weight: the button symbols in text */
    float stroke_match, stroke_match_cap, stroke_match_angle; /* pc_ui_text_stroke_match(_cap): thin strokes emboldened toward the stems */
    float text_scale; /* pc_ui_text_scale: the battle popups' size with ui_text font (the presenter's damage numbers too) */
    pc_prompt_draw_settings prompts;
} pc_ui_draw_settings;

void pc_button_prompts_capture(pc_prompt_draw_settings* out);
void pc_ui_text_capture(pc_ui_draw_settings* out);

extern pc_ui_draw_settings pc_ui_draw_published;
void pc_hw_set_ui_draw_settings(const pc_ui_draw_settings* settings);

static inline int pc_ui_published_settings(void)
{
    return pc_present_inside || pc_rt_on_thread();
}

#define PC_UI_DRAW_SETTING(field, live) \
    (pc_ui_published_settings() ? pc_ui_draw_published.field : (live))

#endif
