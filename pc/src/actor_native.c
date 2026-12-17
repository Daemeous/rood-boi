/* Native characters, weapons and props (phase 2 steps 2 and 3; design
 * notes in pc/docs/Native_Rendering.md).
 *
 * Every skinned model the battle code draws goes through vs_render_projectModelVertices
 * (actor_vertices.c: bone vertex groups through the per-bone GTE matrices
 * the game computed) and then one packet builder:
 *
 *   vs_render_drawModelFlatPolygons (weapon_packets.c)  flat-lit textured records, the model's
 *                                     colour from the room lighting
 *   vs_render_drawModelGouraudPolygons (actor_packets.c)   per-vertex coloured records
 *   vs_render_drawModelFlatPolygonsWithOverrides (weapon_packets.c)  the flat records in material groups
 *                                     (alternate CLUT per group), optionally
 *                                     the whole model semi-transparent
 *   vs_render_drawModelGouraudPolygonsWithOverrides (actor_packets.c)   the same for the coloured records
 *
 * All four call in here once their packets are written:
 *
 * - the model's records become a render.h mesh with a bone index per vertex
 *   (built once and cached by the model's address and a hash of its data,
 *   so a model buffer that is reloaded with something else gets a new mesh;
 *   meshes unused for a while are destroyed, generation handles keep old
 *   lists from drawing a reused slot);
 * - the per-bone matrices (camera-composed, as the GTE used them) become a
 *   world-space bone palette: camera^-1 * matrix, the room's convention; the
 *   same model's palette from the frame before goes along for frame
 *   interpolation;
 * - one list per model draw, its marker linked into the ordering table at
 *   the model's farthest bucket (before all of its packets), and the packet
 *   range reported to the hardware path, which skips the packets the native
 *   draws cover (the CPU does not rasterize them);
 * - semi-transparent polygons (record flag 16, and every polygon of a
 *   blended model) go into the list's translucent sequence, one translucent
 *   marker per ordering-table bucket they fall into, linked at that bucket
 *   in front of the model's packets there: they draw
 *   exactly where the PS1 draws them relative to everything else. */
#define _POSIX_C_SOURCE 200809L
#include "view.h"
#include "psx_types.h"
#include "render.h"
#include "actor_rim.h"
#include <math.h>
#include "model_key.h"
#include "native_model/native_model.h"
#include "view_state.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "photo_projection.h"
#include "photo_view.h"
#include "photo_actor_pose.h"
#include "dev_state.h"
#include "vram_texels.h" /* (an actor's texels decoded into their place: actor_twin) */
#include "santa_hat.h"
/* (weak here only, not where they are defined: rood-studio links this file without them) */
extern __typeof__(pc_santa_hat_fit) pc_santa_hat_fit __attribute__((weak));
extern __typeof__(pc_santa_hat_parts) pc_santa_hat_parts __attribute__((weak));
extern __typeof__(pc_santa_hat_point) pc_santa_hat_point __attribute__((weak));
extern __typeof__(pc_santa_hat_place) pc_santa_hat_place __attribute__((weak));
extern __typeof__(pc_santa_hats) pc_santa_hats __attribute__((weak));
extern float pc_gte_view_ofx(void);
extern int pc_hw_active;
extern void render_count_object_mesh_built(void);
/* emissive.cpp: the model a mesh draws (its content hash: emissive scopes). */
extern void pc_emissive_model_mesh(uint32_t mesh, uint32_t model, uint64_t key) __attribute__((weak));
extern int pc_live_camera_active(void) __attribute__((weak));
/* photo.h (rood.ui.hide{actors}): bit 1 Ashley, bit 2 the other characters not drawn; dev_state.c. */
extern int pc_photo_hide_actors __attribute__((weak));
extern int pc_dev_actor_of(const void* p) __attribute__((weak));
extern unsigned long long pc_camera_eye_pose(const float* bones, int count) __attribute__((weak)); /* camera_stick.c */
/* studio.cpp (the model studio, studio.h): the actor slots whose body is not drawn (a weapon shown alone: its holder). */
extern int pc_studio_hide_bodies __attribute__((weak));
extern int pc_dev_actor_body_of(const void* p) __attribute__((weak));
extern int pc_dev_actor_gear_of(const void* p) __attribute__((weak));
/* actor_prepare.c: the pose state of the actor whose record an object is (0: not an actor's record; absent in rood-studio's own executable). */
extern int pc_actor_pose_state(const void* object, pc_nm_actor_pose* state) __attribute__((weak));
/* actor_prepare.c: the pose state of a loaded weapon's record (0: not a weapon's record). */
extern int pc_weapon_pose_state(const void* weapon, pc_nm_weapon_pose* pose) __attribute__((weak));
extern int pc_weapon_texture_column(const void* weapon) __attribute__((weak)); /* actor_prepare.c */
/* editor_inspect.cpp: which actor slot a model mesh was drawn for (-1: none known). */
extern void pc_inspect_model_actor(uint32_t mesh, int slot) __attribute__((weak));

typedef photo_matrix gte_matrix; /* libgte MATRIX */
extern int pc_gte_anchored, pc_widescreen_layout;

/* The packet builders (pc_object_native_draw's `kind`). */
#define COLORED(kind) ((kind) == PHOTO_ACTOR_COLORED || (kind) == PHOTO_ACTOR_COLORED_OVERRIDES)
#define GROUPS(kind) ((kind) >= PHOTO_ACTOR_FLAT_OVERRIDES)
static const char* const kind_names[4] = { "flat", "coloured", "flat grouped", "coloured grouped" };

/* ---- the model being drawn (vs_render_projectModelVertices) ---- */

static const void *last_object, *last_model;
static const gte_matrix* last_matrices;
/* The matrices the palette is taken from: last_matrices, or what pose_blend.c drew in their place (Ashley's slowed stride
 * between its ticks, setting anim_blend). last_matrices stays the game's: it names the draw (palette records). */
static const gte_matrix* draw_matrices;
extern void pc_photo_actor_view(int eye[3], int angles[3]) __attribute__((weak));
typedef struct {
    const photo_matrix* matrices;
    int first, inherited, bones;
    float past[3];
} staged_photo_pose;

static staged_photo_pose* photo_poses;
static int photo_pose_used, photo_pose_capacity;
static photo_bone_pose* photo_bones;
static int photo_bone_used, photo_bone_capacity;
static uint32_t photo_pose_serial;

/* Staging addresses are identities for this frame's submissions. The
 * checkpoint copies the flattened operands, with indices for all links. */
static const staged_photo_pose* find_photo_pose(const void* matrices, int* bone)
{
    uintptr_t address = (uintptr_t)matrices;
    for (int i = photo_pose_used; i > 0; --i) {
        const staged_photo_pose* stage = &photo_poses[i - 1];
        uintptr_t start = (uintptr_t)stage->matrices;
        if (address >= start && address - start < (size_t)stage->bones * sizeof(photo_matrix)
            && (address - start) % sizeof(photo_matrix) == 0) {
            *bone = (int)((address - start) / sizeof(photo_matrix));
            return stage;
        }
    }
    return NULL;
}

void pc_photo_actor_pose(const void* matrices, const void* parent, const photo_bone_pose* bones, int count, const float past[3])
{
    if (!pc_hw_active || count <= 0 || count > RENDER_MAX_BONES)
        return;
    uint32_t serial = render_frame_serial();
    if (serial != photo_pose_serial) {
        photo_pose_serial = serial;
        photo_pose_used = photo_bone_used = 0;
    }
    int parent_bone = 0;
    int inherited = 0, first = 0, external = PHOTO_POSE_VIEW;
    staged_photo_pose stage = { .matrices = matrices, .bones = count };
    if (past)
        memcpy(stage.past, past, sizeof stage.past);
    if (parent != PC_VIEW_MATRIX) {
        const staged_photo_pose* base = find_photo_pose(parent, &parent_bone);
        if (base) {
            first = base->first;
            inherited = base->inherited + parent_bone + 1;
            external = inherited - 1;
            memcpy(stage.past, base->past, sizeof stage.past);
        } else {
            const photo_matrix zero = {0};
            if (!parent || memcmp(parent, &zero, sizeof zero))
                return;
            external = PHOTO_POSE_ZERO;
        }
    }
    if (inherited + count > 32767)
        return;
    if (photo_pose_used == photo_pose_capacity) {
        int capacity = photo_pose_capacity ? photo_pose_capacity * 2 : 16;
        staged_photo_pose* grown = realloc(photo_poses, (size_t)capacity * sizeof *grown);
        if (!grown)
            return;
        photo_poses = grown;
        photo_pose_capacity = capacity;
    }
    int end = photo_bone_used + inherited + count;
    if (end > photo_bone_capacity) {
        int capacity = photo_bone_capacity * 2;
        if (capacity < end)
            capacity = end;
        photo_bone_pose* grown = realloc(photo_bones, (size_t)capacity * sizeof *grown);
        if (!grown)
            return;
        photo_bones = grown;
        photo_bone_capacity = capacity;
    }
    photo_bone_pose* destination = photo_bones + photo_bone_used;
    memcpy(destination, photo_bones + first, (size_t)inherited * sizeof *destination);
    for (int i = 0; i < count; ++i) {
        photo_bone_pose* next = &destination[inherited + i];
        *next = bones[i];
        int translation = next->translation_parent, rotation = next->rotation_parent;
        if (translation >= i || rotation >= i)
            return;
        next->translation_parent = translation == PHOTO_POSE_VIEW ? external : translation < 0 ? translation : inherited + translation;
        next->rotation_parent = rotation == PHOTO_POSE_VIEW ? external : rotation < 0 ? rotation : inherited + rotation;
        if (rotation == PHOTO_POSE_VIEW && external >= 0)
            next->rotation_uses_draw = 1;
    }
    stage.first = photo_bone_used, stage.inherited = inherited;
    photo_poses[photo_pose_used++] = stage;
    photo_bone_used = end;
}
static photo_bone_pose photo_local_pose(int parent, int x, int y, int z)
{
    return (photo_bone_pose){
        .rotation = {{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}},
        .translation = {x, y, z},
        .scale = {{4096, 4096, 4096}, {4096, 4096, 4096}},
        .draw_scale = {4096, 4096, 4096},
        .translation_parent = parent,
        .rotation_parent = parent,
    };
}

void pc_photo_weapon_pose(const void* matrices, const void* source, const pc_nm_weapon_pose* weapon,
    const photo_matrix* rotations)
{
    if (weapon->bones < 1 || weapon->bones > PC_NM_WEAPON_BONES)
        return;
    photo_bone_pose pose[PC_NM_WEAPON_BONES];
    pose[0] = photo_local_pose(PHOTO_POSE_VIEW, 0, 0, 0);
    for (int axis = 0; axis < 3; ++axis)
        pose[0].scale[0][axis] = weapon->scale * 64;
    for (int i = 1; i < weapon->bones; ++i) {
        pose[i] = photo_local_pose(weapon->parent[i], -weapon->parent_length[i], 0, 0);
        memcpy(pose[i].rotation, rotations[i].m, sizeof pose[i].rotation);
        pose[i].has_turns = 1;
        for (int axis = 0; axis < 3; ++axis)
            pose[i].turns[axis] = weapon->turns[i][axis] & 4095;
    }
    pc_photo_actor_pose(matrices, source, pose, weapon->bones, NULL);
}

void pc_photo_gimmick_pose(const void* matrices, const void* camera, const photo_matrix* rotation,
    const photo_matrix* post_rotation, const short offset[3], const int scale[3], const int draw_scale[3])
{
    photo_bone_pose pose[2];
    pose[0] = photo_local_pose(PHOTO_POSE_VIEW, offset[0], offset[1], offset[2]);
    memcpy(pose[0].rotation, rotation->m, sizeof pose[0].rotation);
    for (int axis = 0; axis < 3; ++axis) {
        pose[0].scale[0][axis] = scale[axis];
        pose[0].scale[1][axis] = draw_scale[axis];
    }
    if (post_rotation) {
        pose[0].has_post_rotation = 1;
        memcpy(pose[0].post_rotation, post_rotation->m, sizeof pose[0].post_rotation);
    }
    pose[1] = pose[0];
    pc_photo_actor_pose(matrices, camera, pose, 2, NULL);
}

