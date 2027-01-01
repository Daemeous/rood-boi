#ifndef PC_BLEND_STYLE_H
#define PC_BLEND_STYLE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PC_BLEND_CLASSIC,
    PC_BLEND_LINEAR,
    PC_BLEND_MODERN,
    PC_BLEND_OPAQUE,
    PC_BLEND_ALPHA,
    PC_BLEND_STYLE_COUNT
} pc_blend_style;

typedef struct {
    int style[2]; /* world, screen */
    float half_alpha, sub_strength, add_gain;
    int trail_world; /* a weapon's trail: 0 classic whatever the world's style (its look since it was a picture of the screen), 1 the world's style */
} pc_blend_settings;

#define PC_BLEND_ADD_GAIN_MAX 8.0f

typedef enum {
    PC_BLEND_EFFECT_NONE,
    PC_BLEND_EFFECT_SAVE_POINT,
    PC_BLEND_EFFECT_TRAIL,
    PC_BLEND_EFFECT_COUNT
} pc_blend_effect;

/* Resolve the effect's optional overrides when world blending is modern, and a trail's own style (trail_world) whatever it is. */
void pc_blend_apply_effect(pc_blend_effect effect, int* style, pc_blend_settings* settings);

extern const char* const pc_blend_names[PC_BLEND_STYLE_COUNT];
extern const char* const pc_trail_blend_names[2];
pc_blend_settings pc_blend_get(void);
void pc_blend_set(pc_blend_settings settings);

#ifdef __cplusplus
}
#endif
#endif
