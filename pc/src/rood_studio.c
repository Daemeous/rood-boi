/* rood-studio (pc/docs/plans/2026-11-24-standalone-studio-design.md): the standalone model studio's app. Entered from main() once the window and
 * renderer are up, instead of the game: no title, no save, no room, no overlays, no game loop. A model is read from the disc by the native
 * decoders (native_model/), its texture and palette go into the emulated VRAM the way the loader's LoadImage puts them, and every frame is the
 * frame's items alone (draw_items.h, as the ending's are): one native list, drawn by the renderer. */
#include "view.h"
#include "frames.h"
#include "asset_catalog.h"
#include "item_catalog.h"
#include "draw_items.h"
#include "gte_value_core.h"
#include "native_model/native_model.h"
#include "render.h"
#include "image_table.h"
#include "photo_view.h"
#include "scene_capture.h"
#include "studio.h"
#include "studio_stage.h"
#include "ui/item_names.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

extern int pc_vsync_wait_frames(void) __attribute__((weak));
extern void pc_vblank_wait(void);
extern void pc_rt_finish(void) __attribute__((weak)); /* render_thread.c */
extern void pc_present_dump_request(const char*, int, int) __attribute__((weak));
extern void pc_log(const char*);
extern void pc_emissive_model_mesh(uint32_t mesh, uint32_t model, uint64_t key) __attribute__((weak));
extern int pc_live_camera_active(void) __attribute__((weak));
extern unsigned pc_presents __attribute__((weak)); /* gl_present.c: images presented */
extern void pc_scene_room(const void* data);
extern void pc_scene_camera(const void* view);
extern void pc_studio_app_room(unsigned char* block, unsigned length);
extern int pc_studio_app_look(const char* name);
extern void pc_studio_app_stage(pc_stage_cfg*, int*);
extern int pc_studio_app_sky(int*);
/* boot_sdk.c's own: what LoadImage, vs_main_setDrawArea and vs_main_setDisplay hand the renderer */
extern void pc_vram_clear(int x, int y, int w, int h, int r, int g, int b);
extern void pc_draw_env(int frame, const int local[4], const int offset[2], int tpage);
extern void pc_display_env(int frame, const int area[4]);

/* santa_hat.c, the setting santa_hats (ROOD_STUDIO_HATS 1 shows them whatever it says: the hats' fit on every model) */
extern void pc_santa_hat_add(uint32_t list, const pc_nm_model* model, const render_transform* palette, unsigned colour);
extern int pc_santa_hats;
static int hats_shown(void)
{
    static int asked = -1;
    if (asked < 0) {
        const char* value = getenv("ROOD_STUDIO_HATS");
        asked = value && *value == '1';
    }
    return asked || pc_santa_hats;
}

typedef struct {
    pc_nm_model model;
    int texture_slot, actor_slot; /* the texture slot (page, rows) and the actor slot (CLUT rows) the model stands in */
    int v_add, u_add;
    unsigned tpage, clut;
    render_mesh mesh;
    int bones;
    uint64_t key;
    unsigned char* zud; /* an enemy's file (its weapon and shield are parts of it) */
    unsigned zud_size;
} loaded_model;

/* The enemy's ZUD file name from the studio's catalog (pc/assets/studio/catalog.json: {"id": 14, "file": "Z009U01"}, ids and file names only). */
static int enemy_file(int id, char* out, size_t size)
{
    const char* path = getenv("ROOD_STUDIO_CATALOG");
    FILE* f = fopen(path && *path ? path : "pc/assets/studio/catalog.json", "rb");
    if (!f)
        return 0;
    char* text = malloc(1 << 20);
    size_t n = text ? fread(text, 1, (1 << 20) - 1, f) : 0;
    fclose(f);
    if (!text)
        return 0;
    text[n] = 0;
    char key[40];
    snprintf(key, sizeof key, "{\"id\": %d, \"file\": \"", id);
    char* at = strstr(text, key);
    int ok = 0;
    if (at) {
        at += strlen(key);
        char* end = strchr(at, '"');
        if (end && (size_t)(end - at) < size)
            memcpy(out, at, (size_t)(end - at)), out[end - at] = 0, ok = 1;
    }
    free(text);
    return ok;
}

static int disc(const char* path, unsigned char** data, unsigned* size)
{
    if (pc_asset_source_present() && (*data = pc_asset_load(path, size)))
        return 1;
    fprintf(stderr, "[rood-studio] cannot read %s from the disc (the image: ROOD_DISC, else disks/SLUS-01040.bin; its unpacked files: --setup unpack IMAGE FOLDER, or ROOD_ASSETS=files)\n", path);
    return 0;
}

/* GetTPage / GetClut as libgpu has them. */
static unsigned tpage_word(int depth, int x, int y) { return (unsigned)(((depth & 3) << 7) | ((y & 0x100) >> 4) | ((x & 0x3ff) >> 6)); }
static unsigned clut_word(int x, int y) { return (unsigned)((y << 6) | ((x >> 4) & 0x3f)); }

static int held_uploads;

static void studio_texture_upload(const pc_nm_texture* texture, const void* texels)
{
    if (held_uploads)
        pc_vram_upload_held(texture->place.x, texture->place.y, texture->words, texture->rows, texels, PC_IMAGE_TEXTURE,
            texture->kind == PC_NM_TEXTURE_WEAPON ? "weapon.texture" : "model.texture");
    else
        pc_nm_texture_upload(texture, texels);
}

static void studio_palette_upload(int x, int y, int words, const void* colors)
{
    if (held_uploads)
        pc_vram_upload_held(x, y, words, 1, colors, PC_IMAGE_PALETTE, "model.palette");
    else
        pc_nm_palette_upload(x, y, words, colors);
}

/* The texture and palette of `texture_from` (the model itself, or the model whose texture it shares) into the slot: the same texture object and uploads the game's loaders use. */
static void put_texture(loaded_model* lm, const pc_nm_model* texture_from)
{
    if (!texture_from->has_texture)
        return;
    pc_nm_texture texture;
    if (!pc_nm_texture_at(&texture, PC_NM_TEXTURE_ACTOR, lm->texture_slot, texture_from->texture_width, texture_from->texture_height))
        return;
    studio_texture_upload(&texture, texture_from->texels);
    /* the palette, at the actor slot's two CLUT rows (the loader's vs_main_loadClut slots index + 4 and index + 0x16) */
    studio_palette_upload(768, pc_nm_actor_palette_row(lm->actor_slot, 0), texture_from->colours, texture_from->palette);
    studio_palette_upload(768, pc_nm_actor_palette_row(lm->actor_slot, 1), texture_from->colours, texture_from->palette);
    lm->tpage = tpage_word(texture_from->eight_bit ? 1 : 0, texture.place.x, texture.place.y);
    lm->clut = clut_word(768, pc_nm_actor_palette_row(lm->actor_slot, 0));
}

/* The game's table from a weapon's material to the palette it takes of the file's seven (_weaponMaterialPaletteMap; rood_studio_smoke.py checks the first entries). */
static const unsigned char material_palette[16] = { 0, 5, 6, 1, 0, 2, 3, 4, 6, 15, 16, 9, 10, 7, 12, 17 };

/* The mesh, key and bone count of a decoded model (the page and CLUT words are set). */
static int make_mesh(loaded_model* lm, const char* what)
{
    render_polygon* polygons = NULL;
    int count = pc_nm_polygons(&lm->model, lm->u_add, lm->v_add, &polygons);
    if (count <= 0) {
        fprintf(stderr, "[rood-studio] %s: the polygons are not valid\n", what);
        return -1;
    }
    lm->mesh = render_mesh_create(polygons, count);
    free(polygons);
    lm->key = pc_nm_content_key(&lm->model, lm->u_add, lm->v_add);
    if (lm->mesh && !lm->model.wep && lm->model.bones > 1 && lm->model.bones <= RENDER_MAX_BONES) { /* the bind pose: material detail's one object frame across the bone seams */
        pc_nm_pose pose;
        render_transform rest[RENDER_MAX_BONES];
        pc_nm_pose_zero(&lm->model, &pose);
        if (pc_nm_pose_transforms(&lm->model, &pose, rest) >= 0 && pose.actor_scale > 0) {
            float offset[RENDER_MAX_BONES][3];
            for (int b = 0; b < lm->model.bones; b++)
                for (int k = 0; k < 3; k++)
                    offset[b][k] = rest[b].translation[k] / pose.actor_scale;
            render_mesh_rest(lm->mesh, offset, lm->model.bones);
        }
    }
    if (lm->mesh && pc_emissive_model_mesh)
        pc_emissive_model_mesh(lm->mesh, pc_nm_mesh_hash(&lm->model, lm->u_add, lm->v_add), lm->key);
    int most = 0;
    for (int v = 0; v < lm->model.vertices; v++)
        most = lm->model.bone_of[v] + 1 > most ? lm->model.bone_of[v] + 1 : most;
    lm->bones = most;
    return lm->mesh ? 0 : -1;
}

/* A weapon (or shield) file into the loader's weapon slot `wep_slot` (0..19: its texture's place), held by the bone `unk11` names (0xF0 weapon, 0xF1 shield) of
 * the actor in `actor_slot`: _parseWep and _loadMaterialPalette. */
static int load_wep_part(loaded_model* lm, const unsigned char* data, unsigned size, int wep_slot, int unk11, int material)
{
    char err[160];
    memset(lm, 0, sizeof *lm);
    lm->actor_slot = 9;
    if (pc_nm_wep_decode(data, size, &lm->model, err, sizeof err)) {
        fprintf(stderr, "[rood-studio] weapon: %s\n", err);
        return -1;
    }
    const pc_nm_model* w = &lm->model;
    lm->texture_slot = wep_slot;
    pc_nm_texture texture;
    if (!pc_nm_texture_at(&texture, PC_NM_TEXTURE_WEAPON, wep_slot, w->texture_width, 32))
        return -1;
    lm->v_add = texture.place.v_add, lm->u_add = texture.place.u_add; /* the loader's fix-up: the page row 0xE0, the page column the slot's parity */
    studio_texture_upload(&texture, w->texels);
    lm->tpage = tpage_word(1, texture.place.page_x, texture.place.page_y);
    /* the CLUT slot: unk11 + 2 * actor slot + 16, its row and column from it (the first palette, then the material's after it) */
    int c = (unk11 + 2 * lm->actor_slot + 16) & 255;
    int palette = material >= 0 && material < 16 ? material_palette[material] : 0;
    if (palette > 6)
        palette = 0;
    unsigned first = w->wep_first_palette_bytes, second = w->wep_palette_bytes;
    unsigned char* clut = calloc(1, first + second);
    memcpy(clut, w->palette, first);
    memcpy(clut + first, w->wep_palettes + (size_t)palette * second, second);
    int x, y;
    pc_nm_weapon_palette_at(c, &x, &y);
    studio_palette_upload(x, y, (int)(first + second) / 2, clut);
    free(clut);
    lm->clut = clut_word(x, y);
    return make_mesh(lm, "weapon");
}

static int standalone_weapon_material; /* a weapon shown alone: its material (studio_view.weapon_material) */

static int load_model(loaded_model* lm, const char* kind, int id, int texture_slot)
{
    memset(lm, 0, sizeof *lm);
    lm->texture_slot = texture_slot;
    lm->actor_slot = 9; /* the in-game studio's (the highest free actor slot) */
    char path[64], err[160];
    unsigned char *file = NULL, *base_file = NULL;
    unsigned size = 0, base_size = 0;
    const unsigned char* shp = NULL;
    size_t shp_size = 0;
    if (!strcmp(kind, "weapon")) {
        snprintf(path, sizeof path, "OBJ/%02X.WEP", id);
        if (!disc(path, &file, &size))
            return -1;
        int r = load_wep_part(lm, file, size, 2, 0xF0, standalone_weapon_material); /* the in-game studio's weapon slot (an even one) */
        free(file);
        return r;
    }
    if (!strcmp(kind, "enemy")) {
        char name[16];
        if (!enemy_file(id, name, sizeof name)) {
            fprintf(stderr, "[rood-studio] the catalog has no enemy %d\n", id);
            return -1;
        }
        snprintf(path, sizeof path, "MAP/%s.ZUD", name);
        if (!disc(path, &file, &size))
            return -1;
        unsigned at = size > 16 ? (unsigned)(file[8] | file[9] << 8 | file[10] << 16 | (unsigned)file[11] << 24) : 0;
        if (!at || at >= size) {
            free(file);
            return -1;
        }
        shp = file + at, shp_size = size - at;
        lm->zud = file; /* kept: its weapon and shield are parts of it */
        lm->zud_size = size;
    } else {
        snprintf(path, sizeof path, "OBJ/%02X.SHP", id);
        const char* own = getenv("ROOD_STUDIO_MODELS"); /* a folder of the user's own character files (NN.SHP, NN in hex): looked at before the disc (a model made for the game, a test's stand-in) */
        FILE* mine = NULL;
        if (own && *own) {
            char at[512];
            snprintf(at, sizeof at, "%s/%02X.SHP", own, id);
            mine = fopen(at, "rb");
        }
        if (mine) {
            fseek(mine, 0, SEEK_END);
            size = (unsigned)ftell(mine);
            fseek(mine, 0, SEEK_SET);
            file = malloc(size ? size : 1);
            if (!file || fread(file, 1, size, mine) != size) {
                fclose(mine);
                free(file);
                return -1;
            }
            fclose(mine);
        } else if (!disc(path, &file, &size))
            return -1;
        shp = file, shp_size = size;
    }
    int r = pc_nm_shp_decode(shp, shp_size, &lm->model, err, sizeof err);
    if (!lm->zud)
        free(file);
    if (r) {
        fprintf(stderr, "[rood-studio] %s: %s\n", path, err);
        return -1;
    }
    pc_nm_model base;
    memset(&base, 0, sizeof base);
    int have_base = 0;
    if (lm->model.shared_model >= 0) { /* the model whose texture this one shares, decoded for its texture alone */
        snprintf(path, sizeof path, "OBJ/%02X.SHP", lm->model.shared_model);
        if (!disc(path, &base_file, &base_size) || pc_nm_shp_decode(base_file, base_size, &base, err, sizeof err)) {
            free(base_file);
            return -1;
        }
        free(base_file);
        have_base = 1;
    }
    pc_nm_texture_slot place;
    if (!pc_nm_actor_texture_slot(texture_slot, &place))
        return -1;
    lm->v_add = place.v_add;
    put_texture(lm, have_base ? &base : &lm->model);
    if (have_base)
        pc_nm_free(&base);
    return make_mesh(lm, path);
}

