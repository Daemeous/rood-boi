/* Seeing Ashley through what stands in front of him (see_player.h; Native_Rendering.md "Seeing Ashley through
 * walls").
 *
 * The shape: a tube of see_player_radius world units about the line from the eye to his chest (see_player_height
 * above his feet). A room surface's fragment inside it is cut when it is
 *   - nearer the eye than his chest less see_player_stop, measured along the line (what stands behind him, or
 *     just in front of his body, is never cut), and
 *   - higher than see_player_floor above his feet (the floor he stands on, and anything lower, never is).
 * The floor rule is a height, not the surface's facing: a test on up-facing normals would also keep the tops of
 * crates, tables and steps in front of him (a lid floating over a cut box) and would cut a sloped floor or a ramp
 * he stands on wherever its normal leans past the threshold; one height tied to his feet keeps every floor he could
 * be standing on and cuts everything that rises between the eye and him.
 * The edge fades over see_player_softness of the radius (and the same length at the cut's end): in the soft look a
 * second pass blends the nearest cut surface back over what it hid at its remaining opacity (vk_render.inc
 * vk_draw_region), in the dither look a share of its pixels stays.
 *
 * Who asks: see_player auto (the default) cuts only while a camera that wants it draws the view
 * (pc_see_player_camera: the third-person camera), so the game's own camera looks as it always has; on cuts for
 * every camera in play. Never for the editor's or a plugin's free camera or during an event script (no body:
 * occlusion.c pc_occlusion_bodies), and only on Vulkan. */
#include "see_player.h"
#include "gameplay_walls.h" /* gameplay_walls hole: the game camera's hole */
#include "occlusion.h"
#include "render.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int pc_vk_active __attribute__((weak));
extern int pc_battle_event_running(void) __attribute__((weak));

int pc_see_player = PC_SEE_PLAYER_AUTO;
const char* const pc_see_player_names[2] = { "off", "auto" };
float pc_see_player_radius = 90;
float pc_see_player_taper = 0.75f;
float pc_see_player_behind = 8;
float pc_see_player_softness = 0.4f;
float pc_see_player_opacity = 0;
float pc_see_player_height = 100;
float pc_see_player_floor = 16;
float pc_see_player_stop = 40;
int pc_see_player_style = PC_SEE_PLAYER_SOFT;
const char* const pc_see_player_style_names[2] = { "soft", "dither" };
float pc_see_player_dither_scale = 1;
int pc_see_player_dither_noise = 0;

static float asked; /* the last request's weight */
static uint32_t asked_serial;
static int asked_ever;
static float strength; /* this game frame's (pc_see_player_frame) */

void pc_see_player_camera(float weight)
{
    asked = weight < 0 ? 0 : weight > 1 ? 1 : weight;
    asked_serial = render_frame_serial();
    asked_ever = 1;
}

float pc_see_player_frame(int free_camera)
{
    float s = 0;
    if (pc_gameplay_walls == PC_WALLS_HOLE)
        s = 1;
    else if (pc_see_player == PC_SEE_PLAYER_AUTO && asked_ever && render_frame_serial() - asked_serial <= 2)
        s = asked;
    if (free_camera || !(&pc_vk_active && pc_vk_active) || (pc_battle_event_running && pc_battle_event_running())
        || !(pc_see_player_radius > 0) || pc_see_player_opacity >= 1)
        s = 0;
    strength = s;
    return s;
}

int pc_see_player_body(float t, float chest[3], float feet[3])
{
    pc_occlusion_body b;
    if (pc_occlusion_bodies(&b, 1, 0) < 1 || b.slot != 0)
        return 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    for (int a = 0; a < 3; a++)
        feet[a] = b.previous[a] + (b.center[a] - b.previous[a]) * t;
    feet[1] += b.height * 0.5f; /* the body's middle down to the feet (y is down) */
    memcpy(chest, feet, 3 * sizeof *feet);
    chest[1] -= pc_see_player_height * b.scale;
    return 1;
}

/* ---- settings (settings file, RPC graphics and see_player, the dev panel, Lua) ---- */
typedef struct {
    const char* key;
    int* i;
    float* f;
    float lo, hi;
} tunable;
static const tunable tunables[] = {
    { "see_player_radius", NULL, &pc_see_player_radius, 0, 1024 },
    { "see_player_taper", NULL, &pc_see_player_taper, 0, 1 },
    { "see_player_behind", NULL, &pc_see_player_behind, -300, 300 },
    { "see_player_softness", NULL, &pc_see_player_softness, 0.01f, 1 },
    { "see_player_opacity", NULL, &pc_see_player_opacity, 0, 1 },
    { "see_player_height", NULL, &pc_see_player_height, 0, 300 },
    { "see_player_floor", NULL, &pc_see_player_floor, -200, 300 },
    { "see_player_stop", NULL, &pc_see_player_stop, -200, 400 },
    { "see_player_dither_scale", NULL, &pc_see_player_dither_scale, 1, 16 },
    { "see_player_dither_noise", &pc_see_player_dither_noise, NULL, 0, 1 },
};
#define TUNABLES ((int)(sizeof tunables / sizeof tunables[0]))