extern const void* pc_pose_blend_matrices(const void*) __attribute__((weak));
void pc_object_native_matrices(const void* object, const void* matrices, const void* model)
{
    last_object = object;
    last_matrices = matrices;
    last_model = model;
    const void* blend = &pc_pose_blend_matrices ? pc_pose_blend_matrices(matrices) : 0;
    draw_matrices = blend ? blend : matrices;
}

/* ---- meshes ---- */

typedef struct {
    const void* model;
    int kind;
    unsigned hash, topology;
    uint64_t key; /* the content key (model_key.h) */
    render_mesh mesh; /* 0: the model could not be built (stays packets) */
    int bones;
    uint32_t used; /* frame serial */
    pc_nm_sort* sort; /* one per mesh polygon */
    int polygons, semi;
    /* Its textured polygons' texels in their page (S2 twins): the box u0, v0, u1, v1 (inclusive; u0 > u1: none textured). */
    int uv_box[4];
    float centre[RENDER_MAX_BONES][3]; /* each bone's vertices' middle, in its own space (the eye view: his head's) */
    unsigned char has[RENDER_MAX_BONES]; /* the bone has vertices */
} model_mesh;
#define MESH_CACHE 256
static model_mesh cache[MESH_CACHE];
static int cache_count;

typedef struct {
    const unsigned* groups;
    unsigned group_count, vertex_count;
    const short* vertices; /* SVECTOR: x, y, z, pad */
    const unsigned* records;
    unsigned short counts[3]; /* triangles, quads, mixed (object bytes 2..7) */
    /* grouped builders: material group counts at the model, the object's
     * alternate-CLUT mask (byte 0x64) */
    const unsigned short* group_counts;
    unsigned mask;
} model_view;

static unsigned hash_words(unsigned hash, const unsigned* words, unsigned count)
{
    for (unsigned i = 0; i < count; i++)
        hash = (hash ^ words[i]) * 16777619u;
    return hash;
}
/* Words of the polygon records, walked as the packet builders walk them
 * when every face is drawn; 0 when a record's own size disagrees (the PS1
 * would walk such data differently depending on culling). */
static unsigned record_words(const model_view* m, int kind)
{
    const unsigned* r = m->records;
    for (int section = 0; section < 3; section++)
        for (unsigned face = 0; face < m->counts[section]; face++) {
            int quad;
            unsigned words;
            if (!COLORED(kind)) {
                quad = section == 1 || (section == 2 && (r[0] & 255) == 0x2c);
                words = quad ? 5 : 4;
                if (section == 2 && ((r[0] >> 8) & 255) != words * 4)
                    return 0;
            } else {
                quad = section == 1 || (section == 2 && (r[2] >> 24) == 0x3c);
                words = quad ? 8 : 6;
                if (section == 2 && (r[3] >> 24) != words * 4)
                    return 0;
            }
            r += words;
        }
    return (unsigned)(r - m->records);
}
/* The grouped builders' material groups (vs_render_drawModelFlatPolygonsWithOverrides next_group,
 * vs_render_drawModelGouraudPolygonsWithOverrides actor_blend_group): per section up to eight counts read
 * from the model (alternate CLUT when the mask bit for the group is set),
 * then the remainder of the section with the model's CLUT. vs_render_drawModelFlatPolygonsWithOverrides
 * skips an empty section's eight counts, vs_render_drawModelGouraudPolygonsWithOverrides does not. Writes 1
 * per record that takes the alternate CLUT; returns 0 when the counts
 * disagree with the sections. */
static int group_cluts(const model_view* m, int kind, uint8_t* alternate)
{
    const unsigned short* counts = m->group_counts;
    unsigned record = 0;
    for (int section = 0; section < 3; section++) {
        unsigned total = m->counts[section];
        if (!total) {
            if (kind == PHOTO_ACTOR_FLAT_OVERRIDES && section < 2)
                counts += 8;
            continue;
        }
        int counter = 9, sum = 0;
        unsigned done = 0;
        while (--counter >= 0) {
            int count, alt = 0;
            if (!counter) {
                count = (int)total - sum;
                if (!count)
                    break;
            } else {
                count = section < 2 ? *(const short*)counts : *counts;
                ++counts;
                sum += count;
                if (!count)
                    continue;
                alt = (m->mask >> (counter - 1)) & 1;
            }
            if (count < 0 || done + (unsigned)count > total)
                return 0;
            memset(alternate + record + done, alt, (size_t)count);
            done += (unsigned)count;
        }
        if (done != total)
            return 0;
        record += total;
    }
    return 1;
}
static int vertex_of(const model_view* m, unsigned offset, unsigned* index)
{
    if ((offset & 3) || (offset >> 2) >= m->vertex_count)
        return 0;
    *index = offset >> 2;
    return 1;
}
/* Decode the model's polygons (bone space, a bone per vertex): native_model's one reading of the records (the same rood-studio draws from), over the model block in the heap. */
static render_mesh build_mesh(const model_view* m, int kind, const unsigned char* bone_of, int* bones,
    pc_nm_sort** sort_out, int* polygons_out, int* semi_out, int uv_box[4])
{
    pc_nm_view view = { kind, { m->counts[0], m->counts[1], m->counts[2] }, (int)m->vertex_count, m->vertices, m->records, bone_of, m->group_counts, m->mask };
    render_polygon* polygons = NULL;
    pc_nm_sort* sort = NULL;
    int semi = 0;
    int count = pc_nm_view_polygons(&view, 0, 0, &polygons, &sort, &semi);
    for (int p = 0; p < count; ++p)
        polygons[p].actor_sort_offset = sort[p].offset;
    render_mesh mesh = count > 0 ? render_mesh_create(polygons, count) : 0;
    if (mesh) {
        *sort_out = sort;
        *polygons_out = count;
        *semi_out = semi;
    } else
        free(sort);
    {
        int quads = 0, sided = 0, split = 0, layered = 0;
        for (int i = 0; i < count; i++) {
            quads += !!(polygons[i].flags & RENDER_POLY_QUAD);
            sided += !!(polygons[i].flags & RENDER_POLY_DOUBLE_SIDED);
            split += !!(polygons[i].flags & RENDER_POLY_SPLIT);
            layered += polygons[i].bias != 0;
        }
        fprintf(stderr,
            "[render] %s model: %u/%u/%u records, %d polygons (%d semi-transparent, %d quads, %d double-sided, %d "
            "split, %d biased), %u vertices%s\n",
            kind_names[kind], m->counts[0], m->counts[1], m->counts[2], count < 0 ? 0 : count, semi, quads, sided, split, layered,
            m->vertex_count, mesh ? "" : ": stays packets");
    }
    uv_box[0] = uv_box[1] = 255, uv_box[2] = uv_box[3] = 0;
    for (int p = 0; p < count; p++) {
        if (!(polygons[p].code & 4))
            continue;
        for (int c = 0; c < (polygons[p].flags & RENDER_POLY_QUAD ? 4 : 3); c++) {
            int u = polygons[p].uv[c][0], v = polygons[p].uv[c][1];
            uv_box[0] = u < uv_box[0] ? u : uv_box[0], uv_box[2] = u > uv_box[2] ? u : uv_box[2];
            uv_box[1] = v < uv_box[1] ? v : uv_box[1], uv_box[3] = v > uv_box[3] ? v : uv_box[3];
        }
    }
    free(polygons);
    int most = 0;
    for (unsigned v = 0; v < m->vertex_count; v++)
        most = bone_of[v] + 1 > most ? bone_of[v] + 1 : most;
    *bones = most;
    return mesh;
}
/* The game copies an actor's texture window at a tick. Collect the old
 * and new sources for that actor's native list, beside its palette. */
static struct {
    const void* actor[RENDER_MAX_UV_EFFECTS];
    render_texture_motion motion[RENDER_MAX_UV_EFFECTS];
    uint32_t frame;
    int count;
} texture_steps;
void pc_actor_texture_scroll(const void* actor, const int16_t move[4], int dx, int dy, int previous_x, int previous_y)
{
    uint32_t frame = render_frame_serial();
    if (texture_steps.frame != frame)
        texture_steps.frame = frame, texture_steps.count = 0;
    int width = move[2], height = move[3];
    if (texture_steps.count >= RENDER_MAX_UV_EFFECTS || width < 1 || height < 1
        || (move[0] == previous_x && move[1] == previous_y)
        || abs(move[0] - previous_x) > 4 || abs(move[1] - previous_y) > 4)
        return;
    int n = texture_steps.count++;
    texture_steps.actor[n] = actor;
    texture_steps.motion[n] = (render_texture_motion){
        .destination = { (int16_t)dx, (int16_t)dy, move[2], move[3] },
        .source = { (int16_t)previous_x, (int16_t)previous_y, move[0], move[1] }
    };
}

static model_mesh* mesh_for(const void* object, const void* model, int kind, uint32_t serial)
{
    model_view m;
    const unsigned char* obj = object;
    m.group_count = obj[1];
    memcpy(m.counts, obj + 2, sizeof m.counts);
    m.groups = ((const unsigned*)((const char*)model + *(const unsigned*)((const char*)model + 0x34)));
    m.vertices = ((const short*)((const char*)model + *(const unsigned*)((const char*)model + 0x38)));
    m.records = ((const unsigned*)((const char*)model + *(const unsigned*)((const char*)model + 0x3c)));
    m.group_counts = model;
    /* The bits of the groups the model has: the game reads the byte of every object, and a weapon's record has a bone's matrix there, which its
     * model without groups never looks at. */
    m.mask = 0;
    for (int i = 0; i < 24 && GROUPS(kind); i++)
        if (m.group_counts[i])
            m.mask |= obj[0x64] & (0x80u >> (i & 7));
    if (!m.group_count || !m.groups || !m.vertices || !m.records)
        return NULL;
    m.vertex_count = m.groups[m.group_count - 1] >> 16;
    if (!m.vertex_count || m.vertex_count > 768)
        return NULL;
    unsigned words = record_words(&m, kind);
    unsigned hash = (2166136261u ^ (unsigned)kind) * 16777619u;
    hash = hash_words(hash, (const unsigned*)(const void*)obj, 2); /* group count, section counts */
    hash = hash_words(hash, m.groups, m.group_count);
    hash = hash_words(hash, (const unsigned*)(const void*)m.vertices, m.vertex_count * 2);
    hash = hash_words(hash, m.records, words);
    if (GROUPS(kind)) {
        hash = (hash ^ m.mask) * 16777619u;
        hash = hash_words(hash, (const unsigned*)model, 12); /* 24 group counts */
    }
    model_mesh* oldest = NULL;
    for (int i = 0; i < cache_count; i++) {
        model_mesh* c = &cache[i];
        if (c->model == model && c->kind == kind && c->hash == hash) {
            c->used = serial;
            return c;
        }
        if (!oldest || (uint32_t)(serial - c->used) > (uint32_t)(serial - oldest->used))
            oldest = c;
    }
    model_mesh* c;
    if (cache_count < MESH_CACHE)
        c = &cache[cache_count++];
    else {
        c = oldest;
        render_mesh_destroy(c->mesh);
        free(c->sort);
    }
    memset(c, 0, sizeof *c);
    c->model = model;
    c->kind = kind;
    c->hash = hash;
    /* SEQ vertex edits change the mesh hash. The model's groups and face
     * records identify the vertices shared with the preceding version. */
    unsigned topology = hash_words((2166136261u ^ (unsigned)kind) * 16777619u, (const unsigned*)(const void*)obj, 2);
    topology = hash_words(topology, m.groups, m.group_count);
    topology = hash_words(topology, m.records, words);
    if (GROUPS(kind))
        topology = hash_words((topology ^ m.mask) * 16777619u, model, 12);
    c->topology = topology;
    c->used = serial;
    if (words)
        c->key = pc_model_content_key(kind, obj, m.groups, m.group_count, m.vertices, m.vertex_count, (const unsigned*)model, m.records, m.counts,
            pc_weapon_texture_column ? pc_weapon_texture_column(object) : 0);
    if (!words && (m.counts[0] || m.counts[1] || m.counts[2])) {
        static int logged;
        if (logged++ < 8)
            fprintf(stderr, "[render] model %p: record sizes disagree with their kind; stays packets\n", model);
        return c;
    }
    unsigned char bone_of[768];
    unsigned cursor = 0;
    for (unsigned g = 0; g < m.group_count; g++) {
        unsigned end = m.groups[g] >> 16, bone = m.groups[g] & 0xffff;
        if (end < cursor || end > m.vertex_count || bone >= RENDER_MAX_BONES)
            return c;
        for (; cursor < end; cursor++)
            bone_of[cursor] = (unsigned char)bone;
    }
    { /* each bone's vertices' middle */
        int n[RENDER_MAX_BONES] = { 0 };
        for (unsigned v = 0; v < cursor; v++)
            for (int k = 0; k < 3; k++)
                c->centre[bone_of[v]][k] += m.vertices[v * 4 + k];
        for (unsigned v = 0; v < cursor; v++)
            n[bone_of[v]]++;
        for (int b = 0; b < RENDER_MAX_BONES; b++) {
            c->has[b] = n[b] > 0;
            for (int k = 0; k < 3 && n[b]; k++)
                c->centre[b][k] /= (float)n[b];
        }
    }
    c->mesh = build_mesh(&m, kind, bone_of, &c->bones, &c->sort, &c->polygons, &c->semi, c->uv_box);
    if (c->mesh && !GROUPS(kind) && obj[0] > 1 && obj[0] <= RENDER_MAX_BONES) { /* the bind pose: where each bone's origin is at rest (material detail's one frame across the bone seams) */
        float rest[RENDER_MAX_BONES][3];
        const unsigned char* arm = (const unsigned char*)model + 0x40;
        int bones = obj[0], ok = 1;
        memset(rest, 0, sizeof rest);
        for (int b = 1; b < bones && ok; b++) {
            int parent = arm[16 * b + 4];
            if (parent >= b) {
                ok = 0;
                break;
            }
            int length = (short)(arm[16 * parent] | arm[16 * parent + 1] << 8); /* (the file's value: a child sits that far back along x) */
            rest[b][0] = rest[parent][0] - (float)length, rest[b][1] = rest[parent][1], rest[b][2] = rest[parent][2];
        }
        if (ok)
            render_mesh_rest(c->mesh, (const float(*)[3])rest, bones);
    }
    if (c->mesh && pc_emissive_model_mesh)
        pc_emissive_model_mesh(c->mesh, hash, c->key);
    render_count_object_mesh_built();
    return c;
}
/* Meshes of models not drawn for a while go (their buffers may hold
 * something else by now). */