static void free_model(loaded_model* lm)
{
    if (lm->mesh)
        render_mesh_destroy(lm->mesh);
    pc_nm_free(&lm->model);
    free(lm->zud);
    memset(lm, 0, sizeof *lm);
}

/* The studio's view of a model (studio.cpp put_camera, the editor's photo camera): the GTE rows with the pixel aspect in x. */
typedef struct {
    float yaw, elevation, distance, fov; /* degrees */
    float target[3];
} view_t;
static void make_camera(const view_t* v, render_camera* cam)
{
    const float pi = 3.14159265f;
    float yaw = v->yaw * pi / 180, pitch = -v->elevation * pi / 180;
    float f[3] = { cosf(pitch) * sinf(yaw), -sinf(pitch), cosf(pitch) * cosf(yaw) };
    float r[3] = { f[2], 0, -f[0] };
    float rl = sqrtf(r[0] * r[0] + r[2] * r[2]);
    r[0] /= rl, r[2] /= rl;
    float u[3] = { r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0] };
    float eye[3];
    for (int k = 0; k < 3; k++)
        eye[k] = v->target[k] - f[k] * v->distance;
    const float aspect = 1.126f; /* what the game's view matrix carries in x (the pixel aspect, 4:3 on a 320 x 224 picture) */
    for (int k = 0; k < 3; k++) {
        cam->rotation[0][k] = r[k] * aspect, cam->rotation[1][k] = -u[k], cam->rotation[2][k] = f[k];
    }
    for (int a = 0; a < 3; a++)
        cam->translation[a] = -(cam->rotation[a][0] * eye[0] + cam->rotation[a][1] * eye[1] + cam->rotation[a][2] * eye[2]);
    cam->h = 312.0f * tanf(20.0f * pi / 180) / tanf(v->fov * 0.5f * pi / 180);
    cam->ofx = 160, cam->ofy = 112;
    cam->view_n = pc_view_n();
}

/* The field's two frame buffers (vs_render_configureFieldDisplay 320 x 240): draw into one, show the other. */
static int background = 30;
static void screen_init(void)
{
    vs_gte_set_projection_origin(160, 112);
    vs_gte_set_projection_distance(312);
}
static void put_frame(int buffer)
{
    int r[4];
    pc_frames_place(buffer ? PC_FRAME_1 : PC_FRAME_0, (const int[4]) { 0, 0, 320, 224 }, r);
    pc_display_env(buffer ? PC_FRAME_1 : PC_FRAME_0, (const int[4]) { 0, 0, 320, 224 });
    pc_draw_env(buffer ? PC_FRAME_1 : PC_FRAME_0, (const int[4]) { 0, 0, 320, 224 }, (const int[2]) { 0, 0 }, 10);
    pc_vram_clear(r[0], r[1], r[2], r[3], background, background, background);
}

/* ---- the in-game studio's dump (render_mesh_reference, RPC studio dump_model): what the renderer was given for a model the game loaded ---- */

typedef struct {
    int polygons, bones, override_flags;
    unsigned tpage, clut, colour;
    render_polygon* polygon;
    render_transform palette[RENDER_MAX_BONES];
    render_camera camera;
    pc_nm_actor_pose state; /* the game's pose state of the draw (the dump's .pose file: actor_native.c pc_actor_native_pose_dump); state.bones 0: none */
} reference_t;

/* The pose state the game wrote beside a dump (<path>.pose); 0 when the file is not there. */
static int read_pose_state(const char* reference, pc_nm_actor_pose* s)
{
    char path[1100];
    snprintf(path, sizeof path, "%s.pose", reference);
    FILE* f = fopen(path, "rb");
    if (!f)
        return 0;
    int head[2], tail[4];
    memset(s, 0, sizeof *s);
    int ok = fread(head, sizeof head, 1, f) == 1 && head[0] == 0x45534f50 && head[1] > 0 && head[1] <= RENDER_MAX_BONES;
    if (ok) {
        s->bones = head[1];
        ok = fread(s->turns, sizeof s->turns[0], (size_t)s->bones, f) == (size_t)s->bones && fread(s->scale_keys, sizeof s->scale_keys[0], (size_t)s->bones, f) == (size_t)s->bones
            && fread(tail, sizeof tail, 1, f) == 1;
    }
    fclose(f);
    if (!ok) {
        s->bones = 0;
        return 0;
    }
    s->actor_scale = tail[0], s->rotation_x = tail[1], s->facing = tail[2], s->rotation_z = tail[3];
    return 1;
}

static int read_reference(const char* path, reference_t* r)
{
    FILE* f = fopen(path, "rb");
    if (!f)
        return -1;
    int32_t head[8];
    if (fread(head, sizeof head, 1, f) != 1 || head[0] != 0x31524d52 || head[7] != (int32_t)sizeof(render_polygon) || head[1] <= 0 || head[2] > RENDER_MAX_BONES) {
        fclose(f);
        return -1;
    }
    r->polygons = head[1], r->bones = head[2], r->override_flags = head[3];
    r->tpage = (unsigned)head[4], r->clut = (unsigned)head[5], r->colour = (unsigned)head[6];
    r->polygon = malloc((size_t)r->polygons * sizeof(render_polygon));
    int ok = fread(r->polygon, sizeof(render_polygon), (size_t)r->polygons, f) == (size_t)r->polygons
        && fread(r->palette, sizeof(render_transform), (size_t)r->bones, f) == (size_t)r->bones && fread(&r->camera, sizeof r->camera, 1, f) == 1;
    fclose(f);
    return ok ? 0 : -1;
}

/* Decode equality: every polygon of the model as the studio decodes it against the game's, the page and CLUT words, the content key. */
static int compare_reference(const loaded_model* lm, const reference_t* r, unsigned long long expect_key, int have_key)
{
    render_polygon* mine = NULL;
    int count = pc_nm_polygons(&lm->model, lm->u_add, lm->v_add, &mine);
    int bad = 0;
    long diff[8] = { 0 };
    if (count != r->polygons) {
        fprintf(stderr, "[rood-studio] compare: %d polygons here, %d in the game\n", count, r->polygons);
        bad = 1;
    }
    for (int i = 0; i < count && i < r->polygons; i++) {
        const render_polygon *a = &mine[i], *b = &r->polygon[i];
        int corners = a->flags & RENDER_POLY_QUAD ? 4 : 3;
        for (int k = 0; k < corners; k++) {
            for (int c = 0; c < 3; c++)
                diff[0] += a->position[k][c] != b->position[k][c];
            diff[1] += a->uv[k][0] != b->uv[k][0] || a->uv[k][1] != b->uv[k][1];
            diff[2] += memcmp(a->rgb[k], b->rgb[k], 3) != 0;
            diff[3] += a->bone[k] != b->bone[k];
        }
        diff[4] += a->code != b->code, diff[5] += a->flags != b->flags, diff[6] += a->bias != b->bias, diff[7] += a->tpage != b->tpage || a->clut != b->clut;
    }
    for (int i = 0; i < 8; i++)
        bad |= diff[i] != 0;
    int page_ok = (lm->tpage == r->tpage) && (lm->clut == r->clut);
    int key_ok = !have_key || lm->key == expect_key;
    fprintf(stderr,
        "[rood-studio] compare: polygons %d/%d, differences: position %ld uv %ld colour %ld bone %ld code %ld flags %ld bias %ld page %ld; page %04x/%04x clut %04x/%04x %s; key %010llx %s\n",
        count, r->polygons, diff[0], diff[1], diff[2], diff[3], diff[4], diff[5], diff[6], diff[7], lm->tpage, r->tpage, lm->clut, r->clut,
        page_ok ? "same" : "DIFFER", (unsigned long long)lm->key, key_ok ? "same" : "DIFFERS");
    free(mine);
    return bad || !page_ok || !key_ok;
}

/* (exact_pose: the game's own turns, read from its actor record, must be the player's bone for bone.)
 * The skeleton against the game's: the animation the game started, decoded here, at the time that fits the game's bone matrices best (the game's
 * render replays a few frames from where it held, so the time is not known), every bone within a few units. */
static int pose_hold = -1, pose_sets = 0, pose_drawn = 1; /* --hold N (the weapon the character holds: its sequence set), --sets (the character's sequence sets), --sheathed */
static int pose_playback = 0; /* --event-playback: the game is in its event-playback phase (vs_event_playbackPhase 4) */
static int pose_stance = 0; /* --stance-a5, --stance-a0-3, --stance-a6: the actor's stance flags the animation numbers are mapped by (bits 0, 1, 2) */
static int pose_radius = 0; /* --radius N: the actor's collisionRadius */
static int pose_tickspeed = 2; /* --tickspeed N: the game's update spacing (the studio's game plays at 4) */
static int pose_steps = -1, pose_window = 1; /* --steps N --steps-window W: with --events, the game's pose is looked for only at N - W .. N + W updates from the start (the game's update count) */
static int compare_pose(const loaded_model* lm, const reference_t* r, int animation, float tolerance, int exact_pose, int events, int handover)
{
    if (!lm->model.bone || lm->model.wep || r->bones > lm->model.bones)
        return 0;
    pc_nm_table common, battle;
    memset(&common, 0, sizeof common), memset(&battle, 0, sizeof battle);
    if (lm->zud)
        for (int part = 3; part < 5; part++) {
            const unsigned char* at = lm->zud + 8 + 8 * part;
            unsigned offset = (unsigned)(at[0] | at[1] << 8 | at[2] << 16 | (unsigned)at[3] << 24), length = (unsigned)(at[4] | at[5] << 8 | at[6] << 16 | (unsigned)at[7] << 24);
            if (length > 8 && offset + length <= lm->zud_size)
                pc_nm_table_from_block(lm->zud + offset, length, part == 3 ? &common : &battle);
        }
    if (!lm->zud && pose_sets) { /* a character: the sequence sets its shape's header lists, the weapon category's from the held weapon */
        unsigned char *c, *b;
        unsigned cs, bs;
        int category;
        if (pc_studio_sequences(lm->model.overlays, pose_hold, &c, &cs, &b, &bs, &category)) {
            pc_nm_table_from_block(c, cs, &common);
            if (b)
                pc_nm_table_from_block(b, bs, &battle);
        }
    }
    pc_nm_table table;
    int index;
    if (pc_nm_find_animation(&lm->model, common.bytes ? &common : NULL, battle.bytes ? &battle : NULL, animation, &table, &index)) {
        fprintf(stderr, "[rood-studio] pose: no animation %d in the model's tables\n", animation);
        return 1;
    }
    pc_nm_anim* a = pc_nm_anim_open(&lm->model, &table, index);
    if (!a)
        return 1;
    if (handover) { /* the animations that hand over play on (the world: the model's tables, the studio's weapon drawn and no stance) */
        pc_nm_world world;
        memset(&world, 0, sizeof world);
        world.common = common.bytes ? &common : NULL, world.battle = battle.bytes ? &battle : NULL, world.animation = animation;
        world.weapon_drawn = pose_drawn, world.action_done = 1, world.tickspeed = pose_tickspeed, world.collision_radius = pose_radius, world.event_playback = pose_playback;
        world.stance_a5 = pose_stance & 1, world.stance_a0_3 = pose_stance >> 1 & 1, world.stance_a6 = pose_stance >> 2 & 1;
        pc_nm_anim_world(a, &world);
    }
    int frames = pc_nm_anim_frames(a), best_time = 0, best_within = -1;
    int best_exact = -1, exact_time = 0, exact_bone_diff = 0, exact_worst = 4096;
    char odd_scale[400] = ""; /* the game's own pose state (the turns and scale keys) against the player's, bone for bone */
    float best_worst = 1e30f;
    char odd[160] = "";
    for (int t = 1; t <= (events ? 600 : (frames < 400 ? frames : 400) + 1); t++) {
        if (events && pose_steps >= 0 && (t < pose_steps - pose_window || t > pose_steps + pose_window))
            continue;
        pc_nm_pose pose;
        if (events)
            pc_nm_anim_play(a, t, &pose, NULL, NULL); /* t updates of the actor from the animation's start, its script run */
        else
            pc_nm_anim_pose(a, t, &pose);
        if (r->state.bones) {
            pc_nm_pose game;
            pc_nm_pose_read(&r->state, &game);
            int same = 0, worst_turn = 0;
            for (int i = 0; i < r->state.bones; i++) {
                for (int k = 0; k < 3; k++) {
                    int d = (pose.rot[i][k] - game.rot[i][k]) & 0xfff;
                    if (d > 2048)
                        d = 4096 - d;
                    worst_turn = d > worst_turn ? d : worst_turn;
                }
                same += !memcmp(pose.rot[i], game.rot[i], sizeof pose.rot[i]) && !memcmp(pose.scale[i], game.scale[i], sizeof pose.scale[i]);
            }
            if (same > best_exact || (same == best_exact && worst_turn < exact_worst)) {
                best_exact = same, exact_time = t, exact_worst = worst_turn;
                odd_scale[0] = 0;
                for (int i = 0; i < r->state.bones; i++)
                    if (memcmp(pose.scale[i], game.scale[i], sizeof pose.scale[i]))
                        snprintf(odd_scale + strlen(odd_scale), sizeof odd_scale - strlen(odd_scale), " %d: (%d %d %d) not (%d %d %d)", i, pose.scale[i][0], pose.scale[i][1], pose.scale[i][2],
                            game.scale[i][0], game.scale[i][1], game.scale[i][2]);
            }
        }
        for (int k = 0; k < 3; k++)
            pose.position[k] = r->palette[0].translation[k] - (float)pose.offset[k] * pose.actor_scale;
        render_transform out[RENDER_MAX_BONES];
        if (pc_nm_pose_transforms(&lm->model, &pose, out) < 0)
            break;
        int within = 0;
        float worst = 0;
        char list[160] = "";
        for (int i = 0; i < r->bones; i++) {
            float e = 0;
            for (int c = 0; c < 3; c++)
                e = fmaxf(e, fabsf(out[i].translation[c] - r->palette[i].translation[c]));
            if (e <= tolerance)
                within++;
            else
                snprintf(list + strlen(list), sizeof list - strlen(list), " %d", i);
            worst = fmaxf(worst, e);
        }
        if (within > best_within || (within == best_within && worst < best_worst))
            best_within = within, best_worst = worst, best_time = t, snprintf(odd, sizeof odd, "%s", list);
    }
    pc_nm_anim_close(a);
    fprintf(stderr, "[rood-studio] pose: animation %d (%d frames), the closest time %d: %d of %d bones within %.0f units (largest error %.2f); not matched:%s\n",
        animation, frames, best_time, best_within, r->bones, tolerance, best_worst, best_within == r->bones ? " none" : odd);
    if (r->state.bones) {
        exact_bone_diff = r->state.bones - best_exact;
        fprintf(stderr, "[rood-studio] pose state: the game's turns and scale keys against the player's: time %d, %d of %d bones equal, the largest turn difference %d of 4096%s\n", exact_time,
            best_exact, r->state.bones, exact_worst, exact_bone_diff ? " DIFFER" : "");
        if (odd_scale[0])
            fprintf(stderr, "[rood-studio] pose state: scale keys that differ (the player's, then the game's):%s\n", odd_scale);
    }
    return best_within != r->bones || (exact_pose && exact_bone_diff != 0);
}

