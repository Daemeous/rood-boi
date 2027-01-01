/* A weapon's trail as drawn. The game samples the two ends of a bone each game frame, in whole units down its own bone chain, and sweeps a surface
 * through the last of them (game/battle/vs_effects_updateBoneTrail.zig). The blade is drawn past that place (actor_native.c float_bone_chain,
 * weapon_place), so the surface made from the game's points stood beside it. Here each sample also keeps where its bone was drawn that frame; the picture
 * is swept through those, in the world, unrounded. The game's points stay the game's: nothing here is read back by it or saved with it. A sample whose
 * drawn place is not known (a state loaded or rewound into the trail, a bone not drawn that frame) is drawn at the game's point. */
#include "blend_style.h"
#include "draw_items.h"
#include <string.h>

enum { TRAILS = 32, SAMPLES = 8 };
typedef struct {
    const void* trail;
    unsigned used;
    unsigned list; /* the instance that draws the bone in the newest sample's frame (0: none) */
    int instance, bone, newest;
    struct {
        int known;
        short game[2][3]; /* the points the game took: a sample is this one while the trail still has them */
        float drawn[2][3];
    } sample[SAMPLES];
} drawn_trail;
static drawn_trail trails[TRAILS];
static unsigned uses;

static const void* sweep_owner; /* the trail being swept */
static float sweep_points[SAMPLES][2][3], sweep_last[2][3], sweep_now[2][3];
static int sweep_cells, sweep_carried;

extern int pc_vertex_snap, pc_hw_active;
extern void vs_battle_commitPrims(const void* owner) __attribute__((weak)); /* battle_helpers.c (the studio has none) */
extern int pc_actor_bone_instance(const void* object, int bone, unsigned* list, int* instance) __attribute__((weak));
extern int pc_actor_bone_drawn(const void* object, int bone, float at[3], float along[3]) __attribute__((weak));

static drawn_trail* trail_slot(const void* trail, int make)
{
    drawn_trail* oldest = &trails[0];
    for (int i = 0; i < TRAILS; i++) {
        if (trails[i].trail == trail)
            return &trails[i];
        if (trails[i].used < oldest->used)
            oldest = &trails[i];
    }
    if (!make)
        return NULL;
    memset(oldest, 0, sizeof *oldest);
    oldest->trail = trail;
    return oldest;
}

/* The trail took its sample `index` this game frame: `first` and `second` are the game's points, the bone `bone` of `object` (an actor or a held
 * weapon) from its origin to `length` along it. */
void pc_trail_sample(const void* trail, int index, const void* object, int bone, int length, const short* first, const short* second)
{
    drawn_trail* t = trail_slot(trail, 1);
    t->used = ++uses;
    float at[3], along[3];
    int known = object && pc_actor_bone_drawn && pc_actor_bone_drawn(object, bone, at, along);
    t->sample[index].known = known;
    t->newest = index, t->bone = bone;
    if (!known || !pc_actor_bone_instance || !pc_actor_bone_instance(object, bone, &t->list, &t->instance))
        t->list = 0;
    memcpy(t->sample[index].game[0], first, sizeof t->sample[index].game[0]);
    memcpy(t->sample[index].game[1], second, sizeof t->sample[index].game[1]);
    for (int a = 0; a < 3 && known; a++)
        t->sample[index].drawn[0][a] = at[a], t->sample[index].drawn[1][a] = at[a] + (float)length * along[a];
    /* A weapon that is not drawn stands still for the game (its bones are made as it is drawn): its points are the last ones, and so is the place. */
    for (int i = 0; i < SAMPLES && !t->sample[index].known; i++)
        if (t->sample[i].known && !memcmp(t->sample[i].game, t->sample[index].game, sizeof t->sample[i].game))
            t->sample[index] = t->sample[i];
}

/* The sweep of this frame starts: `first` and `second` are the game's eight samples (four shorts each). 0: the game's own quads are drawn. */
int pc_trail_begin(const void* trail, const short (*first)[4], const short (*second)[4])
{
    if (pc_vertex_snap || !pc_hw_active)
        return 0;
    const drawn_trail* t = trail_slot(trail, 0);
    for (int i = 0; i < SAMPLES; i++) {
        int known = t && t->sample[i].known && !memcmp(t->sample[i].game[0], first[i], sizeof t->sample[i].game[0])
            && !memcmp(t->sample[i].game[1], second[i], sizeof t->sample[i].game[1]);
        if (t && i == t->newest)
            sweep_carried = known && t->list;
        for (int a = 0; a < 3; a++) {
            sweep_points[i][0][a] = known ? t->sample[i].drawn[0][a] : first[i][a];
            sweep_points[i][1][a] = known ? t->sample[i].drawn[1][a] : second[i][a];
        }
    }
    sweep_carried = t && sweep_carried;
    sweep_owner = trail;
    sweep_cells = 0;
    return 1;
}

/* The sweep goes on to the point at `phase` (4096ths, -4096 at sample `newest`) of the cubic through the samples newest, newest - 1, - 2, - 3
 * (game/battle/spline_interpolate.zig, without its fixed point). */
void pc_trail_point(int newest, int phase)
{
    const double t = phase / 4096.0;
    const double weight[4] = { -t * (t - 1) * (t - 2) / 6, (t + 1) * (t - 1) * (t - 2) / 2, -(t + 1) * t * (t - 2) / 2, (t + 1) * t * (t - 1) / 6 };
    memcpy(sweep_last, sweep_now, sizeof sweep_last);
    for (int side = 0; side < 2; side++)
        for (int a = 0; a < 3; a++) {
            double sum = 0;
            for (int k = 0; k < 4; k++)
                sum += weight[k] * sweep_points[(newest - k) & (SAMPLES - 1)][side][a];
            sweep_now[side][a] = (float)sum;
        }
}

/* The segment the game staged last runs between the last two points. */
void pc_trail_segment(void)
{
    float corner[4][3];
    memcpy(corner[0], sweep_last[0], sizeof corner[0]);
    memcpy(corner[1], sweep_now[0], sizeof corner[1]);
    memcpy(corner[2], sweep_last[1], sizeof corner[2]);
    memcpy(corner[3], sweep_now[1], sizeof corner[3]);
    pc_prim_stage_corners(corner);
    pc_prim_stage_blend(PC_BLEND_EFFECT_TRAIL);
    const drawn_trail* t = sweep_carried && !sweep_cells ? trail_slot(sweep_owner, 0) : NULL;
    if (t) /* the newest edge: on the blade between game frames too */
        pc_prim_stage_carried(1 | 4, t->list, t->instance, t->bone);
    sweep_cells++;
}

/* The sweep ends. The batch has `cells` segments from its first frame on, those a young trail does not have yet closed up at its end: the display's
 * in-between frames blend batches of one size, and the newest edge has to go with the blade from the start. */
void pc_trail_end(int cells)
{
    if (sweep_cells && vs_battle_commitPrims) {
        while (sweep_cells < cells && pc_prim_stage_closed(sweep_now[0]))
            sweep_cells++;
        vs_battle_commitPrims(sweep_owner);
    }
    sweep_owner = NULL;
}
