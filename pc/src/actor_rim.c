/* The game's rim light on a character, drawn natively: actor_rim.h. */
#include "actor_rim.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern uint32_t render_frame_serial(void) __attribute__((weak));
extern int pc_dev_actor_of(const void* p) __attribute__((weak));

/* Defaults: the copy's colour at full strength, as wide as the copy showed (its offset on screen; under a game pixel,
 * a pixel at that share), the inner edge a little soft. */
float pc_actor_rim_strength = 1.0f;
float pc_actor_rim_width = 1.0f;
float pc_actor_rim_softness = 0.2f;

static struct {
    int on;
    float color[4], offset[4];
} pending;

/* The body draws of a game frame. */
#define BODIES 24
typedef struct {
    const void* actor;
    int slot, draws, rim;
    uint8_t color[3];
    int8_t offset[3];
} body_draw;
static body_draw bodies[BODIES], last_bodies[BODIES];
static int body_count, last_count;
static uint32_t body_serial;

static void note_body(const void* actor, int rim, const unsigned char color[3], const signed char offset[4])
{
    uint32_t serial = render_frame_serial ? render_frame_serial() : 0;
    if (serial != body_serial) {
        memcpy(last_bodies, bodies, sizeof bodies);
        last_count = body_count;
        body_count = 0;
        body_serial = serial;
    }
    for (int i = 0; i < body_count; i++)
        if (bodies[i].actor == actor) {
            bodies[i].draws++;
            return;
        }
    if (body_count == BODIES)
        return;
    body_draw* b = &bodies[body_count++];
    memset(b, 0, sizeof *b);
    b->actor = actor;
    b->slot = pc_dev_actor_of ? pc_dev_actor_of(actor) : -1;
    b->draws = 1;
    b->rim = rim;
    if (rim) {
        memcpy(b->color, color, 3);
        memcpy(b->offset, offset, 3);
    }
}

void pc_actor_rim_begin(const void* actor, int rim, const unsigned char color[3], const signed char offset[4])
{
    pending.on = 0;
    if (!actor)
        return;
    note_body(actor, rim, color, offset);
    if (!rim || !(color[0] | color[1] | color[2]))
        return;
    /* The copy's flat colour modulates its texels as the GPU does (128: the texel as it is). */
    for (int k = 0; k < 3; k++)
        pending.color[k] = color[k] / 128.0f, pending.offset[k] = offset[k];
    pending.color[3] = 1;
    pending.offset[3] = (unsigned char)offset[3];
    pending.on = 1;
}

int pc_actor_rim_take(float color[4], float offset[4])
{
    if (!pending.on)
        return 0;
    memcpy(color, pending.color, sizeof pending.color);
    memcpy(offset, pending.offset, sizeof pending.offset);
    return 1;
}

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* ---- the renderer's slots ---- */
static struct {
    float key[7]; /* colour rgb, offset xyz, otDepth */
    float view[3];
    unsigned used; /* the use counter when last drawn (0 free) */
} slots[PC_ACTOR_RIM_SLOTS];
static unsigned slot_clock;

int pc_actor_rim_slot(const float color[4], const float offset[4], const float view[3])
{
    if (color[3] <= 0)
        return 0;
    const float key[7] = { color[0], color[1], color[2], offset[0], offset[1], offset[2], offset[3] };
    unsigned now = ++slot_clock;
    int pick = -1;
    for (int i = 0; i < PC_ACTOR_RIM_SLOTS && pick < 0; i++)
        if (slots[i].used && !memcmp(slots[i].key, key, sizeof key))
            pick = i;
    if (pick < 0) { /* a free slot, else the longest unused (a few hundred draws: no longer in the picture) */
        for (int i = 0; i < PC_ACTOR_RIM_SLOTS; i++)
            if (pick < 0 || slots[i].used < slots[pick].used)
                pick = i;
        if (slots[pick].used && now - slots[pick].used < 512)
            return 0;
        memcpy(slots[pick].key, key, sizeof key);
    }
    memcpy(slots[pick].view, view, sizeof slots[pick].view);
    slots[pick].used = now;
    return pick + 1;
}