/* The slot geometry against the game's own slot records (rood_studio_smoke.py hands it vs_render_legacyActorTextureSlots, 24 records, then vs_battle_wepTextures, 20, as hex: the
 * game's init builds them from native_model's slots, and the loaders' rectangles and fix-ups read the same): each record's page words (the page's corner) and CLUT word are
 * what the studio's own helpers make of the slot. */
static int check_slots(const char* hex)
{
    unsigned char data[24 * 8 + 20 * 8];
    if (strlen(hex) != sizeof data * 2)
        return 1;
    for (unsigned i = 0; i < sizeof data; i++) {
        unsigned v;
        if (sscanf(hex + i * 2, "%2x", &v) != 1)
            return 1;
        data[i] = (unsigned char)v;
    }
    int bad = 0;
    for (int slot = 0; slot < 44; slot++) {
        int weapon = slot >= 24, i = weapon ? slot - 24 : slot;
        const unsigned char* r = data + slot * 8;
        unsigned tpage = (unsigned)(r[0] | r[1] << 8) & 0x1f, clut = (unsigned)(r[2] | r[3] << 8);
        pc_nm_texture_slot place;
        unsigned want_tpage, want_clut;
        if (weapon) {
            int x, y;
            if (!pc_nm_weapon_texture_slot(i, &place))
                return 1;
            pc_nm_weapon_palette_at(i, &x, &y);
            want_tpage = tpage_word(1, place.page_x, place.page_y) & 0x1f, want_clut = clut_word(x, y);
        } else {
            if (!pc_nm_actor_texture_slot(i, &place))
                return 1;
            want_tpage = tpage_word(0, place.page_x, place.page_y) & 0x1f, want_clut = clut_word(768, pc_nm_actor_palette_row(i < 12 ? i : 1, 0));
        }
        if (tpage != want_tpage || clut != want_clut) {
            fprintf(stderr, "[rood-studio] %s texture slot %d: the game's page %x and CLUT %x, here %x and %x\n", weapon ? "weapon" : "actor", i, tpage, clut, want_tpage, want_clut);
            bad = 1;
        }
    }
    pc_nm_texture_slot out;
    bad |= pc_nm_actor_texture_slot(24, &out) || pc_nm_actor_texture_slot(-1, &out) || pc_nm_weapon_texture_slot(20, &out);
    fprintf(stderr, "[rood-studio] the 24 actor and 20 weapon texture slots %s the game's records\n", bad ? "differ from" : "equal");
    return bad;
}

/* The animation scripts' commands that change a pose, by the animations that hold them (the enemies' tables): `rood-studio --scan-events`. */
static int scan_events(void)
{
    const char* path = getenv("ROOD_STUDIO_CATALOG");
    FILE* f = fopen(path && *path ? path : "pc/assets/studio/catalog.json", "rb");
    if (!f)
        return 1;
    char* text = malloc(1 << 20);
    size_t n = fread(text, 1, (1 << 20) - 1, f);
    fclose(f);
    text[n] = 0;
    char* at = strstr(text, "\"enemies\"");
    if (!at)
        return 1;
    static const int ops[] = { 1, 2, 13, 19, 20, 21, 22, 23, 24, 26, 27, 29, 55, 56, 57 };
    for (char* p = at; (p = strstr(p, "{\"id\": ")) != NULL;) {
        int id = atoi(p + 7);
        p += 7;
        loaded_model lm;
        if (load_model(&lm, "enemy", id, 8))
            continue;
        pc_nm_table common, battle;
        memset(&common, 0, sizeof common), memset(&battle, 0, sizeof battle);
        for (int part = 3; part < 5 && lm.zud; part++) {
            const unsigned char* q = lm.zud + 8 + 8 * part;
            unsigned offset = (unsigned)(q[0] | q[1] << 8 | q[2] << 16 | (unsigned)q[3] << 24), length = (unsigned)(q[4] | q[5] << 8 | q[6] << 16 | (unsigned)q[7] << 24);
            if (length > 8 && offset + length <= lm.zud_size)
                pc_nm_table_from_block(lm.zud + offset, length, part == 3 ? &common : &battle);
        }
        int ids[256];
        int count = pc_nm_list_animations(&lm.model, common.bytes ? &common : NULL, battle.bytes ? &battle : NULL, ids, 256);
        for (int i = 0; i < count; i++) {
            pc_nm_table table;
            int index;
            if (pc_nm_find_animation(&lm.model, common.bytes ? &common : NULL, battle.bytes ? &battle : NULL, ids[i], &table, &index))
                continue;
            pc_nm_anim* a = pc_nm_anim_open(&lm.model, &table, index);
            if (!a)
                continue;
            pc_nm_event ev[400];
            int events = pc_nm_anim_events(a, ev, 400);
            char line[300] = "";
            for (int e = 0; e < events; e++)
                for (unsigned k = 0; k < sizeof ops / sizeof *ops; k++)
                    if (ev[e].op == ops[k])
                        snprintf(line + strlen(line), sizeof line - strlen(line) - 1, " %d@%d(%d,%d)", ev[e].op, ev[e].frame, ev[e].arg[0], ev[e].arg[1]);
            if (line[0])
                fprintf(stderr, "[rood-studio] events: enemy %d animation %d (%d frames):%s\n", id, ids[i], pc_nm_anim_frames(a), line);
            pc_nm_anim_close(a);
        }
        free_model(&lm);
    }
    free(text);
    return 0;
}

/* The handovers of the enemies' animations by what they start (`rood-studio --scan-handovers`): another animation of the same table and record (the game starts nothing), animation 0
 * as the number, a number the tables lack (the model's own animation 0 plays), or an ordinary one. */
static int scan_handovers(void)
{
    const char* path = getenv("ROOD_STUDIO_CATALOG");
    FILE* f = fopen(path && *path ? path : "pc/assets/studio/catalog.json", "rb");
    if (!f)
        return 1;
    char* text = malloc(1 << 20);
    size_t n = fread(text, 1, (1 << 20) - 1, f);
    fclose(f);
    text[n] = 0;
    char* at = strstr(text, "\"enemies\"");
    int same = 0, zero = 0, lacking = 0, plain = 0;
    for (char* p = at; at && (p = strstr(p, "{\"id\": ")) != NULL;) {
        int id = atoi(p + 7);
        p += 7;
        loaded_model lm;
        if (load_model(&lm, "enemy", id, 8))
            continue;
        pc_nm_table common, battle;
        memset(&common, 0, sizeof common), memset(&battle, 0, sizeof battle);
        for (int part = 3; part < 5 && lm.zud; part++) {
            const unsigned char* q = lm.zud + 8 + 8 * part;
            unsigned offset = (unsigned)(q[0] | q[1] << 8 | q[2] << 16 | (unsigned)q[3] << 24), length = (unsigned)(q[4] | q[5] << 8 | q[6] << 16 | (unsigned)q[7] << 24);
            if (length > 8 && offset + length <= lm.zud_size)
                pc_nm_table_from_block(lm.zud + offset, length, part == 3 ? &common : &battle);
        }
        pc_nm_world world;
        memset(&world, 0, sizeof world);
        world.common = common.bytes ? &common : NULL, world.battle = battle.bytes ? &battle : NULL, world.weapon_drawn = 1, world.action_done = 1, world.tickspeed = 2;
        int ids[256];
        int count = pc_nm_list_animations(&lm.model, world.common, world.battle, ids, 256);
        for (int i = 0; i < count; i++) {
            pc_nm_table table;
            int index;
            if (pc_nm_find_animation(&lm.model, world.common, world.battle, ids[i], &table, &index))
                continue;
            pc_nm_anim* a = pc_nm_anim_open(&lm.model, &table, index);
            if (!a)
                continue;
            pc_nm_event ev[400];
            int events = pc_nm_anim_events(a, ev, 400);
            for (int e = 0; e < events; e++) {
                int op = ev[e].op, number = -1;
                if (op == 2)
                    number = 1;
                else if (op == 19 || op == 20)
                    number = op == 19 ? 13 : 1;
                else if (op == 21 || op == 22)
                    number = ev[e].arg[0];
                else if (op == 23 || op == 24) {
                    number = op == 23 ? ids[i] - 1 : ids[i] + 1;
                    if (number >= 100)
                        number -= 100;
                }
                if (number < 0)
                    continue;
                pc_nm_table to;
                int to_index, mapped = number == 0 ? 0 : pc_nm_map_animation(&lm.model, &world, number, &to, &to_index);
                const char* kind = "plain";
                if (number == 0)
                    kind = "number 0", zero++;
                else if (mapped == -1)
                    kind = "falls back to animation 0", lacking++;
                else if (mapped == 0)
                    kind = "no animation", lacking++;
                else if (to.bytes == table.bytes && to_index == index)
                    kind = "same table and record", same++;
                else
                    plain++;
                if (strcmp(kind, "plain"))
                    fprintf(stderr, "[rood-studio] handover: enemy %d animation %d command %d at frame %d (%d,%d) starts %d: %s\n", id, ids[i], op, ev[e].frame, ev[e].arg[0], ev[e].arg[1], number, kind);
            }
            pc_nm_anim_close(a);
        }
        free_model(&lm);
    }
    fprintf(stderr, "[rood-studio] handovers: %d ordinary, %d to the same table and record, %d with number 0, %d to an animation the tables lack\n", plain, same, zero, lacking);
    free(text);
    return 0;
}

/* The handovers of the characters' sequence sets (`rood-studio --scan-handovers-characters`): for each character whose shape lists them, the common set with each weapon category's, the
 * weapon drawn and sheathed: what each handover starts, as scan_handovers sorts them. */
