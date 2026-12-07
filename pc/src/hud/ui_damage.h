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
    int raw, semi;
    int untextured;
    unsigned right_bgr;
} pc_ui_cell;

typedef struct {
    int miss, label, lowered, age;
    float x, y;
} pc_ui_actor_word;

typedef struct {
    int hp, max_hp, mp, max_mp, risk, slide;
} pc_ui_gauges;

enum { PC_UI_GAUGE_CELLS = 64, PC_UI_WORD_CELLS = 4, PC_UI_DAMAGE_CELLS = 12, PC_UI_RECORDS = 128 };

typedef struct {
    int kind;
    union {
        pc_ui_damage damage;
        pc_ui_actor_word word;
        pc_ui_gauges gauges;
    };
    int actor;
    short world[3], spread[3];
    int has_world;
} pc_ui_record;


int pc_ui_gauges_ready(void);
int pc_ui_gauge_cells(const pc_ui_gauges* before, const pc_ui_gauges* now, float time, int narrowing,
    pc_ui_cell cells[PC_UI_GAUGE_CELLS]);

int pc_ui_actor_word_ready(void);
int pc_ui_actor_word_cells(const pc_ui_actor_word* word, float age, int narrowing,
    const float shift[2], pc_ui_cell cells[PC_UI_WORD_CELLS]);

int pc_ui_damage_ready(void);
/* age is the image's age; shift is in already projected view pixels. */
int pc_ui_damage_cells(const pc_ui_damage* damage, float age, int narrowing,
    const float shift[2], pc_ui_cell cells[PC_UI_DAMAGE_CELLS]);

#ifdef __cplusplus
}
#endif
#endif
