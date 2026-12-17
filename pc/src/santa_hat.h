/* santa_hat.c: the hats of the setting santa_hats, for actor_native.c. */
#ifndef ROOD_SANTA_HAT_H
#define ROOD_SANTA_HAT_H
#include "render.h"

typedef struct {
    int bone; /* the head */
    float origin[3], scale[3], turn[2]; /* the unit hat in the head bone's space: its middle, its size (up, back, side) and the cosine and sine of the turn from the bone's x to the head's up */
} pc_santa_hat;
enum { PC_SANTA_HAT_PARTS = 4, PC_SANTA_HAT_POLYGONS = 96 };
/* A part of one colour. */
typedef struct {
    render_mesh mesh;
    int polygons;
    unsigned char colour[3]; /* under a tint of 128 */
    float corner[PC_SANTA_HAT_POLYGONS][4][3]; /* in the hat's space: what the draw order is made from */
} pc_santa_hat_part;

/* Where a model's hat goes (`model`: the model block; `header`: its record's first eight bytes, the file's counts); 0: none. */
int pc_santa_hat_fit(const void* model, const void* header, pc_santa_hat* hat);
void pc_santa_hat_point(const pc_santa_hat* hat, const float p[3], float out[3]);
/* The PC_SANTA_HAT_PARTS parts; `semi`: semi-transparent polygons. */
const pc_santa_hat_part* pc_santa_hat_parts(int semi);
void pc_santa_hat_place(const pc_santa_hat* hat, const render_transform* head, render_transform* out);
extern int pc_santa_hats; /* project_settings.cpp */
#endif