static int scan_character_handovers(void)
{
    const char* path = getenv("ROOD_STUDIO_CATALOG");
    FILE* f = fopen(path && *path ? path : "pc/assets/studio/catalog.json", "rb");
    if (!f)
        return 1;
    char* text = malloc(1 << 20);
    size_t n = fread(text, 1, (1 << 20) - 1, f);
    fclose(f);
    text[n] = 0;
    char* at = strstr(text, "\"characters\"");
    long tally[2][5] = { { 0 } }; /* [drawn][plain, same, lacking: falls back to 0, no animation, handover ops] */
    int with_sets = 0, characters = 0;
    for (char* p = at ? strchr(at, '[') + 1 : NULL; p && *p && *p != ']';) {
        int id = (int)strtol(p, &p, 10);
        while (*p == ',' || *p == ' ' || *p == '\n')
            p++;
        loaded_model lm;
        if (load_model(&lm, "character", id, 8))
            continue;
        characters++;
        unsigned char* common_data;
        unsigned common_size;
        if (!pc_studio_sequence_set(lm.model.overlays, 0, &common_data, &common_size)) {
            free_model(&lm);
            continue;
        }
        with_sets++;
        pc_nm_table common;
        memset(&common, 0, sizeof common);
        pc_nm_table_from_block(common_data, common_size, &common);
        for (int set = 1; set <= 10; set++) {
            unsigned char* battle_data;
            unsigned battle_size;
            pc_nm_table battle;
            memset(&battle, 0, sizeof battle);
            int have = pc_studio_sequence_set(lm.model.overlays, set, &battle_data, &battle_size);
            if (have)
                pc_nm_table_from_block(battle_data, battle_size, &battle);
            for (int drawn = 0; drawn < 2; drawn++) {
                pc_nm_world world;
                memset(&world, 0, sizeof world);
                world.common = &common, world.battle = have ? &battle : NULL, world.weapon_drawn = drawn, world.action_done = 1, world.tickspeed = 2;
                int ids[256];
                int count = pc_nm_list_animations(&lm.model, world.common, world.battle, ids, 256);
                for (int i = 0; i < count; i++) {
                    pc_nm_table table;
                    int index;
                    if (pc_nm_find_animation(&lm.model, world.common, world.battle, ids[i], &table, &index))
                        continue;
                    pc_nm_anim* a = pc_nm_anim_open(&lm.model, &table, index);
                    if (!a)
                        continue;
                    pc_nm_event ev[400];
                    int events = pc_nm_anim_events(a, ev, 400);
                    for (int e = 0; e < events; e++) {
                        int op = ev[e].op, number = -1;
                        if (op == 2)
                            number = 1;
                        else if (op == 19 || op == 20)
                            number = op == 19 ? 13 : 1;
                        else if (op == 21 || op == 22)
                            number = ev[e].arg[0];
                        else if (op == 23 || op == 24) {
                            number = op == 23 ? ids[i] - 1 : ids[i] + 1;
                            if (number >= 100)
                                number -= 100;
                        }
                        if (number < 0)
                            continue;
                        tally[drawn][4]++;
                        pc_nm_table to;
                        int to_index, mapped = number == 0 ? 0 : pc_nm_map_animation(&lm.model, &world, number, &to, &to_index);
                        const char* kind = "plain";
                        if (number == 0)
                            kind = "number 0", tally[drawn][3]++;
                        else if (mapped == -1)
                            kind = "falls back to animation 0", tally[drawn][2]++;
                        else if (mapped == 0)
                            kind = "no animation", tally[drawn][3]++;
                        else if (to.bytes == table.bytes && to_index == index)
                            kind = "same table and record", tally[drawn][1]++;
                        else
                            tally[drawn][0]++;
                        if ((strcmp(kind, "plain") && getenv("ROOD_SCAN_VERBOSE")) || (getenv("ROOD_SCAN_ALL") && atoi(getenv("ROOD_SCAN_ALL")) == id))
                            fprintf(stderr, "[rood-studio] handover: character %d set %d %s: animation %d command %d at frame %d starts %d: %s\n", id, set, drawn ? "drawn" : "sheathed", ids[i], op,
                                ev[e].frame, number, kind);
                    }
                    pc_nm_anim_close(a);
                }
            }
        }
        free_model(&lm);
    }
    for (int drawn = 0; drawn < 2; drawn++)
        fprintf(stderr, "[rood-studio] character handovers, weapon %s: %ld handover commands: %ld ordinary, %ld to the same table and record, %ld to a number the tables lack (animation 0 plays), %ld to none or number 0\n",
            drawn ? "drawn" : "sheathed", tally[drawn][4], tally[drawn][0], tally[drawn][1], tally[drawn][2], tally[drawn][3]);
    fprintf(stderr, "[rood-studio] character handovers: %d of %d characters list sequence sets\n", with_sets, characters);
    free(text);
    return 0;
}

/* The player's cost: `--bench-play ENEMY ANIMATION`: the time one frame of play takes (pc_nm_anim_play called every frame with the update count one more each time, as the app
 * does) after 1 and after 10 minutes of play at the game's 30 frames a second, the animation's handovers on. */
static int bench_play(int enemy, int animation)
{
    loaded_model lm;
    if (load_model(&lm, "enemy", enemy, 8))
        return 1;
    pc_nm_table common, battle;
    memset(&common, 0, sizeof common), memset(&battle, 0, sizeof battle);
    for (int part = 3; part < 5 && lm.zud; part++) {
        const unsigned char* q = lm.zud + 8 + 8 * part;
        unsigned offset = (unsigned)(q[0] | q[1] << 8 | q[2] << 16 | (unsigned)q[3] << 24), length = (unsigned)(q[4] | q[5] << 8 | q[6] << 16 | (unsigned)q[7] << 24);
        if (length > 8 && offset + length <= lm.zud_size)
            pc_nm_table_from_block(lm.zud + offset, length, part == 3 ? &common : &battle);
    }
    pc_nm_table table;
    int index;
    if (pc_nm_find_animation(&lm.model, common.bytes ? &common : NULL, battle.bytes ? &battle : NULL, animation, &table, &index))
        return 1;
    pc_nm_anim* a = pc_nm_anim_open(&lm.model, &table, index);
    pc_nm_world world;
    memset(&world, 0, sizeof world);
    world.common = common.bytes ? &common : NULL, world.battle = battle.bytes ? &battle : NULL, world.animation = animation, world.weapon_drawn = 1, world.action_done = 1, world.tickspeed = 2;
    pc_nm_anim_world(a, &world);
    for (int minutes = 1; minutes <= 10; minutes += 9) {
        int from = minutes * 60 * 30;
        struct timespec t0, t1;
        pc_nm_pose pose;
        pc_nm_anim_play(a, from - 1, &pose, NULL, NULL); /* (the app got here a frame at a time: what the frame after costs is the measure) */
        clock_gettime(CLOCK_MONOTONIC, &t0);
        for (int i = 0; i < 100; i++)
            pc_nm_anim_play(a, from + i, &pose, NULL, NULL);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        fprintf(stderr, "[rood-studio] bench: %d minutes of play (frame %d): %.1f microseconds a frame\n", minutes, from, ((t1.tv_sec - t0.tv_sec) * 1e6 + (t1.tv_nsec - t0.tv_nsec) / 1e3) / 100);
    }
    pc_nm_anim_close(a);
    return 0;
}

/* The smooth pose against the game's steps (`rood-studio --check-smooth ENEMY ANIMATION`, run by rood_studio_smoke.py): at whole steps the mix is exactly the player's pose, halfway each
 * bone's turn lies between its neighbours' (the angles to each add up to the angle between them, each half of it) and bone lengths do not shrink, over the animation and its wrap. */
static float turn_angle(const float a[3][3], const float b[3][3])
{
    float tr = 0; /* trace of a^T b */
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++)
            tr += a[i][k] * b[i][k];
    float c = (tr - 1) / 2;
    return acosf(c > 1 ? 1 : c < -1 ? -1 : c);
}

static int check_smooth(int enemy, int animation)
{
    loaded_model lm;
    if (load_model(&lm, "enemy", enemy, 8))
        return 1;
    pc_nm_table common, battle;
    memset(&common, 0, sizeof common), memset(&battle, 0, sizeof battle);
    for (int part = 3; part < 5 && lm.zud; part++) {
        const unsigned char* q = lm.zud + 8 + 8 * part;
        unsigned offset = (unsigned)(q[0] | q[1] << 8 | q[2] << 16 | (unsigned)q[3] << 24), length = (unsigned)(q[4] | q[5] << 8 | q[6] << 16 | (unsigned)q[7] << 24);
        if (length > 8 && offset + length <= lm.zud_size)
            pc_nm_table_from_block(lm.zud + offset, length, part == 3 ? &common : &battle);
    }
    pc_nm_table table;
    int index;
    if (pc_nm_find_animation(&lm.model, common.bytes ? &common : NULL, battle.bytes ? &battle : NULL, animation, &table, &index))
        return 1;
    pc_nm_anim* a = pc_nm_anim_open(&lm.model, &table, index);
    if (!a)
        return 1;
    int frames = pc_nm_anim_frames(a), bones = lm.model.bones;
    const float ts[3] = { 0.25f, 0.5f, 0.75f };
    int bad_whole = 0, bad_between = 0, bad_half = 0, bad_length = 0, pairs = 0, moved = 0;
    float worst_length = 1, worst_half = 0;
    static pc_nm_pose steps[2];
    for (int n = 1; n <= frames && n <= 400; n++) {
        int next = n < frames ? n + 1 : 1; /* the loop's wrap */
        pc_nm_pose_zero(&lm.model, &steps[0]), pc_nm_pose_zero(&lm.model, &steps[1]);
        pc_nm_anim_play(a, n, &steps[0], NULL, NULL);
        pc_nm_anim_play(a, next, &steps[1], NULL, NULL); /* (a wrap plays the start again) */
        pc_nm_pose* pa = &steps[0];
        pc_nm_pose* pb = &steps[1];
        pc_nm_pose mixed;
        render_transform ta[RENDER_MAX_BONES], tb[RENDER_MAX_BONES], tm[RENDER_MAX_BONES], tx[RENDER_MAX_BONES];
        pc_nm_pose_mix(&lm.model, pa, pb, 0, &mixed);
        if (pc_nm_pose_transforms(&lm.model, pa, ta) < 0 || pc_nm_pose_transforms(&lm.model, &mixed, tx) < 0 || memcmp(ta, tx, sizeof(render_transform) * bones))
            bad_whole++;
        pc_nm_pose_mix(&lm.model, pa, pb, 1, &mixed);
        if (pc_nm_pose_transforms(&lm.model, pb, tb) < 0 || pc_nm_pose_transforms(&lm.model, &mixed, tx) < 0 || memcmp(tb, tx, sizeof(render_transform) * bones))
            bad_whole++;
        for (int ti = 0; ti < 3; ti++) {
            pc_nm_pose_mix(&lm.model, pa, pb, ts[ti], &mixed);
            if (pc_nm_pose_transforms(&lm.model, &mixed, tm) < 0)
                continue;
            pairs++;
            for (int i = 0; i < bones; i++) {
                float ra[3][3], rb[3][3];
                pc_nm_euler(i ? pa->rot[i][0] : pa->rot[0][0] + pa->rotation_x, i ? pa->rot[i][1] : pa->rot[0][1] + pa->facing, i ? pa->rot[i][2] : pa->rot[0][2] + pa->rotation_z, ra);
                pc_nm_euler(i ? pb->rot[i][0] : pb->rot[0][0] + pb->rotation_x, i ? pb->rot[i][1] : pb->rot[0][1] + pb->facing, i ? pb->rot[i][2] : pb->rot[0][2] + pb->rotation_z, rb);
                if (pa->locked[i] || pb->locked[i])
                    continue;
                float whole = turn_angle(ra, rb), first = turn_angle(ra, mixed.mix_turn[i]), second = turn_angle(mixed.mix_turn[i], rb);
                if (whole > 0.002f) {
                    moved++;
                    if (fabsf(first + second - whole) > 0.002f + 0.003f * whole) /* on the shortest path between them */
                        bad_between++;
                    if (fabsf(first - ts[ti] * whole) > 0.002f + 0.003f * whole) /* at the fraction of the way */
                        bad_half++;
                    float off = fabsf(first - ts[ti] * whole);
                    if (off > worst_half)
                        worst_half = off;
                }
                if (i > 0) {
                    int p = lm.model.bone[i].parent;
                    float d[3];
                    float la = 0, lb = 0, lmid = 0;
                    for (int k = 0; k < 3; k++)
                        d[k] = ta[i].translation[k] - ta[p].translation[k], la += d[k] * d[k];
                    for (int k = 0; k < 3; k++)
                        d[k] = tb[i].translation[k] - tb[p].translation[k], lb += d[k] * d[k];
                    for (int k = 0; k < 3; k++)
                        d[k] = tm[i].translation[k] - tm[p].translation[k], lmid += d[k] * d[k];
                    la = sqrtf(la), lb = sqrtf(lb), lmid = sqrtf(lmid);
                    float lo = fminf(la, lb), hi = fmaxf(la, lb);
                    if (lo > 1e-3f) {
                        if (lmid / lo < worst_length)
                            worst_length = lmid / lo;
                        if (lmid < lo * 0.995f || lmid > hi * 1.005f)
                            bad_length++, bad_length == 1 ? fprintf(stderr, "[rood-studio] smooth: first long/short bone %d step %d t %.2f: %.4f %.4f mid %.4f locked %d %d\n", i, n, ts[ti], la, lb, lmid, pa->locked[i], pb->locked[i]) : 0;
                    }
                }
            }
        }
    }
    fprintf(stderr, "[rood-studio] smooth: enemy %d animation %d (%d frames, %d mixes, %d bone turns moving): whole steps off %d, off the shortest path %d, off the fraction %d (worst %.4f rad), "
                    "bone lengths shrunk %d (worst %.4f of the shorter step)\n",
            enemy, animation, frames, pairs, moved, bad_whole, bad_between, bad_half, worst_half, bad_length, worst_length);
    pc_nm_anim_close(a);
    free_model(&lm);
    return bad_whole || bad_between || bad_half || bad_length ? 1 : 0;
}