static void evict(uint32_t serial)
{
    for (int i = 0; i < cache_count;) {
        if ((uint32_t)(serial - cache[i].used) > 120) {
            render_mesh_destroy(cache[i].mesh);
            free(cache[i].sort);
            cache[i] = cache[--cache_count];
        } else
            ++i;
    }
}

/* ---- palettes: this frame's, and the frame before's for interpolation ---- */

typedef struct {
    const void *object, *model, *matrices;
    int occurrence; /* the same model drawn again in one frame */
    uint32_t serial;
    int bones;
    render_mesh mesh;
    unsigned topology;
    render_transform palette[RENDER_MAX_BONES];
    /* Held poses: the segment being blended (from `from`
     * to `palette` over `frames` game frames, `k` of them shown so far),
     * the frames the pose has been held since it last changed, the hold
     * before that change (1-3, else 0) and how many changes in a row came
     * after such a hold. */
    render_transform from[RENDER_MAX_BONES];
    int frames, k, held, last_hold, streak;
} palette_record;
#define PALETTE_RECORDS 128
static palette_record records[PALETTE_RECORDS];
static int record_count;

/* Poses held for some game frames between changes: an animation keyed (or
 * stepped by a counter) below the game's frame rate, e.g. idle breathing in
 * event scenes changes every other frame at 30 fps. Frame-to-frame blending
 * then moves in one frame and stands still the next. When the last changes
 * came after holds (1-3 frames each), the next change is spread over the
 * hold: blended from the pose shown when it arrived to the new one across
 * hold + 1 game frames (the shorter of the last two holds; one frame of
 * extra lag for those slow motions, none for anything that changes every
 * frame). A change that comes sooner starts from the pose shown at that
 * moment (no snap). Part of frame interpolation: without it (a studio
 * render, a still) each game frame shows its own pose. */
extern int pc_hw_interpolate __attribute__((weak));
/* Unchanged: the same matrices from the game (only float noise; a moving
 * camera's fixed-point rounding already counts as a change). */
static int palettes_equal(const render_transform* a, const render_transform* b, int bones)
{
    for (int i = 0; i < bones; i++)
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 3; c++)
                if (fabsf(a[i].rotation[r][c] - b[i].rotation[r][c]) > 1e-5f)
                    return 0;
            if (fabsf(a[i].translation[r] - b[i].translation[r]) > 0.01f)
                return 0;
        }
    return 1;
}
/* The record holds the previous frame's palette; `palette` is this frame's.
 * Sets what to blend from and the instance's blend mapping. */
static void hold_segment(palette_record* rec, const render_transform* palette, int bones, render_transform* from,
    render_instance* instance)
{
    int segment = rec->frames > 1 && rec->k + 1 < rec->frames;
    if (palettes_equal(rec->palette, palette, bones)) {
        rec->held++;
        if (segment) {
            /* the hold continues the blend toward the pose it reached */
            rec->k++;
            memcpy(from, rec->from, (size_t)bones * sizeof *from);
            instance->blend_offset = (float)rec->k;
            instance->blend_scale = 1.0f / (float)rec->frames;
            return;
        }
        memcpy(from, rec->palette, (size_t)bones * sizeof *from);
        rec->frames = 1;
        return;
    }
    /* A change: the pose shown at its arrival (the segment's end so far). */
    if (segment)
        render_blend_palette(rec->from, rec->palette, bones, (float)(rec->k + 1) / (float)rec->frames, from);
    else
        memcpy(from, rec->palette, (size_t)bones * sizeof *from);
    /* Holding between changes for a while (each hold 1-3 frames): spread
     * this change over the shorter of the last two holds. */
    int hold = rec->held >= 1 && rec->held <= 3 ? rec->held : 0;
    rec->streak = hold ? rec->streak + 1 : 0;
    int shorter = hold && rec->last_hold && rec->last_hold < hold ? rec->last_hold : hold;
    rec->last_hold = hold;
    rec->held = 0;
    rec->frames = &pc_hw_interpolate && pc_hw_interpolate && rec->streak >= 2 ? shorter + 1 : 1;
    rec->k = 0;
    memcpy(rec->from, from, (size_t)bones * sizeof *from);
    if (rec->frames > 1) {
        instance->blend_offset = 0;
        instance->blend_scale = 1.0f / (float)rec->frames;
    }
}

/* ---- per draw ---- */

static double camera_inverse[3][3], camera_translation[3];
static uint32_t camera_serial = ~0u;
static render_camera camera;

/* ---- the camera without the game's whole-unit arithmetic ----
 * vs_render_buildCameraViewMatrix truncates the camera's 20.12 position and look-at to whole units before it
 * normalises (the direction), keeps 4096ths in the matrix and whole units in its translation, so the view the game
 * draws with wanders a few units from frame to frame while the camera it describes moves smoothly (the camera wobble
 * of a slow pan). The build's hook (the Zig port calls pc_camera_view_built) keeps the same camera in double, from
 * the position and look-at it was built from; a reader that finds the game's matrix unchanged since takes the double
 * one (vertex_snap 0). The game's own matrix stays what the game's GTE draws with (packets, the room's groups'
 * model-view matrices); native lists take the world transforms out of those and view them through this one. */
static struct {
    short m[9];
    int t[3];
    double rotation[3][3], translation[3];
    int valid;
} float_view;
extern int pc_camera_follow_offset(const int look_at[4], float out[3]) __attribute__((weak)); /* actor_prepare.c */
int pc_float_camera(const int position[4], const int look_at[4], int roll, int far_clip,
    double rotation[3][3], double translation[3])
{
    /* The game's own delta: whole units, and a camera straight above its look-at is nudged. */
    int whole_x = (position[0] - look_at[0]) / 4096, whole_z = (look_at[2] - position[2]) / 4096;
    double d[3] = { (position[0] - look_at[0]) / 4096.0, (look_at[1] - position[1]) / 4096.0, (look_at[2] - position[2]) / 4096.0 };
    if ((whole_x | whole_z) == 0)
        d[2] = 1;
    double length = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (length < 1e-9)
        return 0;
    double f[3] = { d[0] / length, d[1] / length, d[2] / length };
    /* right = forward x up (0, 1, 0), up = right x forward */
    double rt[3] = { f[1] * 0 - f[2] * 1, f[2] * 0 - f[0] * 0, f[0] * 1 - f[1] * 0 };
    double rl = sqrt(rt[0] * rt[0] + rt[1] * rt[1] + rt[2] * rt[2]);
    if (rl < 1e-9)
        return 0;
    for (int i = 0; i < 3; i++)
        rt[i] /= rl;
    double u[3] = { rt[1] * f[2] - rt[2] * f[1], rt[2] * f[0] - rt[0] * f[2], rt[0] * f[1] - rt[1] * f[0] };
    double ul = sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    for (int i = 0; i < 3; i++)
        u[i] /= ul;
    double basis[3][3] = {
        { -rt[0], rt[1], rt[2] },
        { -u[0], u[1], u[2] },
        { -f[0], f[1], f[2] },
    };
    /* Roll (angles.vz, 4096 to the turn) with the 4608/4096 stretch across (ScaleMatrix scales the columns). */
    double angle = roll * (2.0 * 3.14159265358979323846 / 4096.0), c = cos(angle), sn = sin(angle);
    double rollm[3][3] = { { c * 4608.0 / 4096.0, -sn, 0 }, { sn * 4608.0 / 4096.0, c, 0 }, { 0, 0, 1 } };
    /* The follow camera is rigid on Ashley; he is drawn his fraction of a unit past his whole-unit position, and so is the camera
     * (the view only: the game's camera stays whole). Not under the classic setting (the hook's matrix is not read then). */
    float follow[3] = { 0, 0, 0 };
    if (!pc_vertex_snap && pc_camera_follow_offset)
        pc_camera_follow_offset(look_at, follow);
    double scale = far_clip / 4096.0, v[3][3];
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++)
            v[a][b] = rollm[a][0] * basis[0][b] + rollm[a][1] * basis[1][b] + rollm[a][2] * basis[2][b];
    for (int a = 0; a < 3; a++) {
        double t = 0;
        for (int b = 0; b < 3; b++) {
            rotation[a][b] = v[a][b] * scale;
            t += v[a][b] * (-position[b] / 4096.0 - follow[b]);
        }
        translation[a] = t * scale;
    }
    return 1;
}
void pc_camera_view_built(const int position[4], const int look_at[4], int roll, int far_clip, const void* view_matrix)
{
    const gte_matrix* view = view_matrix;
    float_view.valid = 0;
    if (!pc_float_camera(position, look_at, roll, far_clip, float_view.rotation, float_view.translation))
        return;
    memcpy(float_view.m, view->m, sizeof float_view.m);
    memcpy(float_view.t, view->t, sizeof float_view.t);
    float_view.valid = 1;
}
/* The double camera for the game's matrix `view` when it is the one the hook saw (and the classic setting is off). */
int pc_camera_float(const void* view_matrix, double rotation[3][3], double translation[3])
{
    const gte_matrix* view = view_matrix;
    if (pc_vertex_snap || !float_view.valid || memcmp(float_view.m, view->m, sizeof float_view.m)
        || memcmp(float_view.t, view->t, sizeof float_view.t))
        return 0;
    memcpy(rotation, float_view.rotation, sizeof float_view.rotation);
    memcpy(translation, float_view.translation, sizeof float_view.translation);
    return 1;
}

void pc_native_camera_lens(render_camera* camera, int focal, int centre_y)
{
    camera->h = (float)((unsigned)focal & 0xffff);
    camera->ofx = pc_gte_view_ofx();
    camera->ofy = centre_y / 65536.0f;
    camera->view_n = pc_view_n();
}

