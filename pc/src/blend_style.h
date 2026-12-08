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
    float half_alpha, sub_strength;
} pc_blend_settings;

extern const char* const pc_blend_names[PC_BLEND_STYLE_COUNT];
pc_blend_settings pc_blend_get(void);
void pc_blend_set(pc_blend_settings settings);

#ifdef __cplusplus
}
#endif
#endif