/* Every model the catalog names decodes (and every one's polygons are valid): the sweep rood_studio_smoke.py runs. */
static int check_catalog(void)
{
    const char* path = getenv("ROOD_STUDIO_CATALOG");
    FILE* f = fopen(path && *path ? path : "pc/assets/studio/catalog.json", "rb");
    if (!f)
        return 1;
    char* text = malloc(1 << 20);
    size_t n = fread(text, 1, (1 << 20) - 1, f);
    fclose(f);
    text[n] = 0;
    int failures = 0, characters = 0, weapons = 0, enemies = 0;
    for (int pass = 0; pass < 3; pass++) {
        const char* name = pass == 0 ? "\"characters\"" : pass == 1 ? "\"weapons\"" : "\"enemies\"";
        char* at = strstr(text, name);
        if (!at)
            continue;
        at = strchr(at, '[') + 1;
        char* end = pass == 2 ? strchr(at, ']') : strchr(at, ']');
        if (pass == 2) { /* the enemies are objects: find the array's real end */
            int depth = 1;
            for (end = at; *end && depth; end++)
                depth += *end == '[' ? 1 : *end == ']' ? -1 : 0;
            --end;
        }
        for (char* p = at; p < end;) {
            int id = -1;
            char file[16] = "";
            if (pass == 2) {
                char* q = strstr(p, "{\"id\": ");
                if (!q || q >= end)
                    break;
                sscanf(q, "{\"id\": %d, \"file\": \"%15[^\"]", &id, file);
                p = q + 8;
            } else {
                while (p < end && (*p < '0' || *p > '9'))
                    p++;
                if (p >= end)
                    break;
                id = (int)strtol(p, &p, 10);
            }
            loaded_model lm;
            int r = load_model(&lm, pass == 0 ? "character" : pass == 1 ? "weapon" : "enemy", id, 8);
            if (r)
                fprintf(stderr, "[rood-studio] catalog: %s %d does not load\n", pass == 0 ? "character" : pass == 1 ? "weapon" : "enemy", id), failures++;
            else {
                pc_nm_free(&lm.model);
                render_mesh_destroy(lm.mesh);
                pass == 0 ? characters++ : pass == 1 ? weapons++ : enemies++;
            }
        }
    }
    free(text);
    fprintf(stderr, "[rood-studio] catalog: %d characters, %d weapons, %d enemies decode; %d failures\n", characters, weapons, enemies, failures);
    return failures != 0;
}

/* A weapon placed from the decoded model's pose (the same pc_nm_weapon_pose the game reads from its weapon record) on the holder's hand matrix. */
static int weapon_chain(const pc_nm_model* weapon, const render_transform* hand, render_transform* out)
{
    pc_nm_weapon_pose pose;
    if (pc_nm_weapon_pose_of(weapon, &pose) < 0)
        return -1;
    return pc_nm_weapon_transforms(&pose, hand, out);
}

/* The weapon pose state the game wrote beside a weapon's dump (<path>.pose.weapon); 0 when it is not there. */
static int read_weapon_pose_state(const char* reference, pc_nm_weapon_pose* pose)
{
    char path[1100];
    snprintf(path, sizeof path, "%s.pose.weapon", reference);
    FILE* f = fopen(path, "rb");
    if (!f)
        return 0;
    int magic = 0;
    int ok = fread(&magic, sizeof magic, 1, f) == 1 && magic == 0x534f5057 && fread(pose, sizeof *pose, 1, f) == 1;
    fclose(f);
    return ok;
}

/* The weapon the game drew in the hand, as matched: kept for the picture (its model, and the game's own dump of it: the bones and the page words it drew with). */
typedef struct {
    loaded_model weapon;
    reference_t ref;
    int have;
} equipment_t;

/* A held weapon (the second mesh the game's studio dumped, <reference>.1): an enemy's out of its ZUD, or a character's (`hold`, the file the studio was asked to put in its
 * hand): its polygons, page and CLUT words, key, the pose its placement reads (exactly the game's), and its bones from the holder's hand bone in the game's palette. */
static int compare_equipment(const loaded_model* body, const char* kind, const char* reference_path, const unsigned char* hold, unsigned hold_size, int hold_material, equipment_t* keep)
{
    int from_zud = !strcmp(kind, "enemy") && body->zud;
    if (!from_zud && !hold)
        return 0;
    char second[512];
    snprintf(second, sizeof second, "%s", reference_path);
    size_t n = strlen(second);
    if (n < 2 || second[n - 1] != '0')
        return 0;
    second[n - 1] = '1';
    reference_t ref;
    memset(&ref, 0, sizeof ref);
    if (read_reference(second, &ref))
        return 0;
    const unsigned char* z = body->zud;
    const unsigned char* file = hold;
    unsigned offset = 0, length = hold_size;
    int material = hold_material;
    if (from_zud) {
        offset = (unsigned)(z[16] | z[17] << 8 | z[18] << 16 | (unsigned)z[19] << 24), length = (unsigned)(z[20] | z[21] << 8 | z[22] << 16 | (unsigned)z[23] << 24);
        file = z + offset, material = z[3];
        if (!z[1] || !length || offset + length > body->zud_size) {
            fprintf(stderr, "[rood-studio] equipment: the game drew a weapon the ZUD does not hold\n");
            return 1;
        }
    }
    /* the game's slot for it: the page column says which pair of slots, the first polygon's u which of the two */
    int status = 1;
    for (int slot = 0; slot < 20 && status; slot++) {
        if (slot / 2 != (int)(ref.tpage & 15))
            continue;
        loaded_model w;
        if (load_wep_part(&w, file, length, slot, 0xF0, material))
            continue;
        render_polygon* mine = NULL;
        int count = pc_nm_polygons(&w.model, w.u_add, w.v_add, &mine);
        int same = count == ref.polygons && count > 0 && mine[0].uv[0][0] == ref.polygon[0].uv[0][0];
        free(mine);
        if (same) {
            fprintf(stderr, "[rood-studio] weapon in slot %d: ", slot);
            status = compare_reference(&w, &ref, 0, 0);
            /* the pose the placement reads: the game's, from its weapon record by its names, against the decoded model's, exactly */
            pc_nm_weapon_pose game_pose, mine_pose;
            if (read_weapon_pose_state(second, &game_pose)) {
                int ok = pc_nm_weapon_pose_of(&w.model, &mine_pose) >= 0 && game_pose.bones == mine_pose.bones && game_pose.scale == mine_pose.scale;
                for (int i = 0; ok && i < mine_pose.bones; i++)
                    ok = game_pose.parent[i] == mine_pose.parent[i] && game_pose.parent_length[i] == mine_pose.parent_length[i] && !memcmp(game_pose.turns[i], mine_pose.turns[i], sizeof game_pose.turns[i]);
                fprintf(stderr, "[rood-studio] the weapon's pose (scale, parents, lengths, turns of %d bones) against the game's record: %s\n", game_pose.bones, ok ? "equal" : "DIFFER");
                status |= !ok;
            }
            /* the hand's matrix is the game's own (its bone 0), the others come from it: the chain, not the pose, is what is compared (the hand bone is not
             * one of the body mesh's, so the body's dump has no matrix for it) */
            render_transform chain[RENDER_MAX_BONES];
            if (pc_nm_find_bone(&body->model, 0xF0) >= 0 && weapon_chain(&w.model, &ref.palette[0], chain) >= 0) {
                float worst = 0;
                for (int i = 0; i < ref.bones && i < w.model.bones; i++)
                    for (int a = 0; a < 3; a++) {
                        worst = fmaxf(worst, fabsf(chain[i].translation[a] - ref.palette[i].translation[a]));
                        for (int c = 0; c < 3; c++)
                            worst = fmaxf(worst, 100 * fabsf(chain[i].rotation[a][c] - ref.palette[i].rotation[a][c]));
                    }
                fprintf(stderr, "[rood-studio] the weapon's bones from its hand matrix: largest difference %.3f (rotation x 100, place in units) over %d bones\n", worst, ref.bones);
                status |= worst > 2.0f;
            } else
                status = 1;
        }
        if (same && !status && keep) { /* kept for the picture */
            keep->weapon = w, keep->ref = ref, keep->have = 1;
            ref.polygon = NULL;
            break;
        }
        free_model(&w);
    }
    if (status)
        fprintf(stderr, "[rood-studio] equipment: the weapon does not match the game's\n");
    return status;
}