/* The right stick's free view during an action (camera_stick.c): the game composes with its own view (the matrices the world
 * transforms come out of), the view drawn is the free one; NULL when they are one. */
extern const void* pc_camera_stick_drawn_view(void) __attribute__((weak));
static int read_camera(uint32_t serial)
{
    const gte_matrix* view = (const gte_matrix*)PC_VIEW_MATRIX;
    const gte_matrix* drawn = pc_camera_stick_drawn_view ? pc_camera_stick_drawn_view() : NULL;
    if (!drawn)
        drawn = view;
    double r[3][3], exact[3][3], exact_t[3];
    for (int a = 0; a < 3; a++) {
        for (int b = 0; b < 3; b++) {
            r[a][b] = view->m[a][b] / 4096.0;
            camera.rotation[a][b] = (float)(drawn->m[a][b] / 4096.0);
        }
        camera_translation[a] = view->t[a];
        camera.translation[a] = (float)drawn->t[a];
    }
    if (pc_camera_float(drawn, exact, exact_t)) /* (r and camera_translation stay the game's: the world transforms come out of its matrices) */
        for (int a = 0; a < 3; a++) {
            for (int b = 0; b < 3; b++)
                camera.rotation[a][b] = (float)exact[a][b];
            camera.translation[a] = (float)exact_t[a];
        }
    const vs_gte_screen screen = vs_gte_screen_current();
    pc_native_camera_lens(&camera, screen.h, screen.ofy);
    double c[3][3] = {
        { r[1][1] * r[2][2] - r[1][2] * r[2][1], r[0][2] * r[2][1] - r[0][1] * r[2][2], r[0][1] * r[1][2] - r[0][2] * r[1][1] },
        { r[1][2] * r[2][0] - r[1][0] * r[2][2], r[0][0] * r[2][2] - r[0][2] * r[2][0], r[0][2] * r[1][0] - r[0][0] * r[1][2] },
        { r[1][0] * r[2][1] - r[1][1] * r[2][0], r[0][1] * r[2][0] - r[0][0] * r[2][1], r[0][0] * r[1][1] - r[0][1] * r[1][0] },
    };
    double det = r[0][0] * c[0][0] + r[0][1] * c[1][0] + r[0][2] * c[2][0];
    if (det > -1e-9 && det < 1e-9)
        return 0;
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++)
            camera_inverse[a][b] = c[a][b] / det;
    camera_serial = serial;
    return 1;
}
/* world = camera^-1 * (matrix - camera translation) */
static void world_transform(const gte_matrix* mv, render_transform* out)
{
    for (int a = 0; a < 3; a++) {
        for (int b = 0; b < 3; b++) {
            double sum = 0;
            for (int k = 0; k < 3; k++)
                sum += camera_inverse[a][k] * (mv->m[k][b] / 4096.0);
            out->rotation[a][b] = (float)sum;
        }
        double sum = 0;
        for (int k = 0; k < 3; k++)
            sum += camera_inverse[a][k] * ((double)mv->t[k] - camera_translation[k]);
        out->translation[a] = (float)sum;
    }
}
/* The palette of the model being drawn (draw_matrices; read_camera's view) in the world (render.h photo_world_pose), past the
 * whole-unit root by what the actor truly is (actor_prepare.c): how many bones of `palette` are so, the skeleton's, which for a body go on past
 * the mesh's `bones` to the hands' holds. 0 with `palette` left as it is: vertex_snap 1 draws the game's matrices as they are, as does a model
 * no operands were given for. */
static int world_pose(int bones, render_transform* palette)
{
    int base = 0;
    const staged_photo_pose* stage =
        !pc_vertex_snap && photo_pose_serial == render_frame_serial() ? find_photo_pose(draw_matrices, &base) : NULL;
    return stage && !base && stage->bones >= bones && stage->bones <= RENDER_MAX_BONES
            && photo_world_pose(photo_bones + stage->first, stage->inherited, stage->bones, &camera, stage->past, palette)
        ? stage->bones : 0;
}
/* The bones of what was drawn this frame, where they were drawn: each one's place, and its own x axis (a unit of the bone's length) in the world. */
typedef struct {
    const void* object;
    uint32_t serial;
    int bones;
    float at[RENDER_MAX_BONES][3], along[RENDER_MAX_BONES][3];
    uint32_t list; /* the instance that drew them (0: none yet), and how many of them it has */
    int instance, own;
} drawn_bones;
static drawn_bones bones_drawn[37]; /* (17 actors, 20 weapons and shields) */
/* `bones`: the mesh's; `posed`: as many as `palette` has (0: the mesh's alone), past it the hands' holds. */
static void bones_note(const void* object, int bones, int posed, const render_transform* palette)
{
    drawn_bones* d = NULL;
    for (int i = 0; i < 37 && !d; i++)
        if (bones_drawn[i].object == object)
            d = &bones_drawn[i];
    for (int i = 0; i < 37 && !d; i++)
        if (!bones_drawn[i].object || bones_drawn[i].serial != render_frame_serial())
            d = &bones_drawn[i];
    if (!d)
        return;
    d->object = object, d->serial = render_frame_serial(), d->bones = posed > bones ? posed : bones, d->own = bones, d->list = 0;
    for (int b = 0; b < d->bones; b++)
        for (int a = 0; a < 3; a++)
            d->at[b][a] = palette[b].translation[a], d->along[b][a] = palette[b].rotation[a][0];
}
/* The list instance that draws the bone `bone` of `object` this frame (0: none: a bone the body's mesh ends before). */
int pc_actor_bone_instance(const void* object, int bone, unsigned* list, int* instance)
{
    for (int i = 0; i < 37; i++)
        if (bones_drawn[i].object == object && bones_drawn[i].serial == render_frame_serial() && bones_drawn[i].list && bone >= 0 && bone < bones_drawn[i].own)
            return *list = bones_drawn[i].list, *instance = bones_drawn[i].instance, 1;
    return 0;
}
int pc_actor_bone_drawn(const void* object, int bone, float at[3], float along[3])
{
    for (int i = 0; i < 37; i++)
        if (bones_drawn[i].object == object && bones_drawn[i].serial == render_frame_serial() && bone >= 0 && bone < bones_drawn[i].bones) {
            memcpy(at, bones_drawn[i].at[bone], sizeof bones_drawn[i].at[bone]);
            memcpy(along, bones_drawn[i].along[bone], sizeof bones_drawn[i].along[bone]);
            return 1;
        }
    return 0;
}
/* For the other native submitters (effect_native.c): the game's camera this
 * frame as a render_camera, and a GTE matrix (camera-composed, as the GTE
 * uses it) as a model -> world transform. */
/* The camera inverse of the last pc_native_camera, apart from the actors' (an actor drawn between an effect's camera and its
 * points may be posed on another view: the right stick's free view, camera_stick.c). */
static double effect_inverse[3][3], effect_translation[3];
int pc_native_camera(render_camera* out)
{
    if (!read_camera(render_frame_serial()))
        return 0;
    memcpy(effect_inverse, camera_inverse, sizeof effect_inverse);
    memcpy(effect_translation, camera_translation, sizeof effect_translation);
    *out = camera;
    return 1;
}
void pc_native_world_transform(const void* matrix, render_transform* out)
{
    const gte_matrix* mv = matrix;
    for (int a = 0; a < 3; a++) {
        for (int b = 0; b < 3; b++) {
            double sum = 0;
            for (int k = 0; k < 3; k++)
                sum += effect_inverse[a][k] * (mv->m[k][b] / 4096.0);
            out->rotation[a][b] = (float)sum;
        }
        double sum = 0;
        for (int k = 0; k < 3; k++)
            sum += effect_inverse[a][k] * ((double)mv->t[k] - effect_translation[k]);
        out->translation[a] = (float)sum;
    }
}
/* Whether a view is the game's camera itself (the effects drawn in the world); else it is an actor's matrix (the effects attached to one). */
int pc_native_view_is_camera(const vs_gte_view* view)
{
    const gte_matrix* game = (const gte_matrix*)PC_VIEW_MATRIX;
    for (int a = 0; a < 3; a++) {
        if (view->t[a] != game->t[a])
            return 0;
        for (int b = 0; b < 3; b++)
            if (view->rot[a][b] != game->m[a][b])
                return 0;
    }
    return 1;
}
/* A view-space point (GTE units) in world space, with the camera of the last
 * pc_native_camera. */
void pc_native_world_point(const double view[3], float out[3])
{
    for (int a = 0; a < 3; a++) {
        double sum = 0;
        for (int k = 0; k < 3; k++)
            sum += effect_inverse[a][k] * (view[k] - effect_translation[k]);
        out[a] = (float)sum;
    }
}
/* The linear part of that map: the camera's inverse rotation (a view-space direction in GTE units to a world direction). */
void pc_native_world_basis(double out[3][3])
{
    for (int a = 0; a < 3; a++)
        for (int k = 0; k < 3; k++)
            out[a][k] = effect_inverse[a][k];
}
/* The list being filled: a model drawn again right after itself in the same
 * frame with the same matrices joins the same list, so the PS1 order
 * interleaves both draws as the ordering table does. (The game's rim light,
 * a second offset copy of a body, is not drawn: actor_rim.h.) */
#define GROUP_INSTANCES 8
#define GROUP_POLYGONS 8192
static struct {
    const void *object, *matrices;
    uint32_t serial, list;
    const unsigned* ot; /* the ordering table pointer of the first draw */
    int instances, count;
    uint64_t keys[GROUP_POLYGONS];
} group;
static uint32_t entries[GROUP_POLYGONS];
/* This draw's semi-transparent polygons: bucket << 32 | instance << 16 | record order. */
static uint64_t translucent_keys[GROUP_POLYGONS];
static int translucent_count;
static int draw_bucket; /* the farthest bucket any polygon of this draw sorts into */

static int compare_keys(const void* a, const void* b)
{
    uint64_t x = *(const uint64_t*)a, y = *(const uint64_t*)b;
    return x < y ? 1 : x > y ? -1 : 0; /* larger first */
}
/* The polygon's depth as its builder sorts it (quads (SZ0..3) >> 4,
 * triangles AVSZ3). */
static int polygon_depth(const pc_nm_sort* s, const unsigned* depths, int zsf3)
{
    unsigned sum = depths[s->vertex[0]] + depths[s->vertex[1]] + depths[s->vertex[2]];
    return s->quad ? (int)((sum + depths[s->vertex[3]]) >> 4) : (int)(((long long)zsf3 * sum) >> 12);
}
/* The builders' back-face test: NCLIP of the first triangle's projected
 * positions <= 0 culls (double-sided records excepted). */
static int facing_away(const pc_nm_sort* s, const unsigned* xy)
{
    long long x0 = (short)xy[s->vertex[0]], y0 = (short)(xy[s->vertex[0]] >> 16);
    long long x1 = (short)xy[s->vertex[1]], y1 = (short)(xy[s->vertex[1]] >> 16);
    long long x2 = (short)xy[s->vertex[2]], y2 = (short)(xy[s->vertex[2]] >> 16);
    return (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0) <= 0;
}
/* The model's vertices as drawn, unrounded: x / z, y / z and z before the camera. */
static int exact_vertices(const void* object, const void* model, const render_transform* palette, int bones, double (*out)[3])
{
    const unsigned group_count = ((const unsigned char*)object)[1];
    const unsigned* groups = (const unsigned*)((const char*)model + *(const unsigned*)((const char*)model + 0x34));
    const short* vertices = (const short*)((const char*)model + *(const unsigned*)((const char*)model + 0x38));
    unsigned cursor = 0;
    for (unsigned g = 0; g < group_count; g++) {
        const unsigned end = groups[g] >> 16, bone = groups[g] & 0xffff;
        if (end < cursor || end > 768 || (int)bone >= bones)
            return 0;
        for (const render_transform* t = &palette[bone]; cursor < end; cursor++) {
            const short* v = vertices + cursor * 4;
            double w[3], q[3];
            for (int a = 0; a < 3; a++)
                w[a] = (double)t->translation[a] + (double)t->rotation[a][0] * v[0] + (double)t->rotation[a][1] * v[1]
                     + (double)t->rotation[a][2] * v[2];
            for (int a = 0; a < 3; a++)
                q[a] = camera.translation[a] + camera.rotation[a][0] * w[0] + camera.rotation[a][1] * w[1] + camera.rotation[a][2] * w[2];
            out[cursor][0] = q[0] / q[2], out[cursor][1] = q[1] / q[2], out[cursor][2] = q[2];
        }
    }
    return 1;
}
/* A see-through polygon facing away in whole pixels that one of its triangles does not where it is drawn: a sliver, kept as the shader keeps an
 * opaque one (render.c objects_main). */
