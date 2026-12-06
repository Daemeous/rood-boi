#ifndef ROOD_HUD_UI_DAMAGE_H
#define ROOD_HUD_UI_DAMAGE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int value, age, sign, pool, stat;
    float x, y; /* Game UI coordinates before view narrowing. */
} pc_ui_damage;

typedef struct {
    float x, y, w, h;
    int u, v, tex_w, tex_h;
    unsigned tpage, clut, bgr;
    int raw;
} pc_ui_cell;

enum { PC_UI_DAMAGE_CELLS = 12, PC_UI_RECORDS = 128 };

typedef struct {
    int kind;
    pc_ui_damage damage;
    int actor;
    short world[3], spread[3];
    int has_world;
} pc_ui_record;


int pc_ui_damage_ready(void);
/* age is the image's age; shift is in already projected view pixels. */
int pc_ui_damage_cells(const pc_ui_damage* damage, float age, int narrowing,
    const float shift[2], pc_ui_cell cells[PC_UI_DAMAGE_CELLS]);

#ifdef __cplusplus
}
#endif
#endif