static int run_fixed(int argc, char** argv)
{
    const char* kind = "character";
    int id = 3, frames = 0, slot = 8, check = 0, scan = 0, bench_enemy = -1, smooth_enemy = -1, bench_animation = 0, animation = 0, exact_pose = 0, events = 0, handover = 0, no_equipment = 0, hold = -1, hold_material = 0;
    const char* slots_hex = NULL;
    float tolerance = 4;
    const char *dump = NULL, *reference_path = NULL, *look = "neutral";
    unsigned long long expect_key = 0;
    int have_key = 0;
    view_t view = { 20, 12, 0, 40, { 0, 0, 0 } };
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--character") && i + 1 < argc)
            kind = "character", id = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--enemy") && i + 1 < argc)
            kind = "enemy", id = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--weapon") && i + 1 < argc)
            kind = "weapon", id = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc)
            frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--dump") && i + 1 < argc)
            dump = argv[++i];
        else if (!strcmp(argv[i], "--slot") && i + 1 < argc)
            slot = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--yaw") && i + 1 < argc)
            view.yaw = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--elevation") && i + 1 < argc)
            view.elevation = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--look") && i + 1 < argc)
            look = argv[++i];
        else if (!strcmp(argv[i], "--reference") && i + 1 < argc)
            reference_path = argv[++i];
        else if (!strcmp(argv[i], "--tolerance") && i + 1 < argc)
            tolerance = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--animation") && i + 1 < argc)
            animation = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--expect-key") && i + 1 < argc)
            expect_key = strtoull(argv[++i], NULL, 16), have_key = 1;
        else if (!strcmp(argv[i], "--check-catalog"))
            check = 1;
        else if (!strcmp(argv[i], "--scan-events"))
            scan = 1;
        else if (!strcmp(argv[i], "--scan-handovers"))
            scan = 2;
        else if (!strcmp(argv[i], "--scan-handovers-characters"))
            scan = 3;
        else if (!strcmp(argv[i], "--bench-play") && i + 2 < argc)
            bench_enemy = atoi(argv[i + 1]), bench_animation = atoi(argv[i + 2]), i += 2;
        else if (!strcmp(argv[i], "--check-smooth") && i + 2 < argc)
            smooth_enemy = atoi(argv[i + 1]), bench_animation = atoi(argv[i + 2]), i += 2;
        else if (!strcmp(argv[i], "--exact-pose"))
            exact_pose = 1;
        else if (!strcmp(argv[i], "--events"))
            events = 1;
        else if (!strcmp(argv[i], "--handover"))
            events = 1, handover = 1;
        else if (!strcmp(argv[i], "--no-equipment"))
            no_equipment = 1;
        else if (!strcmp(argv[i], "--sets"))
            pose_sets = 1;
        else if (!strcmp(argv[i], "--sheathed"))
            pose_drawn = 0;
        else if (!strcmp(argv[i], "--event-playback"))
            pose_playback = 1;
        else if (!strcmp(argv[i], "--stance-a5"))
            pose_stance |= 1;
        else if (!strcmp(argv[i], "--stance-a0-3"))
            pose_stance |= 2;
        else if (!strcmp(argv[i], "--stance-a6"))
            pose_stance |= 4;
        else if (!strcmp(argv[i], "--radius") && i + 1 < argc)
            pose_radius = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--tickspeed") && i + 1 < argc)
            pose_tickspeed = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--steps") && i + 1 < argc)
            pose_steps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--steps-window") && i + 1 < argc)
            pose_window = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--hold") && i + 1 < argc)
            hold = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--hold-material") && i + 1 < argc)
            hold_material = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--check-slots") && i + 1 < argc)
            slots_hex = argv[++i];
    }
    pose_hold = hold;
    if (slots_hex)
        return check_slots(slots_hex);
    screen_init();
    if (check)
        return check_catalog();
    if (scan)
        return scan == 3 ? scan_character_handovers() : scan == 2 ? scan_handovers() : scan_events();
    if (smooth_enemy >= 0)
        return check_smooth(smooth_enemy, bench_animation);
    if (bench_enemy >= 0)
        return bench_play(bench_enemy, bench_animation);
    loaded_model lm;
    if (load_model(&lm, kind, id, slot)) {
        fprintf(stderr, "[rood-studio] cannot load %s %d\n", kind, id);
        return 1;
    }
    fprintf(stderr, "[rood-studio] %s %d: %d bones, %d vertices, %d polygons, key %010llx\n", kind, id, lm.model.bones, lm.model.vertices,
        lm.model.counts[0] + lm.model.counts[1] + lm.model.counts[2], (unsigned long long)lm.key);
    reference_t ref;
    memset(&ref, 0, sizeof ref);
    int have_ref = reference_path && read_reference(reference_path, &ref) == 0;
    if (have_ref)
        read_pose_state(reference_path, &ref.state);
    if (reference_path && !have_ref) {
        fprintf(stderr, "[rood-studio] cannot read the reference %s\n", reference_path);
        return 1;
    }
    int status = 0;
    equipment_t held;
    memset(&held, 0, sizeof held);
    if (have_ref && strcmp(kind, "weapon")) {
        /* the game puts a model in the first free texture slot of its kind: the slot the reference stands in, from its page and how far its texture
         * coordinates were moved down the page */
        render_polygon* raw = NULL;
        if (pc_nm_polygons(&lm.model, 0, 0, &raw) > 0) {
            int dv = (ref.polygon[0].uv[0][1] - raw[0].uv[0][1]) & 255;
            for (int candidate = 0; candidate < 24; candidate++) {
                pc_nm_texture_slot place;
                pc_nm_actor_texture_slot(candidate, &place);
                if (place.v_add == dv && place.page_x >> 6 == (int)(ref.tpage & 15) && candidate != slot) {
                    pc_nm_free(&lm.model);
                    render_mesh_destroy(lm.mesh);
                    slot = candidate;
                    if (load_model(&lm, kind, id, slot)) {
                        free(raw);
                        return 1;
                    }
                    break;
                }
            }
        }
        free(raw);
    }
    if (have_ref) {
        status |= compare_reference(&lm, &ref, expect_key, have_key);
        unsigned char* hold_file = NULL;
        unsigned hold_size = 0;
        if (hold >= 0 && strcmp(kind, "character") == 0) { /* a character holding a weapon: its file from the disc */
            char path[32];
            snprintf(path, sizeof path, "OBJ/%02X.WEP", hold);
            if (!disc(path, &hold_file, &hold_size))
                return 1;
        }
        if (!no_equipment) /* (--no-equipment: the game's second mesh is not the weapon: a play on can draw another actor) */
            status |= compare_equipment(&lm, kind, reference_path, hold_file, hold_size, hold_material, &held);
        if (lm.model.bone && !lm.model.wep)
            status |= compare_pose(&lm, &ref, animation, tolerance, exact_pose, events, handover);
        if (!dump)
            return status;
    }
    pc_nm_pose pose;
    pc_nm_pose_rest(&lm.model, &pose);
    render_transform palette[RENDER_MAX_BONES];
    if (have_ref) /* the game's own pose, to draw what it drew */
        memcpy(palette, ref.palette, sizeof palette);
    else if (lm.model.wep) /* a weapon: no skeleton of its own (its holder's hand carries it) */
        for (int i = 0; i < RENDER_MAX_BONES; i++) {
            memset(&palette[i], 0, sizeof palette[i]);
            palette[i].rotation[0][0] = palette[i].rotation[1][1] = palette[i].rotation[2][2] = 1;
        }
    else if (pc_nm_pose_transforms(&lm.model, &pose, palette) < 0)
        return 1;
    /* frame the model: the box of its vertices through the pose */
    float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
    for (int v = 0; v < lm.model.vertices; v++) {
        const render_transform* t = &palette[lm.model.bone_of[v]];
        for (int a = 0; a < 3; a++) {
            float w = t->translation[a] + t->rotation[a][0] * lm.model.vertex[v][0] + t->rotation[a][1] * lm.model.vertex[v][1]
                + t->rotation[a][2] * lm.model.vertex[v][2];
            lo[a] = w < lo[a] ? w : lo[a], hi[a] = w > hi[a] ? w : hi[a];
        }
    }
    float radius = 0;
    for (int a = 0; a < 3; a++) {
        view.target[a] = (lo[a] + hi[a]) * 0.5f;
        float h = (hi[a] - lo[a]) * 0.5f;
        radius += h * h;
    }
    radius = sqrtf(radius);
    view.distance = fmaxf(radius * 1.25f / sinf(view.fov * 0.5f * 3.14159265f / 180), 40);
    /* the stage (the in-game studio's: the lathe grows with the camera's reach), the room the renderer's scene capture takes it for */
    pc_stage_cfg stage;
    int actor_light;
    pc_studio_app_look(look); /* (the plane's rim takes the look's horizon colour) */
    pc_studio_app_stage(&stage, &actor_light);
    if (stage.shape == PC_STAGE_CYCLORAMA) {
        float reach = view.distance * 1.15f, scale = reach / (stage.radius + stage.fillet);
        scale = scale < 1 ? 1 : scale > 12 ? 12 : scale;
        stage.radius *= scale, stage.fillet *= scale, stage.height *= scale;
    }
    unsigned need = 0, stage_length;
    char why[160], info[96];
    pc_stage_build(&stage, 0, 0, 0, NULL, 0, &need, why, sizeof why, info, sizeof info);
    unsigned char* stage_block = calloc(need, 1);
    stage_length = pc_stage_build(&stage, 0, 0, 0, stage_block, need, &need, why, sizeof why, info, sizeof info);
    render_polygon* stage_polygons = NULL;
    int stage_count = stage_length ? pc_stage_polygons(stage_block, stage_length, (void**)&stage_polygons) : -1;
    if (stage_count <= 0) {
        fprintf(stderr, "[rood-studio] no stage: %s\n", why);
        return 1;
    }
    render_mesh stage_mesh = render_mesh_create(stage_polygons, stage_count);
    free(stage_polygons);
    pc_studio_app_room(stage_block, stage_length);
    pc_studio_app_look(look);
    fprintf(stderr, "[rood-studio] %s\n", info);
    int buffer = 0;
    for (int frame = 0; frames <= 0 || frame < frames + 40; frame++) {
        buffer ^= 1;
        pc_frame_begin();
        int sky_rgb = 0;
        if (pc_studio_app_sky(&sky_rgb)) { /* the plane's background, as the app and the game's studio draw it */
            pc_frame_tile(3, 0, 0, 320, 224, sky_rgb & 0xffffff, PC_ITEM_INHERIT, 0);
            background = ((sky_rgb & 0xff) + (sky_rgb >> 8 & 0xff) + (sky_rgb >> 16 & 0xff)) / 3;
        }
        render_camera cam;
        if (have_ref)
            cam = ref.camera;
        else
            make_camera(&view, &cam);
        { /* the camera the scene capture, the path tracer and the presenter reconstruct the picture with: the GTE's view matrix (libgte MATRIX) */
            struct {
                short m[3][3];
                short pad;
                int t[3];
            } view_matrix;
            for (int a = 0; a < 3; a++) {
                for (int b = 0; b < 3; b++)
                    view_matrix.m[a][b] = (short)lroundf(cam.rotation[a][b] * 4096.0f);
                view_matrix.t[a] = (int)lroundf(cam.translation[a]);
            }
            view_matrix.pad = 0;
            pc_scene_camera(&view_matrix);
        }
        pc_scene_room(stage_block);
        pc_studio_app_look(look); /* (every frame, as the game's studio does with every render: a settings reload gives the room's own values back) */
        {
            render_rules room_rules;
            memset(&room_rules, 0, sizeof room_rules);
            room_rules.near_bucket = 0, room_rules.far_bucket = 1 << 20, room_rules.lod_bucket = 1 << 20;
            uint32_t room = render_list_begin(RENDER_LIST_STUDIO_STAGE, &cam, &room_rules);
            if (room) {
                render_instance ri;
                memset(&ri, 0, sizeof ri);
                ri.mesh = stage_mesh;
                for (int k = 0; k < 3; k++)
                    ri.rotation[k][k] = 1;
                render_list_add(room, &ri);
                pc_item* it = pc_frame_add(PC_ITEM_NATIVE, 1);
                if (it)
                    it->mode = PC_ITEM_INHERIT, it->native_list = room & 0xffffff;
            }
        }
        render_rules rules;
        memset(&rules, 0, sizeof rules);
        rules.far_bucket = 1 << 20, rules.lod_bucket = 0x7fffffff, rules.objects = 1, rules.zsf3 = 0x155;
        uint32_t list = render_list_begin(RENDER_LIST_STUDIO_MODEL, &cam, &rules);
        if (list) {
            render_instance in;
            memset(&in, 0, sizeof in);
            in.mesh = lm.mesh;
            in.palette = palette;
            in.bones = lm.bones;
            /* flat models take the model's colour (the room's light at it); coloured ones their vertices' (actor_native.c submit) */
            in.override = RENDER_OVERRIDE_TEXTURE | (lm.model.kind == PC_NM_FLAT ? RENDER_OVERRIDE_COLOR : 0);
            if (have_ref)
                in.override = ref.override_flags;
            unsigned colour = have_ref ? ref.colour : 0x808080;
            in.color[0] = colour & 0xff, in.color[1] = colour >> 8 & 0xff, in.color[2] = colour >> 16 & 0xff;
            in.tpage = (uint16_t)lm.tpage, in.clut = (uint16_t)lm.clut;
            render_list_add(list, &in);
            if (hats_shown())
                pc_santa_hat_add(list, &lm.model, palette, colour);
            if (held.have) { /* the held weapon, on the game's own bones for it and with the page words it drew with */
                render_instance wi;
                memset(&wi, 0, sizeof wi);
                wi.mesh = held.weapon.mesh;
                wi.palette = held.ref.palette;
                wi.bones = held.weapon.bones;
                wi.override = held.ref.override_flags;
                wi.color[0] = held.ref.colour & 0xff, wi.color[1] = held.ref.colour >> 8 & 0xff, wi.color[2] = held.ref.colour >> 16 & 0xff;
                wi.tpage = (uint16_t)held.weapon.tpage, wi.clut = (uint16_t)held.weapon.clut;
                render_list_add(list, &wi);
            }
            pc_item* it = pc_frame_add(PC_ITEM_NATIVE, 0);
            if (it)
                it->mode = PC_ITEM_INHERIT, it->native_list = list & 0xffffff;
        }
        put_frame(buffer);
        pc_frame_draw();
        pc_vblank_wait();
        if (dump && frame == frames && pc_present_dump_request)
            pc_present_dump_request(dump, 0, 0);
    }
    return status;
}

/* ---- the app: the studio's own state (studio.cpp) drives what is drawn, every frame ---- */

typedef struct {
    loaded_model body, weapon, shield, rig;
    int has_weapon, has_shield, has_rig;
    render_transform body_palette[RENDER_MAX_BONES], weapon_palette[RENDER_MAX_BONES], shield_palette[RENDER_MAX_BONES];
    pc_nm_pose pose;
    int kind_weapon; /* a weapon alone: its holder (the rig) is not drawn */
    pc_nm_table common, battle; /* an enemy's sequence tables (parts of its ZUD) */
    pc_nm_anim* anim;
    int anim_id, ids[256], id_count;
    /* the smooth pose (data animation.smooth): the player's poses at two steps, so a time between them is a mix; the pose last shown, for a change of animation to fade from */
    pc_nm_pose step_a, step_b, last_shown, fade_from;
    int step_na, step_nb, steps_have, last_have, fade_on;
    double fade_start; /* the clock's seconds when the fade began (the animation's own time stands still when it is paused) */
    unsigned char step_key[sizeof(pc_nm_world) + 16];
} shown_t;

static double clock_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void unload(shown_t* sh)
{
    if (sh->anim)
        pc_nm_anim_close(sh->anim);
    if (sh->body.mesh || sh->body.model.vertices)
        free_model(&sh->body);
    free_model(&sh->weapon);
    free_model(&sh->shield);
    free_model(&sh->rig);
    memset(sh, 0, sizeof *sh);
}

/* The model the studio asks for: its parts (an enemy's weapon and shield out of its ZUD, a weapon's rig) and the texture slots they stand in. */
static int load_shown(shown_t* sh, const pc_studio_app_view* v)
{
    memset(sh, 0, sizeof *sh);
    if (!v->has_item)
        return 0;
    if (!strcmp(v->kind, "weapon")) {
        sh->kind_weapon = 1;
        standalone_weapon_material = v->weapon_material;
        if (load_model(&sh->weapon, "weapon", v->id, 8))
            return -1;
        sh->has_weapon = 1;
        char path[32];
        snprintf(path, sizeof path, "OBJ/%02X.SHP", v->rig);
        unsigned char* file;
        unsigned size;
        char err[160];
        if (!disc(path, &file, &size))
            return -1;
        memset(&sh->rig, 0, sizeof sh->rig);
        int r = pc_nm_shp_decode(file, size, &sh->rig.model, err, sizeof err);
        free(file);
        if (r)
            return -1;
        sh->has_rig = 1;
        pc_nm_pose_rest(&sh->rig.model, &sh->pose);
        return 0;
    }
    if (load_model(&sh->body, v->kind, v->id, 8))
        return -1;
    pc_nm_pose_rest(&sh->body.model, &sh->pose);
    if (sh->body.zud) { /* the ZUD's sequence parts: the common table (animations 1..99) and the battle table (100..) */
        const unsigned char* z = sh->body.zud;
        for (int part = 3; part < 5; part++) {
            const unsigned char* at = z + 8 + 8 * part;
            unsigned offset = (unsigned)(at[0] | at[1] << 8 | at[2] << 16 | (unsigned)at[3] << 24), length = (unsigned)(at[4] | at[5] << 8 | at[6] << 16 | (unsigned)at[7] << 24);
            if (length > 8 && offset + length <= sh->body.zud_size)
                pc_nm_table_from_block(z + offset, length, part == 3 ? &sh->common : &sh->battle);
        }
    }
    if (!strcmp(v->kind, "character") && v->seq_common) { /* the character's sequence sets (the studio's data model.sequences) */
        pc_nm_table_from_block(v->seq_common, v->seq_common_size, &sh->common);
        if (v->seq_battle)
            pc_nm_table_from_block(v->seq_battle, v->seq_battle_size, &sh->battle);
    }
    if (!strcmp(v->kind, "character") && v->hold >= 0) { /* a weapon in the hand bone that carries 0xF0 (the studio's data model.hold) */
        char path[32];
        snprintf(path, sizeof path, "OBJ/%02X.WEP", v->hold);
        unsigned char* file;
        unsigned size;
        if (disc(path, &file, &size)) {
            if (load_wep_part(&sh->weapon, file, size, 4, 0xF0, v->hold_material) == 0)
                sh->has_weapon = 1;
            free(file);
        }
    }
    if (!strcmp(v->kind, "enemy") && v->scene.equipment && sh->body.zud) {
        const unsigned char* z = sh->body.zud;
        for (int part = 0; part < 2; part++) {
            int wanted = z[part ? 4 : 1];
            const unsigned char* at = z + 8 + 8 * (part + 1);
            unsigned offset = (unsigned)(at[0] | at[1] << 8 | at[2] << 16 | (unsigned)at[3] << 24), length = (unsigned)(at[4] | at[5] << 8 | at[6] << 16 | (unsigned)at[7] << 24);
            if (!wanted || !length || offset + length > sh->body.zud_size)
                continue;
            loaded_model* lm = part ? &sh->shield : &sh->weapon;
            if (load_wep_part(lm, z + offset, length, part ? 8 : 4, part ? 0xF1 : 0xF0, z[part ? 5 : 3]) == 0)
                (part ? &sh->has_shield : &sh->has_weapon)[0] = 1;
        }
    }
    return 0;
}