static int faces_exactly(const pc_nm_sort* s, const double (*v)[3])
{
    static const unsigned char corner[2][3] = { { 0, 1, 2 }, { 1, 3, 2 } };
    for (int i = 0; i < (s->quad ? 4 : 3); i++)
        if (!(v[s->vertex[i]][2] > 0))
            return 0;
    for (int t = 0; t < (s->quad ? 2 : 1); t++) {
        const double *a = v[s->vertex[corner[t][0]]], *b = v[s->vertex[corner[t][1]]], *c = v[s->vertex[corner[t][2]]];
        if ((b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]) > 0)
            return 1;
    }
    return 0;
}
/* The pose state of the actors drawn (native_model.h pc_nm_actor_pose): the newest draw of each mesh, read from the actor's record by its names. The model studio's parity
 * dump writes it beside the renderer's input (rood_studio_smoke compares it with the animation player's); a game draw does not use it. */
static struct {
    render_mesh mesh;
    int weapon; /* 1: `weapon` is the state, else `state` */
    pc_nm_actor_pose state;
    pc_nm_weapon_pose weapon_state;
} drawn_pose[8];
static int drawn_pose_next;
static void note_pose(render_mesh mesh, const void* object)
{
    pc_nm_actor_pose state;
    pc_nm_weapon_pose weapon;
    int is_weapon = 0;
    if (pc_actor_pose_state && pc_actor_pose_state(object, &state))
        ;
    else if (pc_weapon_pose_state && pc_weapon_pose_state(object, &weapon))
        is_weapon = 1;
    else
        return;
    int at = -1;
    for (int i = 0; i < 8 && at < 0; i++)
        if (drawn_pose[i].mesh == mesh)
            at = i;
    if (at < 0)
        at = drawn_pose_next++ & 7;
    drawn_pose[at].mesh = mesh, drawn_pose[at].weapon = is_weapon;
    if (is_weapon)
        drawn_pose[at].weapon_state = weapon;
    else
        drawn_pose[at].state = state;
}
int pc_actor_native_pose(unsigned mesh, pc_nm_actor_pose* state)
{
    for (int i = 0; i < 8; i++)
        if (drawn_pose[i].mesh == mesh && mesh && !drawn_pose[i].weapon) {
            *state = drawn_pose[i].state;
            return 1;
        }
    return 0;
}
/* The pose state of a mesh's newest draw into `path` (binary: "POSE", the bone count, the turns, the scale keys, then the actor's scale and three turns; a weapon's, in
 * `path`.weapon: "WPOS" and the pc_nm_weapon_pose as it stands). */
int pc_actor_native_pose_dump(unsigned mesh, const char* path)
{
    pc_nm_actor_pose s;
    for (int i = 0; i < 8; i++)
        if (drawn_pose[i].mesh == mesh && mesh && drawn_pose[i].weapon) {
            char weapon_path[1100];
            snprintf(weapon_path, sizeof weapon_path, "%s.weapon", path);
            FILE* f = fopen(weapon_path, "wb");
            if (!f)
                return -1;
            int magic = 0x534f5057;
            fwrite(&magic, sizeof magic, 1, f);
            fwrite(&drawn_pose[i].weapon_state, sizeof drawn_pose[i].weapon_state, 1, f);
            fclose(f);
            return 0;
        }
    if (!pc_actor_native_pose(mesh, &s))
        return -1;
    FILE* f = fopen(path, "wb");
    if (!f)
        return -1;
    int head[2] = { 0x45534f50, s.bones };
    int tail[4] = { s.actor_scale, s.rotation_x, s.facing, s.rotation_z };
    fwrite(head, sizeof head, 1, f);
    fwrite(s.turns, sizeof s.turns[0], (size_t)s.bones, f);
    fwrite(s.scale_keys, sizeof s.scale_keys[0], (size_t)s.bones, f);
    fwrite(tail, sizeof tail, 1, f);
    fclose(f);
    return 0;
}
/* The model studio's framing (studio.h): the world-space box of every model drawn while it is on (the studio hides the
 * rest), from the vertices and the palette this draw uses. */
static struct {
    int on, count;
    float lo[3], hi[3];
    int meshes; /* the meshes drawn since the reset (the texel locator reads their poses): handle and content key */
    render_mesh mesh[16];
    uint64_t key[16];
} studio_bounds;
void pc_studio_bounds_reset(void)
{
    studio_bounds.on = 1;
    studio_bounds.count = 0;
    studio_bounds.meshes = 0;
}
void pc_studio_bounds_stop(void) { studio_bounds.on = 0; }
/* rood-studio: the box and meshes of what the app drew (the game's draws measure them as they go). */
void pc_studio_bounds_set(const float lo[3], const float hi[3], const unsigned* meshes, const unsigned long long* keys, int count)
{
    memcpy(studio_bounds.lo, lo, sizeof studio_bounds.lo);
    memcpy(studio_bounds.hi, hi, sizeof studio_bounds.hi);
    studio_bounds.count = 100;
    studio_bounds.meshes = count > 16 ? 16 : count;
    for (int i = 0; i < studio_bounds.meshes; i++)
        studio_bounds.mesh[i] = meshes[i], studio_bounds.key[i] = keys[i];
}
int pc_studio_bounds_get(float lo[3], float hi[3])
{
    if (!studio_bounds.count)
        return 0;
    memcpy(lo, studio_bounds.lo, sizeof studio_bounds.lo);
    memcpy(hi, studio_bounds.hi, sizeof studio_bounds.hi);
    return studio_bounds.count;
}
int pc_studio_meshes(unsigned* mesh, unsigned long long* key, int max)
{
    int n = studio_bounds.meshes < max ? studio_bounds.meshes : max;
    for (int i = 0; i < n; i++)
        mesh[i] = studio_bounds.mesh[i], key[i] = studio_bounds.key[i];
    return n;
}
static void studio_bounds_add(const void* object, const void* model, const render_transform* palette, int bones)
{
    const unsigned char* obj = object;
    unsigned group_count = obj[1];
    const unsigned* groups = (const unsigned*)((const char*)model + *(const unsigned*)((const char*)model + 0x34));
    const short* vertices = (const short*)((const char*)model + *(const unsigned*)((const char*)model + 0x38));
    unsigned cursor = 0;
    for (unsigned g = 0; g < group_count; g++) {
        unsigned end = groups[g] >> 16, bone = groups[g] & 0xffff;
        if (end < cursor || end > 768 || (int)bone >= bones)
            return;
        const render_transform* t = &palette[bone];
        for (; cursor < end; cursor++) {
            const short* v = vertices + cursor * 4;
            for (int a = 0; a < 3; a++) {
                float w = t->translation[a] + t->rotation[a][0] * v[0] + t->rotation[a][1] * v[1] + t->rotation[a][2] * v[2];
                if (!studio_bounds.count || w < studio_bounds.lo[a])
                    studio_bounds.lo[a] = w;
                if (!studio_bounds.count || w > studio_bounds.hi[a])
                    studio_bounds.hi[a] = w;
            }
            studio_bounds.count++;
        }
    }
}
/* Keep the entire projection stream, including vertices no face references. */
static int photo_model_vertices(const void* object, const void* model, int bones,
    photo_model_vertex out[768])
{
    const unsigned char* header = model;
    unsigned group_count = ((const unsigned char*)object)[1];
    const unsigned* groups = (const unsigned*)(header + *(const unsigned*)(header + 0x34));
    const short* vertices = (const short*)(header + *(const unsigned*)(header + 0x38));
    unsigned cursor = 0;
    for (unsigned g = 0; g < group_count; ++g) {
        unsigned end = groups[g] >> 16, bone = groups[g] & 0xffff;
        if (end < cursor || end > 768 || bone >= (unsigned)bones)
            return 0;
        for (; cursor < end; ++cursor) {
            const short* vertex = vertices + cursor * 4;
            out[cursor] = (photo_model_vertex){{vertex[0], vertex[1], vertex[2]}, bone};
        }
    }
    return (int)cursor;
}
static int model_blend(int kind, const void* object)
{
    int blend = 0;
    if (GROUPS(kind)) {
        unsigned mode = ((const unsigned char*)object)[9] & 0xf;
        blend = !mode ? 0 : mode < 7 ? RENDER_BLEND(2) : RENDER_BLEND(1);
    }
    return blend;
}

extern int pc_image_twin_for(int page_x, int page_y, const int box[4], int place[4]) __attribute__((weak)); /* boot_sdk.c */
/* vs_actors_placeGimmick names its draws (a room's chest or lever, with no actor): the one take whose texels no image holds yet. */
static int gimmick_drawing __attribute__((section(".data.rood_host")));
void pc_object_native_gimmick(int on)
{
    gimmick_drawing = on;
}
/* Where the gimmick drawn next is, in the world: a carried one between the hands as drawn (vs_actors_placeGimmick). */
static float gimmick_at[3] __attribute__((section(".data.rood_host")));
static int gimmick_held __attribute__((section(".data.rood_host")));
void pc_object_native_at(const float at[3])
{
    gimmick_held = at != NULL;
    if (at)
        memcpy(gimmick_at, at, sizeof gimmick_at);
}
extern int pc_image_twin_own(int image, int place[4]) __attribute__((weak)); /* boot_sdk.c */
/* actor_prepare.c names the unplaced texture the body it draws now reads (a record with no texture slot: images.h pc_image_unplaced_*),
 * 0 after: its meshes read that image's twin, not the slot its page word names (another's). */
static int unplaced_drawing __attribute__((section(".data.rood_host")));
void pc_object_native_image(int image)
{
    unplaced_drawing = image;
}
extern const char* pc_image_twin_failed(void) __attribute__((weak));               /* boot_sdk.c */
extern void pc_image_twin_fault(const char* what, const char* name) __attribute__((weak)); /* boot_sdk.c */
/* The twin faults said (actor_twin): a record's object, its texture word, whether it drew unplaced and the cause (a hash of its words),
 * once each (not every frame). Host state. */