void pc_actor_rim_slots(float out[PC_ACTOR_RIM_SLOTS][2][4], float look[4])
{
    float strength = pc_actor_rim_strength < 0 ? 0 : pc_actor_rim_strength > 4 ? 4 : pc_actor_rim_strength;
    float width = pc_actor_rim_width < 0 ? 0 : pc_actor_rim_width > 4 ? 4 : pc_actor_rim_width;
    for (int i = 0; i < PC_ACTOR_RIM_SLOTS; i++) {
        for (int k = 0; k < 3; k++)
            out[i][0][k] = slots[i].key[k], out[i][1][k] = slots[i].view[k];
        out[i][0][3] = slots[i].used ? 1.0f : 0.0f;
        out[i][1][3] = 0;
    }
    look[0] = strength, look[1] = clamp01(pc_actor_rim_softness), look[2] = width, look[3] = 0;
}

/* ---- settings, RPC ---- */
static const struct {
    const char* key;
    float* value;
    float lo, hi;
} tunables[] = {
    { "actor_rim_strength", &pc_actor_rim_strength, 0, 4 },
    { "actor_rim_width", &pc_actor_rim_width, 0, 4 },
    { "actor_rim_softness", &pc_actor_rim_softness, 0, 1 },
};
#define TUNABLES ((int)(sizeof tunables / sizeof tunables[0]))

int pc_actor_rim_setting(const char* key, const char* value)
{
    for (int i = 0; i < TUNABLES; i++) {
        if (strcmp(key, tunables[i].key))
            continue;
        while (*value == ' ' || *value == '\t' || *value == '"')
            value++;
        char* end;
        float v = strtof(value, &end);
        if (end != value && isfinite(v))
            *tunables[i].value = v < tunables[i].lo ? tunables[i].lo : v > tunables[i].hi ? tunables[i].hi : v;
        return 1;
    }
    return 0;
}

const char* pc_actor_rim_key(int index)
{
    return index >= 0 && index < TUNABLES ? tunables[index].key : NULL;
}

void pc_actor_rim_settings_write(void* file)
{
    for (int i = 0; i < TUNABLES; i++)
        fprintf((FILE*)file, "%s %g\n", tunables[i].key, *tunables[i].value);
}

int pc_actor_rim_json(char* out, int size)
{
    int used = snprintf(out, (size_t)size, "{");
    for (int i = 0; i < TUNABLES && used < size - 64; i++)
        used += snprintf(out + used, (size_t)(size - used), "\"%s\":%g,", tunables[i].key, *tunables[i].value);
    /* The last whole frame's bodies (the frame being drawn when none finished yet). */
    const body_draw* list = last_count || !body_count ? last_bodies : bodies;
    int count = last_count || !body_count ? last_count : body_count;
    used += snprintf(out + used, (size_t)(size - used), "\"bodies\":[");
    for (int i = 0; i < count && used < size - 160; i++) {
        const body_draw* b = &list[i];
        used += snprintf(out + used, (size_t)(size - used),
            "%s{\"slot\":%d,\"draws\":%d,\"rim\":%d,\"color\":[%d,%d,%d],\"offset\":[%d,%d,%d]}", i ? "," : "", b->slot,
            b->draws, b->rim, b->color[0], b->color[1], b->color[2], b->offset[0], b->offset[1], b->offset[2]);
    }
    /* The renderer's rim slots (as last drawn): colour (/ 128), the copy's offset (world, otDepth), it in view space. */
    used += snprintf(out + used, (size_t)(size - used), "],\"slots\":[");
    for (int i = 0, n = 0; i < PC_ACTOR_RIM_SLOTS && used < size - 200; i++)
        if (slots[i].used)
            used += snprintf(out + used, (size_t)(size - used),
                "%s{\"tag\":%d,\"color\":[%g,%g,%g],\"offset\":[%g,%g,%g,%g],\"view\":[%g,%g,%g]}", n++ ? "," : "", i + 1,
                slots[i].key[0], slots[i].key[1], slots[i].key[2], slots[i].key[3], slots[i].key[4], slots[i].key[5],
                slots[i].key[6], slots[i].view[0], slots[i].view[1], slots[i].view[2]);
    if (used < size - 3)
        used += snprintf(out + used, (size_t)(size - used), "]}");
    return used;
}