/* The bones of every part shown at the pose's facing (which parts and their palettes: NULL where a part is not shown); 1, 0 when nothing is shown, -1 when it cannot be posed. */
static int build_palettes(shown_t* sh, const loaded_model* parts[3], render_transform* palettes[3])
{
    for (int p = 0; p < 3; p++)
        parts[p] = NULL, palettes[p] = NULL;
    if (sh->kind_weapon) {
        if (pc_nm_pose_transforms(&sh->rig.model, &sh->pose, sh->body_palette) < 0)
            return -1;
        int hand = pc_nm_find_bone(&sh->rig.model, 0xF0);
        if (hand < 0 || weapon_chain(&sh->weapon.model, &sh->body_palette[hand], sh->weapon_palette) < 0)
            return -1;
        parts[0] = &sh->weapon, palettes[0] = sh->weapon_palette;
    } else if (sh->body.mesh) {
        if (pc_nm_pose_transforms(&sh->body.model, &sh->pose, sh->body_palette) < 0)
            return -1;
        parts[0] = &sh->body, palettes[0] = sh->body_palette;
        int hand = pc_nm_find_bone(&sh->body.model, 0xF0);
        if (sh->has_weapon && hand >= 0 && weapon_chain(&sh->weapon.model, &sh->body_palette[hand], sh->weapon_palette) >= 0)
            parts[1] = &sh->weapon, palettes[1] = sh->weapon_palette;
        int off = pc_nm_find_bone(&sh->body.model, 0xF1);
        if (sh->has_shield && off >= 0 && weapon_chain(&sh->shield.model, &sh->body_palette[off], sh->shield_palette) >= 0)
            parts[2] = &sh->shield, palettes[2] = sh->shield_palette;
    } else
        return 0;
    return 1;
}
/* The world box of the parts in their palettes. */
static void measure_parts(const loaded_model* parts[3], render_transform* palettes[3], float lo[3], float hi[3])
{
    lo[0] = lo[1] = lo[2] = 1e30f, hi[0] = hi[1] = hi[2] = -1e30f;
    for (int p = 0; p < 3; p++) {
        if (!parts[p])
            continue;
        const pc_nm_model* m = &parts[p]->model;
        for (int i = 0; i < m->vertices; i++) {
            const render_transform* t = &palettes[p][m->bone_of[i]];
            for (int a = 0; a < 3; a++) {
                float w = t->translation[a] + t->rotation[a][0] * m->vertex[i][0] + t->rotation[a][1] * m->vertex[i][1] + t->rotation[a][2] * m->vertex[i][2];
                lo[a] = w < lo[a] ? w : lo[a], hi[a] = w > hi[a] ? w : hi[a];
            }
        }
    }
}

/* This frame's bones of every part (the facing the turntable turns), and the world box of what is shown. */
static int pose_shown(shown_t* sh, const pc_studio_app_view* v, float lo[3], float hi[3])
{
    /* the sequence: the one asked for, else the game's own choice (animation 1, and the weapon-drawn 101 the studio sets; the model's own table when the
     * model has neither) */
    loaded_model* holder = sh->kind_weapon ? &sh->rig : &sh->body;
    int want = v->animation;
    pc_nm_table table;
    int index;
    if (want < 0 || pc_nm_find_animation(&holder->model, sh->common.bytes ? &sh->common : NULL, sh->battle.bytes ? &sh->battle : NULL, want, &table, &index)) {
        want = 101;
        if (pc_nm_find_animation(&holder->model, sh->common.bytes ? &sh->common : NULL, sh->battle.bytes ? &sh->battle : NULL, want, &table, &index))
            want = 0, pc_nm_find_animation(&holder->model, NULL, NULL, 0, &table, &index);
    }
    if (!sh->anim || sh->anim_id != want) {
        if (sh->anim) { /* another animation: the pose shown now fades into its first */
            pc_nm_anim_close(sh->anim);
            if (sh->last_have)
                sh->fade_from = sh->last_shown, sh->fade_on = 1, sh->fade_start = clock_seconds(), sh->steps_have = 0;
        }
        sh->anim = pc_nm_anim_open(&holder->model, &table, index);
        sh->anim_id = want;
        sh->id_count = pc_nm_list_animations(&holder->model, sh->common.bytes ? &sh->common : NULL, sh->battle.bytes ? &sh->battle : NULL, sh->ids, 256);
        pc_studio_app_animations(sh->ids, sh->id_count, sh->anim ? pc_nm_anim_frames(sh->anim) : 1, want);
    }
    if (sh->anim) {
        int facing = v->scene.facing;
        pc_nm_anim_holds(sh->anim, v->holds);
        pc_nm_world world;
        memset(&world, 0, sizeof world);
        if (v->handover) { /* the animations that hand over play on, in the world the data names */
            world.common = sh->common.bytes ? &sh->common : NULL, world.battle = sh->battle.bytes ? &sh->battle : NULL, world.animation = want;
            world.weapon_drawn = v->weapon_drawn, world.stance_a5 = v->stance_a5, world.stance_a0_3 = v->stance_a0_3, world.stance_a6 = v->stance_a6;
            world.action_done = v->action_done, world.tickspeed = v->tickspeed, world.collision_radius = v->collision_radius, world.event_playback = v->event_playback;
            pc_nm_anim_world(sh->anim, &world);
        } else
            pc_nm_anim_world(sh->anim, NULL);
        /* the player as the game updates its actor: the script's pose commands run. The two steps around the time are kept (a step later only the next is played), whole
         * steps are the game's poses exactly, between them the rotations are slerped (pc_nm_pose_mix) */
        int frames = pc_nm_anim_frames(sh->anim);
        float time = v->animation_time < 0 ? 0 : v->animation_time;
        int n = (int)time, next = n + 1;
        float t = time - (float)n;
        if (!v->handover && next > frames)
            next = 1; /* a loop's end carries on from its start */
        unsigned char key[sizeof sh->step_key];
        memset(key, 0, sizeof key);
        memcpy(key, &world, sizeof world);
        key[sizeof world] = (unsigned char)v->holds, key[sizeof world + 1] = (unsigned char)v->handover;
        memcpy(key + sizeof world + 4, &want, sizeof want);
        if (!sh->steps_have || memcmp(key, sh->step_key, sizeof key))
            sh->steps_have = 0, memcpy(sh->step_key, key, sizeof key);
        int want_b = v->smooth && t > 0;
        if (!sh->steps_have || sh->step_na != n) {
            if (sh->steps_have && sh->step_nb == n) /* the step after, now this one: the player only goes on */
                sh->step_a = sh->step_b;
            else
                pc_nm_anim_play(sh->anim, n, &sh->step_a, NULL, NULL);
            sh->steps_have = 1, sh->step_na = n, sh->step_nb = -1;
        }
        if (want_b && sh->step_nb != next)
            pc_nm_anim_play(sh->anim, next, &sh->step_b, NULL, NULL), sh->step_nb = next;
        pc_nm_pose from = sh->step_a;
        from.rotation_x = 0, from.facing = facing, from.rotation_z = 0;
        if (want_b) {
            pc_nm_pose to = sh->step_b;
            to.rotation_x = 0, to.facing = facing, to.rotation_z = 0;
            pc_nm_pose_mix(&holder->model, &from, &to, t, &sh->pose);
        } else
            sh->pose = from;
        double fading = (clock_seconds() - sh->fade_start) * 30.0; /* in frames at the game's 30 a second */
        if (sh->fade_on && v->smooth && v->smooth_blend > 0 && sh->last_have && fading >= 0 && fading < v->smooth_blend) {
            pc_nm_pose_mix(&holder->model, &sh->fade_from, &sh->pose, (float)(fading / v->smooth_blend), &from);
            sh->pose = from;
        } else
            sh->fade_on = 0;
        sh->last_shown = sh->pose, sh->last_have = 1;
        sh->pose.facing = facing;
    }
    sh->pose.facing = v->scene.facing;
    const loaded_model* parts[3];
    render_transform* palettes[3];
    int built = build_palettes(sh, parts, palettes);
    if (built <= 0)
        return built;
    measure_parts(parts, palettes, lo, hi);
    if (v->orient[0] != 0 || v->orient[1] != 0 || v->orient[2] != 0) {
        const render_transform root_facing = sh->body_palette[0]; /* the root as the facing turns it: the turn the facing makes of the model is this over the root without it */
        /* The model's orientation (display only): the whole model turned about the centre of its box as it stands before the turntable (facing 0), the lowest point
         * kept where it was, then the facing turns it, so the turntable still spins it about the vertical */
        sh->pose.facing = 0;
        if (build_palettes(sh, parts, palettes) > 0) {
            measure_parts(parts, palettes, lo, hi);
            const float hi_before_y = hi[1];
            float c[3], pitch = v->orient[0] * 3.14159265f / 180, yaw = v->orient[1] * 3.14159265f / 180, roll = v->orient[2] * 3.14159265f / 180;
            for (int a = 0; a < 3; a++)
                c[a] = (lo[a] + hi[a]) * 0.5f;
            const float cx = cosf(pitch), sx = sinf(pitch), cy = cosf(yaw), sy = sinf(yaw), cz = cosf(roll), sz = sinf(roll);
            const float rx[3][3] = { { 1, 0, 0 }, { 0, cx, -sx }, { 0, sx, cx } }, ry[3][3] = { { cy, 0, sy }, { 0, 1, 0 }, { -sy, 0, cy } },
                        rz[3][3] = { { cz, -sz, 0 }, { sz, cz, 0 }, { 0, 0, 1 } };
            float t1[3][3], o[3][3], m[3][3];
            for (int a = 0; a < 3; a++)
                for (int b = 0; b < 3; b++)
                    t1[a][b] = rx[a][0] * rz[0][b] + rx[a][1] * rz[1][b] + rx[a][2] * rz[2][b];
            for (int a = 0; a < 3; a++)
                for (int b = 0; b < 3; b++)
                    o[a][b] = ry[a][0] * t1[0][b] + ry[a][1] * t1[1][b] + ry[a][2] * t1[2][b]; /* yaw after pitch after roll */
            const render_transform* r0 = &sh->body_palette[0];
            float inv[3][3], det;
            {
                const float(*q)[3] = r0->rotation;
                inv[0][0] = q[1][1] * q[2][2] - q[1][2] * q[2][1], inv[0][1] = q[0][2] * q[2][1] - q[0][1] * q[2][2], inv[0][2] = q[0][1] * q[1][2] - q[0][2] * q[1][1];
                inv[1][0] = q[1][2] * q[2][0] - q[1][0] * q[2][2], inv[1][1] = q[0][0] * q[2][2] - q[0][2] * q[2][0], inv[1][2] = q[0][2] * q[1][0] - q[0][0] * q[1][2];
                inv[2][0] = q[1][0] * q[2][1] - q[1][1] * q[2][0], inv[2][1] = q[0][1] * q[2][0] - q[0][0] * q[2][1], inv[2][2] = q[0][0] * q[1][1] - q[0][1] * q[1][0];
                det = q[0][0] * inv[0][0] + q[0][1] * inv[1][0] + q[0][2] * inv[2][0];
                for (int a = 0; a < 3; a++)
                    for (int b = 0; b < 3; b++)
                        inv[a][b] /= fabsf(det) > 1e-12f ? det : 1.0f;
            }
            for (int a = 0; a < 3; a++) /* m: the facing's turn as an affine map, root_facing = m (root without facing) */
                for (int b = 0; b < 3; b++)
                    m[a][b] = root_facing.rotation[a][0] * inv[0][b] + root_facing.rotation[a][1] * inv[1][b] + root_facing.rotation[a][2] * inv[2][b];
            float mt[3];
            for (int a = 0; a < 3; a++)
                mt[a] = root_facing.translation[a] - (m[a][0] * r0->translation[0] + m[a][1] * r0->translation[1] + m[a][2] * r0->translation[2]);
            for (int pass = 0; pass < 2; pass++) { /* pass 0: turn about the centre; pass 1: put the lowest point back (the stage's floor), then the facing */
                float shift[3] = { 0, 0, 0 };
                if (pass == 1)
                    shift[1] = hi_before_y - hi[1];
                for (int p = 0; p < 3; p++) {
                    if (!palettes[p])
                        continue;
                    for (int i = 0; i < RENDER_MAX_BONES; i++) {
                        render_transform* t = &palettes[p][i];
                        float rot[3][3], tr[3], d[3];
                        if (pass == 0) {
                            for (int a = 0; a < 3; a++)
                                d[a] = t->translation[a] - c[a];
                            for (int a = 0; a < 3; a++) {
                                tr[a] = c[a] + o[a][0] * d[0] + o[a][1] * d[1] + o[a][2] * d[2];
                                for (int b = 0; b < 3; b++)
                                    rot[a][b] = o[a][0] * t->rotation[0][b] + o[a][1] * t->rotation[1][b] + o[a][2] * t->rotation[2][b];
                            }
                        } else {
                            for (int a = 0; a < 3; a++)
                                d[a] = t->translation[a] + shift[a];
                            for (int a = 0; a < 3; a++) {
                                tr[a] = m[a][0] * d[0] + m[a][1] * d[1] + m[a][2] * d[2] + mt[a];
                                for (int b = 0; b < 3; b++)
                                    rot[a][b] = m[a][0] * t->rotation[0][b] + m[a][1] * t->rotation[1][b] + m[a][2] * t->rotation[2][b];
                            }
                        }
                        memcpy(t->rotation, rot, sizeof rot), memcpy(t->translation, tr, sizeof tr);
                    }
                }
                if (pass == 0)
                    measure_parts(parts, palettes, lo, hi);
            }
            measure_parts(parts, palettes, lo, hi);
        }
        sh->pose.facing = v->scene.facing;
    }
    return 1;
}