enum { TWIN_FAULTS_SAID = 64 };
static struct {
    uintptr_t object;
    unsigned texture;
    int unplaced;
    unsigned cause;
} twin_faults_said[TWIN_FAULTS_SAID] __attribute__((section(".data.rood_host")));
static int twin_faults_said_count __attribute__((section(".data.rood_host")));
static void actor_twin_fault(const model_mesh* c, unsigned texture, const void* object, int kind, const char* why)
{
    unsigned cause = 2166136261u;
    for (const char* p = why; *p; ++p)
        cause = (cause ^ (unsigned char)*p) * 16777619u;
    int n = twin_faults_said_count < TWIN_FAULTS_SAID ? twin_faults_said_count : TWIN_FAULTS_SAID;
    for (int k = 0; k < n; ++k)
        if (twin_faults_said[k].object == (uintptr_t)object && twin_faults_said[k].texture == texture
            && twin_faults_said[k].unplaced == unplaced_drawing && twin_faults_said[k].cause == cause)
            return;
    if (twin_faults_said_count < TWIN_FAULTS_SAID)
        twin_faults_said[twin_faults_said_count] = (__typeof__(twin_faults_said[0])) { (uintptr_t)object, texture, unplaced_drawing, cause };
    ++twin_faults_said_count; /* (past the table every fault counts again: a full table means a broken game already) */
    char what[112], name[112];
    snprintf(what, sizeof what, "an actor mesh with no twin, drawn from the space: %s", why);
    snprintf(name, sizeof name, "actor %d kind %d%s, texels %d,%d-%d,%d of page (%d, %d), word %#x", pc_dev_actor_of ? pc_dev_actor_of(object) : 0,
        kind, unplaced_drawing ? " (unplaced)" : "", c->uv_box[0], c->uv_box[1], c->uv_box[2], c->uv_box[3], pc_tex_page_x(texture & 0xffff),
        pc_tex_page_y(texture & 0xffff), texture);
    pc_image_twin_fault(what, name);
}
/* The twin image an instance reads (S2, pc/docs/plans/2026-12-29-actors-by-image-handle.md): the model's or weapon's image whose place holds
 * its mesh's texels (the slot they lie in, whatever list the instance is in: the actors', the photo mode's rejected), found by the place
 * the texture word and the mesh's box name, and the image's offset in its page (temporary: S3 and S4 move the keys to the image's
 * coordinates and S6 deletes it); or, for a mesh whose texels run past its image's head or foot (zone 63's shade), the image's column
 * of its whole page, the rows around it the space's (boot_sdk.c). Every polygon's box lies in the twin, so no texel of a draw falls outside it (native_frag.glsl
 * list_texel). A body whose texture is unplaced (no slot: pc_object_native_image) reads its own image's twin, its texture coordinates the
 * image's own. A room gimmick's mesh (named by vs_actors_placeGimmick: page 0x11, no image of its own until S5) reads the space, counted
 * as unowned.
 * Any other mesh with no twin (no image holds its texels, its unplaced image is gone or smaller than its box, every twin is taken, or
 * its image is larger than a twin) is a fault (pc_image_twin_fault: counted once per record, texture word and cause, fatal in a
 * test run), and in a player's game it is drawn as before S2, from the texture space (twin 0): the page its texture word names, which
 * still holds the image's texels until S6 takes the space away (then this fault is where the game stops, if anywhere). An unplaced body
 * drawn so reads slot 0's page, the one its page word names (another's texels and its palettes at its own depth): what the original
 * drew for an actor with no slot left, and main before S2. */
static void actor_twin(render_instance* instance, const model_mesh* c, unsigned texture, const void* object, int kind)
{
    instance->twin = 0;
    if (!pc_image_twin_for || c->uv_box[0] > c->uv_box[2])
        return;
    int place[4], id = unplaced_drawing && pc_image_twin_own ? pc_image_twin_own(unplaced_drawing, place)
                                         : pc_image_twin_for(pc_tex_page_x(texture & 0xffff), pc_tex_page_y(texture & 0xffff), c->uv_box, place);
    const char* why = id || !pc_image_twin_failed ? NULL : pc_image_twin_failed();
    if (id && unplaced_drawing && (c->uv_box[0] < 0 || c->uv_box[1] < 0 || c->uv_box[2] >= place[2] || c->uv_box[3] >= place[3]))
        id = 0, why = "its box lies past its unplaced image"; /* (its own image is the one it may read) */
    if (!id) {
        if (!gimmick_drawing && pc_image_twin_fault)
            actor_twin_fault(c, texture, object, kind, why ? why : "(none)");
        return;
    }
    instance->twin = (uint16_t)id;
    for (int k = 0; k < 4; ++k)
        instance->twin_place[k] = (int16_t)place[k];
    instance->twin_page = unplaced_drawing ? 0xffffu : (uint16_t)(texture & 0xffff);
}
static void actor_material(render_instance* instance, const model_mesh* c, const void* object,
    const render_transform* palette, const render_transform* previous, int kind, int blend, unsigned color,
    unsigned texture)
{
    instance->mesh = c->mesh;
    instance->palette = palette;
    instance->previous = previous;
    instance->bones = c->bones;
    /* Flat models take the model's colour; a blended coloured model takes
     * the tint on every vertex. */
    int flat = !COLORED(kind) || blend;
    instance->override = RENDER_OVERRIDE_TEXTURE | (flat ? RENDER_OVERRIDE_COLOR : 0);
    instance->color[0] = color & 0xff;
    instance->color[1] = (color >> 8) & 0xff;
    instance->color[2] = (color >> 16) & 0xff;
    instance->tpage = (uint16_t)(texture & 0xffff);
    instance->clut = (uint16_t)(texture >> 16);
    instance->blend = blend;
    instance->owner = (uint32_t)(uintptr_t)object;
    actor_twin(instance, c, texture, object, kind);
}

static void add_actor_pose(uint32_t list, const render_instance* instance, int in_world, int shift, const void* object, const void* model)
{
    int bones = instance->bones;
    uint32_t serial = render_frame_serial();
    photo_projection projection = {
        .camera = *(const gte_matrix*)PC_VIEW_MATRIX,
        .screen = vs_gte_screen_current(),
        .narrowing = pc_gte_anchored > 0 && pc_widescreen_layout != 0 ? 0 : pc_view_n(),
    };
    projection.centre_x = pc_widescreen_layout == 0 ? projection.screen.ofx : (PC_VIEW_BASE_W / 2) * 65536;
    photo_model_vertex vertices[768];
    int vertex_count = photo_model_vertices(object, model, bones, vertices);
    const photo_bone_pose* pose = NULL;
    int inherited = 0, base_bone = 0;
    const staged_photo_pose* stage = serial == photo_pose_serial ? find_photo_pose(last_matrices, &base_bone) : NULL;
    if (stage && base_bone == 0 && stage->bones >= bones) {
        pose = photo_bones + stage->first;
        inherited = stage->inherited;
        if (pc_photo_actor_view) {
            pc_photo_actor_view(projection.eye, projection.angles);
            projection.has_pose_view = 1;
        }
    }
    int slot = pc_dev_actor_body_of ? pc_dev_actor_body_of(object) : -1;
    int attachment = slot < 0 && pc_dev_actor_gear_of;
    if (attachment)
        slot = pc_dev_actor_gear_of(object);
    render_list_add_actor(list, instance, shift, &projection, last_matrices, vertices, vertex_count,
        pose, inherited, in_world, slot, attachment);
}

/* The bodies drawn although they lie behind the game's own eye, this frame: the game leaves out what they hold with them. */
static struct {
    const void* object[17];
    int count;
    uint32_t serial;
} past_game;
int pc_actor_drawn_past_game(const void* actor)
{
    for (int i = 0; i < past_game.count && past_game.serial == render_frame_serial(); i++)
        if (past_game.object[i] == actor)
            return 1;
    return 0;
}
static const unsigned* drawn_projection(const void* object, const void* model, int* in_front);
static int counted_take(int kind, const unsigned* xy, const void* object, const void* model, const void* color, unsigned texture);
void pc_photo_actor_rejected(int kind, const void* object, const void* model, const void* color,
    unsigned texture)
{
    if (!pc_hw_active || object != last_object || model != last_model || !last_matrices)
        return;
    int in_front = 0;
    const unsigned* drawn = drawn_projection(object, model, &in_front);
    if (drawn && in_front) { /* behind the game's own eye only: the view drawn shows it */
        if (past_game.serial != render_frame_serial())
            past_game.count = 0, past_game.serial = render_frame_serial();
        if (past_game.count < (int)(sizeof past_game.object / sizeof *past_game.object))
            past_game.object[past_game.count++] = object;
        counted_take(kind, drawn, object, model, color, texture);
        return;
    }
    uint32_t serial = render_frame_serial();
    model_mesh* mesh = mesh_for(object, model, kind, serial);
    if (!mesh || !mesh->mesh || !mesh->bones || !read_camera(serial))
        return;
    uint32_t list = render_list_rejected_actors(&camera);
    if (!list)
        return;
    render_transform palette[RENDER_MAX_BONES];
    for (int i = 0; i < mesh->bones; ++i)
        world_transform(&draw_matrices[i], &palette[i]);
    const int in_world = world_pose(mesh->bones, palette);

    unsigned rgb = 0x808080;
    if (color && kind != PHOTO_ACTOR_COLORED)
        memcpy(&rgb, color, 3);
    render_instance instance = {0};
    actor_material(&instance, mesh, object, palette, NULL, kind, model_blend(kind, object), rgb, texture);
    add_actor_pose(list, &instance, in_world, 0, object, model);
}

void pc_photo_actor_rejected_flat(int overrides, const void* object, const void* model, const void* color,
    unsigned texture)
{
    pc_photo_actor_rejected(overrides ? PHOTO_ACTOR_FLAT_OVERRIDES : PHOTO_ACTOR_FLAT, object, model, color, texture);
}

void pc_photo_actor_rejected_colored(int overrides, const void* object, const void* model, const void* color,
    unsigned texture)
{
    pc_photo_actor_rejected(overrides ? PHOTO_ACTOR_COLORED_OVERRIDES : PHOTO_ACTOR_COLORED, object, model, color, texture);
}

/* ---- each actor's body as last drawn (dev_state.h pc_dev_actor_body: the depth of field's focus on a character) ---- */
#define BODY_SLOTS 17
typedef struct {
    const void* model; /* the skeleton its head was chosen on */
    int bones, points;
    unsigned long long head_mask;
    uint32_t serial; /* render_frame_serial of the draw */
    float head[3], point[PC_DEV_BODY_POINTS][3];
} body_record;
static body_record bodies[BODY_SLOTS];
static uint32_t body_latest;
static volatile int body_writing; /* odd while a record is written (the present may read from another thread) */

static void body_note(int slot, const void* model, const model_mesh* c, const render_transform* palette, uint32_t serial)
{
    struct pc_dev_actor actors[BODY_SLOTS];
    int n = pc_dev_actors ? pc_dev_actors(actors, BODY_SLOTS) : 0;
    const float* feet = NULL;
    for (int i = 0; i < n; i++)
        if (actors[i].slot == slot)
            feet = actors[i].pos;
    if (!feet || c->bones < 2)
        return;
    int count = c->bones < PC_DEV_BODY_POINTS ? c->bones : PC_DEV_BODY_POINTS;
    float mid[PC_DEV_BODY_POINTS][3];
    int top = -1;
    for (int b = 0; b < count; b++) {
        for (int k = 0; k < 3; k++)
            mid[b][k] = !c->has[b] ? NAN
                : palette[b].rotation[k][0] * c->centre[b][0] + palette[b].rotation[k][1] * c->centre[b][1]
                    + palette[b].rotation[k][2] * c->centre[b][2] + palette[b].translation[k] - feet[k];
        if (c->has[b] && (top < 0 || mid[b][1] < mid[top][1]))
            top = b;
    }
    if (top < 0)
        return;
    __atomic_add_fetch(&body_writing, 1, __ATOMIC_ACQ_REL);
    body_record* r = &bodies[slot];
    if (r->model != model || r->bones != count || !r->head_mask) {
        r->head_mask = 0;
        for (int b = 0; b < count; b++)
            if (c->has[b] && mid[b][1] <= mid[top][1] + PC_DEV_BODY_HEAD)
                r->head_mask |= 1ull << b;
        r->model = model, r->bones = count;
    }
    float head[3] = { 0, 0, 0 };
    int in_head = 0;
    r->points = 0;
    for (int b = 0; b < count; b++) {
        if (!c->has[b])
            continue;
        memcpy(r->point[r->points++], mid[b], sizeof mid[b]);
        if (r->head_mask >> b & 1) {
            for (int k = 0; k < 3; k++)
                head[k] += mid[b][k];
            in_head++;
        }
    }
    for (int k = 0; k < 3; k++)
        r->head[k] = in_head ? head[k] / (float)in_head : mid[top][k];
    r->serial = serial;
    body_latest = serial;
    __atomic_add_fetch(&body_writing, 1, __ATOMIC_ACQ_REL);
}

int pc_dev_actor_body(int slot, struct pc_dev_body* out)
{
    if (slot < 0 || slot >= BODY_SLOTS)
        return 0;
    for (int tries = 0; tries < 4; tries++) {
        int before = __atomic_load_n(&body_writing, __ATOMIC_ACQUIRE);
        if (before & 1)
            continue;
        const body_record* r = &bodies[slot];
        /* drawn lately: within a few frames of the newest body drawn (a held photo keeps them all) */
        int ok = r->points > 0 && (uint32_t)(body_latest - r->serial) <= 4;
        if (ok) {
            out->points = r->points;
            memcpy(out->head, r->head, sizeof out->head);
            memcpy(out->point, r->point, (size_t)r->points * sizeof out->point[0]);
        }
        if (__atomic_load_n(&body_writing, __ATOMIC_ACQUIRE) == before)
            return ok;
    }
    return 0;
}