/* The first word of a value (quotes and blanks around it left out). */
static void word_of(const char* text, char word[32])
{
    int n = 0;
    while (*text == ' ' || *text == '\t' || *text == '"')
        text++;
    while (*text && *text != '"' && *text != ' ' && *text != '\t' && *text != '\r' && *text != '\n' && *text != ','
        && *text != '}' && n < 31)
        word[n++] = *text++;
    word[n] = 0;
}

int pc_see_player_setting(const char* key, const char* value)
{
    char word[32];
    if (!strcmp(key, "see_player")) {
        word_of(value, word);
        for (int k = 0; k < 2; k++)
            if (!strcmp(word, pc_see_player_names[k]) || (word[0] == '0' + k && !word[1]))
                pc_see_player = k;
        if (!strcmp(word, "false"))
            pc_see_player = PC_SEE_PLAYER_OFF;
        /* The retired on (the hole with every camera, the game's too): gameplay_walls hole. */
        if (!strcmp(word, "on") || !strcmp(word, "2") || !strcmp(word, "true"))
            pc_gameplay_walls = PC_WALLS_HOLE;
        return 1;
    }
    if (!strcmp(key, "see_player_style")) {
        word_of(value, word);
        for (int k = 0; k < 2; k++)
            if (!strcmp(word, pc_see_player_style_names[k]) || (word[0] == '0' + k && !word[1]))
                pc_see_player_style = k;
        return 1;
    }
    for (int i = 0; i < TUNABLES; i++) {
        const tunable* t = &tunables[i];
        if (strcmp(key, t->key))
            continue;
        word_of(value, word);
        char* end;
        float v = strtof(word, &end);
        if (!strcmp(word, "true") || !strcmp(word, "false"))
            v = word[0] == 't' ? 1.0f : 0.0f;
        else if (end == word)
            return 1;
        v = v < t->lo ? t->lo : v > t->hi ? t->hi : v;
        if (t->i)
            *t->i = (int)lroundf(v);
        else
            *t->f = v;
        return 1;
    }
    return 0;
}

const char* pc_see_player_key(int index)
{
    return index == 0 ? "see_player" : index == 1 ? "see_player_style" : index - 2 < TUNABLES ? tunables[index - 2].key : NULL;
}

void pc_see_player_settings_write(FILE* f)
{
    fprintf(f, "see_player %s\n", pc_see_player_names[pc_see_player & 1]);
    fprintf(f, "see_player_style %s\n", pc_see_player_style_names[pc_see_player_style & 1]);
    for (int i = 0; i < TUNABLES; i++) {
        if (tunables[i].i)
            fprintf(f, "%s %d\n", tunables[i].key, *tunables[i].i);
        else
            fprintf(f, "%s %g\n", tunables[i].key, *tunables[i].f);
    }
}

int pc_see_player_json_fields(char* out, int size)
{
    int used = snprintf(out, (size_t)size, "\"see_player\":\"%s\",\"see_player_style\":\"%s\"",
        pc_see_player_names[pc_see_player & 1], pc_see_player_style_names[pc_see_player_style & 1]);
    for (int i = 0; i < TUNABLES && used < size - 64; i++) {
        if (tunables[i].i)
            used += snprintf(out + used, (size_t)(size - used), ",\"%s\":%d", tunables[i].key, *tunables[i].i);
        else
            used += snprintf(out + used, (size_t)(size - used), ",\"%s\":%g", tunables[i].key, *tunables[i].f);
    }
    return used;
}

int pc_see_player_json(char* out, int size)
{
    if (size < 2)
        return 0;
    out[0] = '{';
    int used = 1 + pc_see_player_json_fields(out + 1, size - 1);
    float chest[3], feet[3];
    int body = pc_see_player_body(1, chest, feet);
    if (used < size - 200)
        used += snprintf(out + used, (size_t)(size - used),
            ",\"strength\":%g,\"asked\":%g,\"asked_frames\":%d,\"body\":%d,\"chest\":[%.1f,%.1f,%.1f],\"feet\":[%.1f,%.1f,%.1f]}",
            strength, asked_ever ? asked : 0, asked_ever ? (int)(render_frame_serial() - asked_serial) : -1, body,
            body ? chest[0] : 0, body ? chest[1] : 0, body ? chest[2] : 0, body ? feet[0] : 0, body ? feet[1] : 0,
            body ? feet[2] : 0);
    return used;
}