typedef struct {
    pc_stage_cfg cfg;
    int hidden;
    unsigned char* block;
    unsigned length;
    render_mesh mesh;
} stage_t;

/* The stage the studio's data asks for (it grows with the camera's reach); rebuilt when its measures change. */
static int build_stage_for(stage_t* st, const pc_studio_app_view* v)
{
    pc_stage_cfg cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.radius = v->scene.radius, cfg.fillet = v->scene.fillet, cfg.height = v->scene.height;
    cfg.grey = v->scene.grey, cfg.facet = v->scene.facet, cfg.floor_step = v->scene.floor_step, cfg.wall_step = v->scene.wall_step;
    cfg.shape = v->scene.shape, cfg.ring_max = v->scene.ring_max, cfg.ring_growth = v->scene.ring_growth, cfg.facet_growth = v->scene.facet_growth;
    int hidden = v->scene.backdrop;
    if (st->mesh && st->hidden == hidden && !memcmp(&st->cfg, &cfg, sizeof cfg))
        return 0;
    if (st->mesh)
        render_mesh_destroy(st->mesh);
    st->mesh = 0;
    free(st->block);
    char why[160], info[96];
    unsigned need = 0;
    if (hidden) {
        need = 4 + 0x40 + 8 + 32;
        st->block = calloc(need, 1);
        st->length = st->block ? pc_stage_build_hidden(0, 0, 0, st->block, need, why, sizeof why, info, sizeof info) : 0;
    } else {
        pc_stage_build(&cfg, 0, 0, 0, NULL, 0, &need, why, sizeof why, info, sizeof info);
        st->block = calloc(need, 1);
        st->length = st->block ? pc_stage_build(&cfg, 0, 0, 0, st->block, need, &need, why, sizeof why, info, sizeof info) : 0;
    }
    render_polygon* polygons = NULL;
    int count = st->length ? pc_stage_polygons(st->block, st->length, (void**)&polygons) : -1;
    if (count <= 0)
        return -1;
    st->mesh = render_mesh_create(polygons, count);
    free(polygons);
    st->cfg = cfg, st->hidden = hidden;
    return st->mesh ? 0 : -1;
}

static void camera_from(const pc_studio_app_view* v, render_camera* cam)
{
    view_t view = { 0, 0, v->distance, v->fov, { v->target[0], v->target[1], v->target[2] } };
    /* (make_camera takes degrees: the studio's yaw already has the model's facing in it) */
    view.yaw = v->yaw * 180.0f / 3.14159265f, view.elevation = -v->pitch * 180.0f / 3.14159265f;
    make_camera(&view, cam);
}

static uint32_t part_list(const loaded_model* lm, const render_transform* palette, const render_camera* cam, unsigned colour, int studio_slot)
{
    render_rules rules;
    memset(&rules, 0, sizeof rules);
    rules.far_bucket = 1 << 20, rules.lod_bucket = 0x7fffffff, rules.objects = 1, rules.zsf3 = 0x155;
    uint32_t list = studio_slot < 0 ? render_list_begin(RENDER_LIST_STUDIO_MODEL, cam, &rules)
                                    : render_list_studio_begin(studio_slot, RENDER_LIST_STUDIO_MODEL, cam, &rules);
    if (!list)
        return 0;
    render_instance in;
    memset(&in, 0, sizeof in);
    in.mesh = lm->mesh;
    in.palette = palette;
    in.bones = lm->bones;
    in.override = RENDER_OVERRIDE_TEXTURE | (lm->model.kind == PC_NM_FLAT ? RENDER_OVERRIDE_COLOR : 0);
    in.color[0] = colour & 0xff, in.color[1] = colour >> 8 & 0xff, in.color[2] = colour >> 16 & 0xff;
    in.tpage = (uint16_t)lm->tpage, in.clut = (uint16_t)lm->clut;
    render_list_add(list, &in);
    if (hats_shown())
        pc_santa_hat_add(list, &lm->model, palette, colour);
    return list;
}

static uint32_t stage_list(render_mesh mesh, const render_camera* cam, int studio_slot)
{
    const render_rules rules = { .far_bucket = 1 << 20, .lod_bucket = 1 << 20 };
    uint32_t list = studio_slot < 0 ? render_list_begin(RENDER_LIST_STUDIO_STAGE, cam, &rules)
                                    : render_list_studio_begin(studio_slot, RENDER_LIST_STUDIO_STAGE, cam, &rules);
    if (list) {
        render_instance instance = { .mesh = mesh };
        for (int k = 0; k < 3; ++k)
            instance.rotation[k][k] = 1;
        render_list_add(list, &instance);
    }
    return list;
}

static void frame_list(uint32_t list, int room)
{
    if (list) {
        pc_item* item = pc_frame_add(PC_ITEM_NATIVE, room);
        if (item)
            item->mode = PC_ITEM_INHERIT, item->native_list = list & 0xffffff;
    }
}

static int shown_parts(shown_t* shown, const pc_studio_app_view* view,
    const loaded_model* parts[3], const render_transform* palettes[3])
{
    float lo[3], hi[3];
    if (pose_shown(shown, view, lo, hi) <= 0)
        return 0;
    parts[0] = shown->kind_weapon ? &shown->weapon : &shown->body;
    parts[1] = shown->has_weapon && !shown->kind_weapon ? &shown->weapon : NULL;
    parts[2] = shown->has_shield ? &shown->shield : NULL;
    palettes[0] = shown->kind_weapon ? shown->weapon_palette : shown->body_palette;
    palettes[1] = shown->weapon_palette;
    palettes[2] = shown->shield_palette;
    unsigned meshes[3];
    unsigned long long keys[3];
    int count = 0;
    for (int i = 0; i < 3; ++i)
        if (parts[i])
            meshes[count] = parts[i]->mesh, keys[count++] = parts[i]->key;
    pc_studio_app_measured(lo, hi, meshes, keys, count);
    return 1;
}

static shown_t held_model;
static stage_t held_stage;
static int held_serial = -1;
static int held_rig, held_material, held_equipment;

int pc_studio_held_present(void)
{
    pc_studio_app_view view;
    int serial = pc_studio_app_frame(&view);
    if (serial < 0)
        return 0;
    if (serial != held_serial || view.rig != held_rig || view.weapon_material != held_material
        || view.scene.equipment != held_equipment) {
        unload(&held_model);
        if (view.has_item && !pc_hw_photo_studio_textures())
            return 0;
        held_uploads = 1;
        int status = load_shown(&held_model, &view);
        held_uploads = 0;
        if (status) {
            unload(&held_model);
            return 0;
        }
        held_serial = serial;
        held_rig = view.rig;
        held_material = view.weapon_material;
        held_equipment = view.scene.equipment;
    }
    if (build_stage_for(&held_stage, &view))
        return 0;
    pc_scene_studio_room(held_stage.block, held_stage.length);
    render_camera camera;
    camera_from(&view, &camera);
    uint32_t lists[4] = { stage_list(held_stage.mesh, &camera, 0) };
    const loaded_model* parts[3];
    const render_transform* palettes[3];
    if (shown_parts(&held_model, &view, parts, palettes))
        for (int i = 0; i < 3; ++i)
            if (parts[i])
                lists[i + 1] = part_list(parts[i], palettes[i], &camera, view.scene.actor_light, i + 1);
    unsigned background = view.scene.backdrop || view.scene.sky ? (unsigned)view.scene.backdrop_rgb : 0x1e1e1e;
    if (!pc_hw_photo_studio(&camera, lists, background))
        return 0;
    pc_studio_app_landed();
    return 1;
}

void pc_studio_held_drop(void)
{
    render_list_studio_clear();
    pc_scene_studio_room(NULL, 0);
    if (held_stage.mesh)
        render_mesh_destroy(held_stage.mesh);
    free(held_stage.block);
    memset(&held_stage, 0, sizeof held_stage);
    unload(&held_model);
    held_serial = -1;

}

static int run_app(int argc, char** argv)
{
    const char *kind = NULL, *dump = NULL, *look = NULL, *model_key = NULL;
    char found_kind[16];
    int id = 0, frames = 0, ui = -1;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--character") && i + 1 < argc)
            kind = "character", id = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--enemy") && i + 1 < argc)
            kind = "enemy", id = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--weapon") && i + 1 < argc)
            kind = "weapon", id = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--model") && i + 1 < argc) /* a content key (the game's Details page shows it): the file it was made from, whichever kind */
            model_key = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc)
            frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--dump") && i + 1 < argc)
            dump = argv[++i];
        else if (!strcmp(argv[i], "--look") && i + 1 < argc)
            look = argv[++i];
        else if (!strcmp(argv[i], "--ui"))
            ui = 1;
        else if (!strcmp(argv[i], "--no-ui"))
            ui = 0;
    }
    if (ui < 0)
        ui = dump ? 0 : 1; /* the window shows the studio's panels; a picture asked for is the picture alone */
    screen_init();
    pc_studio_app_begin();
    pc_studio_app_ui(ui);
    if (look)
        pc_studio_app_set_look(look);
    if (model_key) {
        if (!pc_studio_app_find_key(model_key, found_kind, sizeof found_kind, &id)) {
            fprintf(stderr, "[rood-studio] no model of the disc has the content key %s\n", model_key);
            return 1;
        }
        kind = found_kind;
    }
    if (kind) {
        char why[160];
        if (pc_studio_app_summon(kind, id, why, sizeof why)) {
            fprintf(stderr, "[rood-studio] %s %d: %s\n", kind, id, why);
            return 1;
        }
    }
    shown_t shown;
    memset(&shown, 0, sizeof shown);
    stage_t stage;
    memset(&stage, 0, sizeof stage);
    int serial = -2, buffer = 0;
    for (int frame = 0; frames <= 0 || frame < frames + 40; frame++) {
        buffer ^= 1;
        pc_studio_app_view v;
        int now = pc_studio_app_frame(&v);
        if (now != serial) {
            unload(&shown);
            serial = now;
            if (load_shown(&shown, &v))
                fprintf(stderr, "[rood-studio] cannot show %s %d\n", v.kind, v.id);
            else if (v.has_item)
                fprintf(stderr, "[rood-studio] %s %d shown, key %010llx\n", v.kind, v.id, (unsigned long long)(shown.kind_weapon ? shown.weapon.key : shown.body.key));
        }
        const loaded_model* drawn[3];
        const render_transform* palettes[3];
        int measured = shown_parts(&shown, &v, drawn, palettes);
        if (build_stage_for(&stage, &v)) {
            fprintf(stderr, "[rood-studio] no stage\n");
            return 1;
        }
        pc_studio_app_room(stage.block, stage.length);
        pc_frame_begin();
        if (v.scene.backdrop || v.scene.sky) /* a solid backdrop: a tile of the colour, drawn first (the frame's VRAM holds 5 bits a channel, the tile's colour is the level) */
            pc_frame_tile(3, 0, 0, 320, 224, v.scene.backdrop_rgb & 0xffffff, PC_ITEM_INHERIT, 0);
        render_camera cam;
        camera_from(&v, &cam);
        { /* the camera the scene capture, the path tracer and the presenter reconstruct the picture with: the GTE's view matrix (libgte MATRIX) */
            struct {
                short m[3][3];
                short pad;
                int t[3];
            } view_matrix;
            for (int a = 0; a < 3; a++) {
                for (int b = 0; b < 3; b++)
                    view_matrix.m[a][b] = (short)lroundf(cam.rotation[a][b] * 4096.0f);
                view_matrix.t[a] = (int)lroundf(cam.translation[a]);
            }
            view_matrix.pad = 0;
            pc_scene_camera(&view_matrix);
        }
        pc_scene_room(stage.block);
        frame_list(stage_list(stage.mesh, &cam, -1), 1);
        if (measured)
            for (int p = 0; p < 3; p++)
                if (drawn[p])
                    frame_list(part_list(drawn[p], palettes[p], &cam, (unsigned)v.scene.actor_light & 0xffffff, -1), 0);
        background = v.scene.backdrop || v.scene.sky ? ((v.scene.backdrop_rgb & 0xff) + (v.scene.backdrop_rgb >> 8 & 0xff) + (v.scene.backdrop_rgb >> 16 & 0xff)) / 3 : 30;
        put_frame(buffer);
        unsigned presented = &pc_presents ? pc_presents : 0;
        pc_frame_draw();
        pc_vblank_wait();
        /* A picture asked for does not depend on the machine: every frame is shown before the next is made (the lighting's history, the temporal filters
         * and the exposure follow the frames, not how many images a busy machine got to show). */
        if (dump && &pc_presents)
            for (int spins = 0; pc_presents == presented && spins < 20000; spins++)
                usleep(250);
        pc_studio_app_landed();
        if (dump && frame == frames && pc_present_dump_request)
            pc_present_dump_request(dump, 0, 0);
    }
    return 0;
}

/* The run is over and main returns into the process's exit: the frames posted to the renderer thread are finished (and the thread ended) before the exit
 * handlers and static destructors tear down what it draws with. */
static int pc_studio_ended(int status)
{
    if (pc_rt_finish)
        pc_rt_finish();
    return status;
}

int pc_rood_studio_run(int argc, char** argv)
{
    pc_item_catalog_load();
    for (int i = 0; i < argc; i++)
        if (!strcmp(argv[i], "--reference") || !strcmp(argv[i], "--check-catalog") || !strcmp(argv[i], "--scan-events") || !strcmp(argv[i], "--scan-handovers") || !strcmp(argv[i], "--scan-handovers-characters") || !strcmp(argv[i], "--bench-play") || !strcmp(argv[i], "--check-smooth") || !strcmp(argv[i], "--check-slots"))
            return pc_studio_ended(run_fixed(argc, argv));
    return pc_studio_ended(run_app(argc, argv));
}