/* The setting santa_hats: the model's hat as instances of its own list, behind the head bone's matrix (santa_hat.c). `body`: the model's
 * instance as it was added (its palettes, blend and interpolation). The polygons sort with the model's by their depth, most of a head nearer,
 * so hair that reaches through the hat stays under it (twice that on the side towards the camera, where a tuft may stand before it); the white trim a little nearer still than the cone it goes around. */
static void add_hat(uint32_t list, const render_instance* body, const void* object, const void* model, unsigned color, int shift, int painter)
{
    pc_santa_hat hat;
    if (!&pc_santa_hats || !pc_santa_hats || !pc_santa_hat_fit || !pc_dev_actor_body_of || pc_dev_actor_body_of(object) < 0)
        return;
    if (!pc_santa_hat_fit(model, object, &hat) || hat.bone >= body->bones)
        return;
    const pc_santa_hat_part* parts = pc_santa_hat_parts(body->blend != 0);
    const gte_matrix* view = &draw_matrices[hat.bone];
    double reach = sqrt((double)view->m[0][0] * view->m[0][0] + (double)view->m[1][0] * view->m[1][0] + (double)view->m[2][0] * view->m[2][0]) / 4096;
    int nearer = (int)(hat.scale[0] * reach * 0.9 / 4), trim = 2 + nearer / 4;
    float middle = view->t[2] + (view->m[2][0] * hat.origin[0] + view->m[2][1] * hat.origin[1] + view->m[2][2] * hat.origin[2]) / 4096.0f;
    render_transform now, was;
    pc_santa_hat_place(&hat, &body->palette[hat.bone], &now);
    if (body->previous)
        pc_santa_hat_place(&hat, &body->previous[hat.bone], &was);
    for (int i = 0; i < PC_SANTA_HAT_PARTS; i++) {
        const pc_santa_hat_part* part = &parts[i];
        if (!part->polygons || group.count + part->polygons > GROUP_POLYGONS || translucent_count + part->polygons > GROUP_POLYGONS)
            continue;
        render_instance instance;
        memset(&instance, 0, sizeof instance);
        instance.mesh = part->mesh;
        instance.palette = &now;
        instance.previous = body->previous ? &was : NULL;
        instance.bones = 1;
        instance.blend_offset = body->blend_offset, instance.blend_scale = body->blend_scale;
        instance.owner = body->owner;
        instance.override = RENDER_OVERRIDE_TINT;
        for (int k = 0; k < 3; k++)
            instance.color[k] = (uint8_t)(color >> (8 * k));
        if (body->blend) { /* the polygons are semi-transparent themselves: the page names the mode */
            instance.override |= RENDER_OVERRIDE_TEXTURE;
            instance.tpage = (uint16_t)((body->blend - 1) << 5);
        }
        render_list_add(list, &instance);
        int index = group.instances++;
        for (int p = 0; p < part->polygons; p++) {
            float depth = 0;
            for (int c = 0; c < 4; c++) {
                float at[3];
                pc_santa_hat_point(&hat, part->corner[p][c], at);
                depth += view->t[2] + (view->m[2][0] * at[0] + view->m[2][1] * at[1] + view->m[2][2] * at[2]) / 4096.0f;
            }
            int bucket = (int)(depth / 16) - nearer - (i >= PC_SANTA_HAT_PARTS / 2 ? trim : 0);
            if (depth / 4 < middle) /* the side towards the camera: over a tuft that stands up in front of it too */
                bucket -= nearer;
            if (bucket >= 0x7c0)
                continue;
            bucket = bucket < 0 ? 0 : bucket; /* right before the camera, as the body's own polygons */
            draw_bucket = bucket > draw_bucket ? bucket : draw_bucket;
            uint64_t entry = ((uint64_t)(uint32_t)index << 16) | (uint32_t)p;
            if (body->blend)
                translucent_keys[translucent_count++] = ((uint64_t)(uint32_t)bucket << 32) | entry;
            else if (painter)
                group.keys[group.count++] = ((uint64_t)(uint32_t)(bucket + shift + 0x10000) << 32) | entry;
        }
    }
}

/* Returns the list the model went into (0: it stays packets). */
static uint32_t submit(int kind, const void* object, const void* model, unsigned color, unsigned texture,
    const unsigned* xy, const unsigned* depths, const unsigned* ot)
{
    uint32_t serial = render_frame_serial();
    static uint32_t evicted = ~0u;
    if (evicted != serial) {
        evict(serial);
        evicted = serial;
    }
    translucent_count = 0;
    draw_bucket = -1;
    /* The grouped builders blend the whole model when object byte 9 selects
     * a mode (1-6 B-F, 7 and up B+F). */
    int blend = model_blend(kind, object);
    model_mesh* c = mesh_for(object, model, kind, serial);
    if (!c || !c->mesh || !c->bones)
        return 0;
    if (pc_inspect_model_actor)
        pc_inspect_model_actor(c->mesh, pc_dev_actor_of ? pc_dev_actor_of(object) : -1);
    note_pose(c->mesh, object);
    /* The camera may change between the room and the models (the free
     * camera, cutscenes): read it for every draw. */
    if (!read_camera(serial))
        return 0;
    int painter = pc_native_actor_order && c->sort && c->polygons <= 0xffff;
    int merge = painter && group.list && group.object == object && group.matrices == last_matrices
        && group.serial == serial && group.instances < GROUP_INSTANCES && group.count + c->polygons <= GROUP_POLYGONS
        && render_list_objects(group.list) == 1;
    uint32_t list = merge ? group.list : 0;
    if (!list) {
        render_rules rules;
        memset(&rules, 0, sizeof rules);
        rules.far_bucket = 0x7c0;
        rules.lod_bucket = 0x7fffffff;
        rules.objects = 1;
        /* The live free camera: no ordering-table far limit (the renderer
         * clips at its own planes). */
        if (pc_live_camera_active && pc_live_camera_active())
            rules.far_bucket = 1 << 20;
        rules.zsf3 = vs_gte_screen_current().zsf3;
        list = render_list_begin(RENDER_LIST_ACTOR, &camera, &rules);
        if (!list)
            return 0;
        if (texture_steps.frame == serial && texture_steps.count) {
            render_texture_motion parts[RENDER_ACTOR_TEXTURE_PARTS];
            int count = 0;
            for (int i = 0; i < texture_steps.count && count < RENDER_ACTOR_TEXTURE_PARTS; i++)
                if (texture_steps.actor[i] == object)
                    parts[count++] = texture_steps.motion[i];
            render_list_texture_motion(list, parts, count);
        }
        group.object = object, group.matrices = last_matrices;
        group.serial = serial, group.list = list, group.ot = ot;
        group.instances = group.count = 0;
    }
    render_transform palette[RENDER_MAX_BONES];
    for (int b = 0; b < c->bones; b++)
        world_transform(&draw_matrices[b], &palette[b]);
    const int in_world = world_pose(c->bones, palette);
    for (int b = 0; gimmick_held && !pc_vertex_snap && b < c->bones; b++)
        memcpy(palette[b].translation, gimmick_at, sizeof gimmick_at);
    bones_note(object, c->bones, in_world, palette);
    /* Each actor's body as drawn (before a hidden head collapses): the depth of field's focus on a character. */
    if (pc_dev_actor_body_of) {
        int slot = pc_dev_actor_body_of(object);
        if (slot >= 0 && slot < BODY_SLOTS)
            body_note(slot, model, c, palette, serial);
    }
    /* The eye view (camera_stick.c): the middle of each of Ashley's body's bones' vertices each game frame (his head's
     * place; a bone with none: NAN), and his head hidden from the view drawn while it is (collapsed to its joint). */
    if (pc_camera_eye_pose && pc_dev_actor_of && c->bones >= 8 && pc_dev_actor_of(object) == 0) {
        float middles[RENDER_MAX_BONES * 3];
        for (int b = 0; b < c->bones; b++)
            for (int k = 0; k < 3; k++) {
                const render_transform* x = &palette[b];
                middles[b * 3 + k] = !c->has[b] ? NAN
                    : x->rotation[k][0] * c->centre[b][0] + x->rotation[k][1] * c->centre[b][1]
                        + x->rotation[k][2] * c->centre[b][2] + x->translation[k];
            }
        unsigned long long hide = pc_camera_eye_pose(middles, c->bones);
        for (int b = 0; b < c->bones && hide; b++)
            if (hide >> b & 1)
                memset(palette[b].rotation, 0, sizeof palette[b].rotation);
    }
    if (studio_bounds.on)
    {
        studio_bounds_add(object, model, palette, c->bones);
        int seen = 0;
        for (int i = 0; i < studio_bounds.meshes; i++)
            seen |= studio_bounds.mesh[i] == c->mesh;
        if (!seen && studio_bounds.meshes < 16)
            studio_bounds.mesh[studio_bounds.meshes] = c->mesh, studio_bounds.key[studio_bounds.meshes++] = c->key;
    }
    /* The previous frame's palette of the same draw (the n-th draw of this
     * model with these matrices in the frame). */
    palette_record* rec = NULL;
    int occurrence = 0;
    for (int i = 0; i < record_count; i++) {
        palette_record* q = &records[i];
        if (q->object == object && q->model == model && q->matrices == last_matrices && q->serial == serial)
            occurrence = q->occurrence + 1 > occurrence ? q->occurrence + 1 : occurrence;
    }
    for (int i = 0; i < record_count && !rec; i++) {
        palette_record* q = &records[i];
        if (q->object == object && q->model == model && q->matrices == last_matrices && q->occurrence == occurrence
            && q->serial != serial)
            rec = q;
    }
    render_transform previous[RENDER_MAX_BONES];
    render_instance instance;
    memset(&instance, 0, sizeof instance);
    int has_previous = rec && rec->serial == serial - 1 && rec->bones == c->bones;
    if (has_previous) {
        hold_segment(rec, palette, c->bones, previous, &instance);
        if (rec->topology == c->topology && rec->mesh != c->mesh)
            instance.previous_mesh = rec->mesh;
    }
    if (!rec) {
        if (record_count < PALETTE_RECORDS)
            rec = &records[record_count++];
        else {
            rec = &records[0];
            for (int i = 1; i < record_count; i++)
                if ((uint32_t)(serial - records[i].serial) > (uint32_t)(serial - rec->serial))
                    rec = &records[i];
        }
    }
    if (!has_previous) /* a new or interrupted run: no hold history */
        rec->frames = 1, rec->k = rec->held = rec->last_hold = rec->streak = 0;
    rec->object = object, rec->model = model, rec->matrices = last_matrices;
    rec->occurrence = occurrence;
    rec->serial = serial;
    rec->bones = c->bones;
    rec->mesh = c->mesh;
    rec->topology = c->topology;
    memcpy(rec->palette, palette, (size_t)c->bones * sizeof *palette);

    actor_material(&instance, c, object, palette, has_previous ? previous : NULL, kind, blend, color, texture);
    pc_actor_rim_take(instance.rim, instance.rim_offset); /* the game's rim light on this body (actor_rim.h) */
    int shift = (int)(ot - group.ot);
    add_actor_pose(list, &instance, in_world, shift, object, model);
    int index = group.instances++;
    for (int i = 0; i < 37; i++)
        if (bones_drawn[i].object == object && bones_drawn[i].serial == serial)
            bones_drawn[i].list = list, bones_drawn[i].instance = index;

    /* Every polygon's ordering-table index from the depths vs_render_projectModelVertices
     * just computed: the PS1's paint order (opaque polygons, PS1 order
     * within the list: plus the table pointer's shift since the group's
     * first draw) and the buckets of the translucent ones. */
    int zsf3 = vs_gte_screen_current().zsf3;
    int translucent = blend || c->semi;
    static double drawn_at[768][3];
    const int exact = translucent && !pc_vertex_snap && exact_vertices(object, model, palette, c->bones, drawn_at);
    for (int p = 0; c->sort && p < c->polygons; p++) {
        const pc_nm_sort* s = &c->sort[p];
        int depth = polygon_depth(s, depths, zsf3);
        int semi = blend || s->semi;
        if (semi && translucent) {
            /* Culled or beyond the far bucket: no packet, no entry. */
            if ((!s->twosided && facing_away(s, xy) && !(exact && faces_exactly(s, drawn_at))) || depth + s->bias >= 0x7c0)
                continue;
            int bucket = depth + s->offset;
            bucket = bucket < 0 ? 0 : bucket > 0x7bf ? 0x7bf : bucket;
            draw_bucket = bucket > draw_bucket ? bucket : draw_bucket;
            if (translucent_count < GROUP_POLYGONS)
                translucent_keys[translucent_count++] = ((uint64_t)(uint32_t)bucket << 32) | ((uint64_t)(uint32_t)index << 16) | (uint32_t)p;
            continue;
        }
        if (semi)
            continue;
        if (depth + s->bias < 0x7c0) {
            int own = depth + s->offset;
            draw_bucket = own > draw_bucket ? own : draw_bucket;
        }
        if (painter) {
            int bucket = depth + s->offset + shift + 0x10000;
            bucket = bucket < 0 ? 0 : bucket;
            group.keys[group.count++] = ((uint64_t)(uint32_t)bucket << 32) | ((uint64_t)(uint32_t)index << 16)
                                      | (uint32_t)p;
        }
    }
    add_hat(list, &instance, object, model, color, shift, painter);
    if (painter) {
        /* The PS1's draw order this frame, far first; within a bucket the
         * later packet first (each is linked at the bucket's head). */
        static uint64_t sorted[GROUP_POLYGONS];
        memcpy(sorted, group.keys, (size_t)group.count * sizeof *sorted);
        qsort(sorted, (size_t)group.count, sizeof *sorted, compare_keys);
        for (int k = 0; k < group.count; k++)
            entries[k] = (uint32_t)(sorted[k] & 0xffffffffu);
        render_list_order(list, entries, group.count);
    }
    return list;
}
/* The model's vertices as the view drawn has them (screen words, then depths), when it is not the game's own that the actors are posed on
 * (camera_stick.c: the action camera, the stick's turn): what faces the camera and what lies behind what. The game's own projection
 * stays the game's. NULL: the view drawn is the one posed on. `in_front`: whether any vertex is before the camera drawn. */
extern int pc_camera_stick_posed_to_drawn(const void* in, void* out, const void* current) __attribute__((weak));
extern unsigned pc_project_bone_vertices(unsigned count, const unsigned* groups, const void* vertices, const void* matrices,
    unsigned* xy, unsigned* depth) __attribute__((weak)); /* (battle's: the boot program has no actors) */
/* A place in the world as a matrix on the view drawn (read_camera's). */
static void drawn_matrix(const render_transform* place, gte_matrix* out)
{
    for (int r = 0; r < 3; ++r) {
        double t = camera.translation[r];
        for (int c = 0; c < 3; ++c) {
            double m = 0;
            for (int k = 0; k < 3; ++k)
                m += (double)camera.rotation[r][k] * place->rotation[k][c];
            out->m[r][c] = (short)lrint(fmax(-32768.0, fmin(32767.0, m * 4096)));
            t += (double)camera.rotation[r][c] * place->translation[c];
        }
        out->t[r] = (int)lrint(t);
    }
}
/* A drop shadow's matrix on the view drawn (actor_shadow.c), from its operands; 0 when it is the game's. */
int pc_shadow_drawn_matrix(const photo_bone_pose pose[2], void* out)
{
    render_transform place;
    if (pc_vertex_snap || !read_camera(render_frame_serial()) || !photo_world_pose(pose, 1, 1, &camera, NULL, &place))
        return 0;
    drawn_matrix(&place, out);
    return 1;
}
static const unsigned* drawn_projection(const void* object, const void* model, int* in_front)
{
    static struct {
        unsigned xy[768], depth[768];
    } drawn;
    _Static_assert(offsetof(__typeof__(drawn), depth) == 0xc00, "as vs_render_projectModelVertices leaves them");
    const unsigned char* header = model;
    const unsigned* groups = (const unsigned*)(header + *(const unsigned*)(header + 0x34));
    const unsigned count = ((const unsigned char*)object)[1];
    gte_matrix bones[RENDER_MAX_BONES];
    if (!pc_camera_stick_posed_to_drawn || !pc_project_bone_vertices)
        return NULL;
    render_transform palette[RENDER_MAX_BONES];
    unsigned most = 0;
    for (unsigned g = 0; g < count; ++g)
        most = (groups[g] & 0xffff) > most ? groups[g] & 0xffff : most;
    /* (the pose the model is drawn in, where it is composed in the world: the game's matrices lie elsewhere for each view of its own) */
    const int in_world = most < RENDER_MAX_BONES && read_camera(render_frame_serial()) && world_pose((int)most + 1, palette);
    for (unsigned g = 0; g < count; ++g) {
        const unsigned bone = groups[g] & 0xffff;
        if (bone >= RENDER_MAX_BONES
            || !pc_camera_stick_posed_to_drawn((const gte_matrix*)last_matrices + bone, &bones[bone], PC_VIEW_MATRIX))
            return NULL;
        if (in_world)
            drawn_matrix(&palette[bone], &bones[bone]);
    }
    *in_front = pc_project_bone_vertices(count, groups, header + *(const unsigned*)(header + 0x38), bones, drawn.xy, drawn.depth) != 0;
    return drawn.xy;
}
/* The model builders (vs_render_drawModelFlatPolygons, vs_render_drawModelGouraudPolygons, vs_render_drawModelFlatPolygonsWithOverrides, vs_render_drawModelGouraudPolygonsWithOverrides) draw one model through here: no packets are
 * built. `projected` is vs_render_projectModelVertices's output (screen positions, then the depths at + 0xc00). `kind`: the builder (KIND_*).
 * Returns 1 when the model is drawn (or hidden by the photo mode's actor hiding), 0 when nothing could (no hardware path, no
 * matrices for this object, no mesh): it is then not drawn. */
/* The census of the actors' textures drawn without a native list (draw_items.c item_census, native_take): every take by builder kind
 * (PHOTO_ACTOR_*: 0 flat, 1 coloured, 2 flat with overrides, 3 coloured with overrides) and what came of it. A take that is refused draws
 * nothing: the builders write no packets (game/battle/pc/build_*_packets.zig). Host counts, measurement only. */
enum { TAKE_LISTED, TAKE_HIDDEN, TAKE_NO_RENDERER, TAKE_NO_MATRICES, TAKE_REFUSED, TAKE_OUTCOMES };
static unsigned long long take_census[4][TAKE_OUTCOMES];
int pc_actor_native_census_json(char* out, int size, int reset)
{
    static const char* names[TAKE_OUTCOMES] = { "listed", "hidden", "no_renderer", "no_matrices", "refused" };
    int n = snprintf(out, (size_t)size, "[");
    for (int k = 0; k < 4; k++) {
        n += snprintf(out + n, (size_t)(size - n), "%s{", k ? "," : "");
        for (int o = 0; o < TAKE_OUTCOMES; o++)
            n += snprintf(out + n, (size_t)(size - n), "%s\"%s\":%llu", o ? "," : "", names[o], take_census[k][o]);
        n += snprintf(out + n, (size_t)(size - n), "}");
    }
    n += snprintf(out + n, (size_t)(size - n), "]");
    if (reset)
        memset(take_census, 0, sizeof take_census);
    return n;
}
static int take(int kind, const unsigned* xy, const void* object, const void* model, const void* color, unsigned texture, int* outcome);
int pc_object_native_take(int kind, const void* projected, const void* object, const void* model, const void* color)
{
    int in_front;
    const unsigned* drawn = pc_hw_active && object == last_object && model == last_model && last_matrices
        ? drawn_projection(object, model, &in_front) : NULL;
    return counted_take(kind, drawn ? drawn : projected, object, model, color, PC_XFORM_TEXTURE);
}
static int counted_take(int kind, const unsigned* xy, const void* object, const void* model, const void* color, unsigned texture)
{
    int outcome = TAKE_REFUSED;
    if (kind < PHOTO_ACTOR_FLAT || kind > PHOTO_ACTOR_COLORED_OVERRIDES)
        kind = PHOTO_ACTOR_FLAT;
    int taken = take(kind, xy, object, model, color, texture, &outcome);
    ++take_census[kind - PHOTO_ACTOR_FLAT][taken && outcome == TAKE_REFUSED ? TAKE_LISTED : outcome];
    return taken;
}
static int take(int kind, const unsigned* xy, const void* object, const void* model, const void* color, unsigned texture, int* outcome)
{
    unsigned* start = PC_PACKET_CURSOR;
    unsigned* end = start;
    uint32_t list = 0;
    if (&pc_photo_hide_actors && pc_photo_hide_actors && pc_dev_actor_of && pc_hw_active) {
        int slot = pc_dev_actor_of(object);
        if (slot >= 0 && (pc_photo_hide_actors & (slot == 0 ? 1 : 2))) {
            *outcome = TAKE_HIDDEN;
            return 1;
        }
    }
    if (&pc_studio_hide_bodies && pc_studio_hide_bodies && pc_dev_actor_body_of && pc_hw_active) {
        int slot = pc_dev_actor_body_of(object);
        if (slot >= 0 && (pc_studio_hide_bodies >> slot & 1)) {
            *outcome = TAKE_HIDDEN;
            return 1; /* its body (the weapon it holds is another record, drawn) */
        }
    }
    *outcome = !pc_hw_active ? TAKE_NO_RENDERER : !(object == last_object && model == last_model && last_matrices) ? TAKE_NO_MATRICES : TAKE_REFUSED;
    if (pc_hw_active && object == last_object && model == last_model && last_matrices) {
        const unsigned* depths = xy + 0xc00 / sizeof *xy;
        unsigned* ot = PC_OT_BASE;
        /* vs_render_drawModelGouraudPolygons takes no colour (per-vertex records). */
        unsigned rgb = color && kind != PHOTO_ACTOR_COLORED ? *(const unsigned*)color & 0xffffff : 0x808080;
        list = submit(kind, object, model, rgb, texture, xy, depths, ot);
        if (list) {
            /* The translucent polygons: one marker per bucket, in front of
             * the model's packets there; within a bucket the later record
             * first, as the builder's links at the bucket's head leave them. */
            if (translucent_count) {
                qsort(translucent_keys, (size_t)translucent_count, sizeof *translucent_keys, compare_keys);
                for (int k = 0; k < translucent_count;) {
                    int bucket = (int)(translucent_keys[k] >> 32), run = k;
                    while (run < translucent_count && (int)(translucent_keys[run] >> 32) == bucket) {
                        entries[run - k] = (uint32_t)(translucent_keys[run] & 0xffffffffu);
                        ++run;
                    }
                    int first = render_list_translucent(list, entries, NULL, run - k);
                    if (first >= 0)
                        end = render_list_link_translucent(list, first, run - k, ot + bucket, end);
                    k = run;
                }
            }
            /* The list's marker at the model's farthest bucket (the largest
             * vertex depth / 4, or a biased polygon's bucket beyond it),
             * before every packet and translucent marker of the model. A
             * list that several draws joined gets a marker per draw; the
             * first one the GPU reaches draws it. */
            unsigned count = ((const unsigned char*)object)[1];
            const unsigned* groups = ((const unsigned*)((const char*)model + *(const unsigned*)((const char*)model + 0x34)));
            unsigned vertices = count ? groups[count - 1] >> 16 : 0, most = 0;
            for (unsigned v = 0; v < vertices && v < 768; v++)
                most = depths[v] > most ? depths[v] : most;
            int bucket = (int)(most >> 2);
            if (draw_bucket > bucket)
                bucket = draw_bucket;
            if (bucket > 0x7bf)
                bucket = 0x7bf;
            end = render_list_link(list, ot + bucket, end);
            PC_PACKET_CURSOR = end;
        }
    }
    return list != 0;
}
