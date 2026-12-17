/* Native 3D submission: meshes, draw lists and their OpenGL drawing into the
 * hardware rasterizer's scaled VRAM target (render.h; design notes in
 * pc/docs/Native_Rendering.md).
 *
 * A mesh is a vertex buffer of PS1 polygons, four vertices each (triangles
 * repeat their last), drawn as GL_LINES_ADJACENCY so a geometry shader sees
 * the whole polygon. The vertex stage moves each vertex into GTE view space
 * through its bone's model-view transform (one per instance for the room, a
 * palette for characters); the geometry stage applies the PS1's per-polygon
 * rules on real view-space positions (back faces, the ordering-table range,
 * the room's distance UV halving), then emits the polygon's triangles
 * projected exactly as the GTE projects (sx = OFX + H x / z, X * 3/4 in
 * widescreen) with real clipping and exact per-pixel depth (GTE SZ / 65536,
 * the encoding the rest of the frame and the present pass use). The fragment
 * stage samples native VRAM like gpu_hw.c's draw shader (nearest texels
 * through the CLUT and texture window, vertex colour modulation, optional
 * bilinear) and writes the same G-buffer: colour, view-space normal, albedo,
 * shade. */
#define _POSIX_C_SOURCE 200809L
#include "view.h"
#include "render_gl.h"
#include "draw_items.h"
#include "render_state.h"
#include "photo_projection.h"
#include "photo_actor_pose.h"
#include "photo_room.h"
#include "room_editor.h"
#include "occlusion.h" /* fading what hides the characters in play */
#include "gameplay_walls.h" /* see-through cut walls (render_rules.see_through) */
#include "actor_rim.h" /* a character's rim light: its slot */
#include "see_player.h" /* seeing Ashley through walls (render_rules.hole) */
#include "emissive.h"
#include "room_polygon.h" /* a room polygon's image (ROOM_IMAGE_FIRST: mesh_slot.room_images) */
#include "vram_texels.h" /* the census decodes a polygon's page into its place (render_lists_census) */
#include "hw_cmd.h" /* the emissive matcher's inputs travel as records (T1 R4d) */
#include "gl_shaders.h" /* PC_GLSL_EMISSIVE (pc/shaders/vulkan/emissive.glsl) */
/* gpu_hw.c: the emissive slot map is current (its OpenGL texture); the shaders read it. */
int pc_hw_emissive(unsigned* texture);
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ROOD_VULKAN
#include "render_thread.h" /* a destroyed or replaced mesh part is freed on the renderer thread (mesh_retire) */
#include "vk_hooks.h" /* ROOD_RENDERER=vulkan: vk_render.inc, included at the end */
#include "image_cells.h" /* (vk_render.inc: the twins' and the rooms' key cells) */
static int vk_draw_list(uint32_t id, const render_target* target);
static int vk_draw_translucent(uint32_t id, int first, int count, const render_target* target);
#endif

extern int pc_hw_active;
int pc_native_actor_order = 1;
/* PS1-ordered characters near the room's surfaces (render.h): how far
 * behind the room surface in front of it (GTE units) a character's polygon
 * the PS1 painted after that surface still wins. 0: depth alone. */
float pc_native_actor_window = 96.0f;
/* Room lists resolve near-coplanar surfaces in the PS1's draw order
 * (render_draw_list): a decal on a table, a notice on a wall. 0: plain
 * depth test. The slack: how far behind the nearest room surface (relative,
 * plus GTE units) a polygon still counts as lying on it. */
int pc_native_room_order = 1;
/* The PS1 switches far room polygons to the half-size texture on the page
 * before (distance UV halving). 0: always the full texture (crisp at any
 * internal scale); 1: as the PS1. */
int pc_room_texture_lod = 0;
float pc_native_room_slack[2] = { 0.004f, 2.0f };
int pc_native_occlusion = 1;
/* Vertex positions: 1 the PS1's (view positions floored to whole units, the game's whole-unit camera), 0 smooth. */
int pc_vertex_snap = 0;

/* ---- meshes ---- */

typedef struct {
    float position[3], normal[3];
    uint8_t r, g, b, code;
    uint8_t u, v, flags, bone;
    uint16_t tpage, clut;
    uint8_t bias, uv_effect;
    uint16_t emissive_scope; /* emissive texels: the polygon's scope bits (render_mesh_emissive_scope) */
    uint16_t variant; /* materials by object: the polygon's variant (0 none; render_mesh_variants) */
    uint16_t image; /* render_polygon.image: its key cells' image (0 none) */
} mesh_vertex;
typedef struct {
    uint32_t generation; /* odd while live */
    GLuint vao, vbo;
    int polygons, triangles;
    render_polygon* cpu; /* the polygons (world-space triangles for the path tracer) */
    uint16_t* scope; /* per polygon: emissive scope bits (NULL: none) */
    uint16_t* variant; /* per polygon: its material variant (NULL: none) */
    float (*rest)[3]; /* per bone: its place in the bind pose (render_mesh_rest; NULL: none) */
    int rest_bones;
    int retiring; /* a destroyed mesh whose parts the renderer thread has yet to free: the slot is not reused until then */
    uint32_t contents; /* bumped with each new vertex range (render_mesh_update, mesh_rebuild): the path tracer's kept movers compare it */
    uint8_t room_images; /* bit k: a polygon reads its key cells by image ROOM_IMAGE_FIRST + k (vk_render.inc names them to image_cells.c) */
} mesh_slot;
/* The slots live in pages that never move: the renderer thread looks a handle up while the game thread creates meshes, and a growing
 * array (realloc) moved under it. A page is published before the count that covers it. */
enum { MESH_PAGE = 256, MESH_PAGES = 0x10000 / MESH_PAGE };
static mesh_slot* mesh_pages[MESH_PAGES];
static int mesh_count, live_meshes, live_polygons, mesh_updates;
static mesh_slot* slot_at(int index) { return &mesh_pages[index / MESH_PAGE][index % MESH_PAGE]; }
static render_stats counting, finished; /* this frame's, the last finished frame's */

static mesh_slot* lookup(render_mesh mesh)
{
    uint32_t index = mesh & 0xffff, generation = mesh >> 16;
    if (!mesh || (int)index > __atomic_load_n(&mesh_count, __ATOMIC_ACQUIRE) || !index)
        return NULL;
    mesh_slot* slot = slot_at((int)index - 1);
    uint32_t live = __atomic_load_n(&slot->generation, __ATOMIC_ACQUIRE); /* (a slot is read only through a live generation: its parts are set before it is published) */
    return (live & 0xffff) == generation && (live & 1) ? slot : NULL;
}
/* The parts of a mesh the renderer thread may still be reading (the polygons the path tracer's movers walk, the vertex range a frame in
 * flight draws) are never freed where the game thread replaces or destroys them: they queue here and the renderer thread frees them with a
 * message, which runs after every frame posted before it. A destroyed slot is reused only once its message ran. */
typedef struct {
    mesh_slot* slot; /* a destroyed mesh's slot (cleared and released at the end), NULL for a part replaced on a live one */
    void* part[4]; /* malloc'd: polygons, scopes, variants, bind pose */
    uint32_t vbo; /* a Vulkan vertex range (pc_vk_mesh_destroy), 0: none */
} mesh_retired;
enum { RETIRE_BATCH = 64 };
static mesh_retired retire_pending[RETIRE_BATCH];
static int retire_count;
typedef struct {
    mesh_retired* items;
    int count;
} retire_post;
static void retire_apply(mesh_retired* items, int count)
{
    for (int i = 0; i < count; i++) {
        mesh_retired* r = &items[i];
        for (int k = 0; k < 4; k++)
            free(r->part[k]);
#ifdef ROOD_VULKAN
        if (r->vbo)
            pc_vk_mesh_destroy(r->vbo);
#endif
        if (r->slot) {
            r->slot->cpu = NULL, r->slot->scope = NULL, r->slot->variant = NULL, r->slot->rest = NULL;
            r->slot->rest_bones = 0, r->slot->vao = r->slot->vbo = 0;
            __atomic_store_n(&r->slot->retiring, 0, __ATOMIC_RELEASE);
        }
    }
}
static void retire_run(void* arg)
{
    retire_post* post = *(retire_post**)arg;
    retire_apply(post->items, post->count);
    free(post->items);
    free(post);
}
static void mesh_retire_flush(void)
{
    if (!retire_count)
        return;
    retire_post* post = malloc(sizeof *post);
    mesh_retired* items = malloc((size_t)retire_count * sizeof *items);
    if (!post || !items) { /* (out of memory: wait until the thread is done with everything posted, then free here) */
        free(post), free(items);
        pc_rt_drain();
        retire_apply(retire_pending, retire_count);
        retire_count = 0;
        return;
    }
    memcpy(items, retire_pending, (size_t)retire_count * sizeof *items);
    post->items = items, post->count = retire_count;
    retire_count = 0;
    pc_rt_post(retire_run, &post, sizeof post);
}
static void mesh_retire(const mesh_retired* item)
{
    if (retire_count == RETIRE_BATCH)
        mesh_retire_flush();
    retire_pending[retire_count++] = *item;
}
static void face_normal(const render_polygon* p, float n[3])
{
    /* Newell's method: the plane normal of the 3 or 4 vertices, in their
     * winding (0, 1, 3, 2 around a quad). */
    static const int ring3[3] = { 0, 1, 2 }, ring4[4] = { 0, 1, 3, 2 };
    const int* ring = p->flags & RENDER_POLY_QUAD ? ring4 : ring3;
    int count = p->flags & RENDER_POLY_QUAD ? 4 : 3;
    n[0] = n[1] = n[2] = 0;
    for (int i = 0; i < count; i++) {
        const float *a = p->position[ring[i]], *b = p->position[ring[(i + 1) % count]];
        n[0] += (a[1] - b[1]) * (a[2] + b[2]);
        n[1] += (a[2] - b[2]) * (a[0] + b[0]);
        n[2] += (a[0] - b[0]) * (a[1] + b[1]);
    }
    float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    for (int k = 0; k < 3; k++)
        n[k] = length > 0 ? n[k] / length : 0;
}
/* The vertex normals of the polygons marked RENDER_POLY_SMOOTH (render.h): welded by position (a hash of the rounded corner), each corner the sum of the area-weighted face
 * normals of the marked polygons at that point within the crease angle of its own face. */
void render_polygons_smooth(render_polygon* polygons, int count, float crease_degrees)
{
    typedef struct { int x, y, z, next; float n[3]; } corner_t;
    int marked = 0;
    for (int i = 0; i < count; i++)
        marked += (polygons[i].flags & RENDER_POLY_SMOOTH) != 0;
    if (!marked)
        return;
    /* every marked polygon's corners (and its face normal, unnormalised: its length is twice the area for a triangle) */
    int cap = 1, corners = 0;
    while (cap < marked * 8)
        cap <<= 1;
    int* head = malloc((size_t)cap * sizeof *head);
    corner_t* list = malloc((size_t)marked * 4 * sizeof *list);
    float(*face)[3] = malloc((size_t)count * sizeof *face);
    if (!head || !list || !face) {
        free(head), free(list), free(face);
        return;
    }
    memset(head, 0xff, (size_t)cap * sizeof *head);
    for (int i = 0; i < count; i++) {
        render_polygon* p = &polygons[i];
        if (!(p->flags & RENDER_POLY_SMOOTH))
            continue;
        float f[3];
        face_normal(p, f);
        /* face_normal returns a unit vector: the area weight is the polygon's size */
        const float *a = p->position[0], *b = p->position[1], *c = p->position[2];
        float e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
        float cx = e1[1] * e2[2] - e1[2] * e2[1], cy = e1[2] * e2[0] - e1[0] * e2[2], cz = e1[0] * e2[1] - e1[1] * e2[0];
        float area = 0.5f * sqrtf(cx * cx + cy * cy + cz * cz);
        if (p->flags & RENDER_POLY_QUAD) {
            const float* d = p->position[3];
            float e3[3] = { d[0] - a[0], d[1] - a[1], d[2] - a[2] };
            float qx = e2[1] * e3[2] - e2[2] * e3[1], qy = e2[2] * e3[0] - e2[0] * e3[2], qz = e2[0] * e3[1] - e2[1] * e3[0];
            area += 0.5f * sqrtf(qx * qx + qy * qy + qz * qz);
        }
        memcpy(face[i], f, sizeof f);
        for (int k = 0; k < ((p->flags & RENDER_POLY_QUAD) ? 4 : 3); k++) {
            corner_t* q = &list[corners];
            q->x = (int)lroundf(p->position[k][0]), q->y = (int)lroundf(p->position[k][1]), q->z = (int)lroundf(p->position[k][2]);
            q->n[0] = f[0] * area, q->n[1] = f[1] * area, q->n[2] = f[2] * area;
            unsigned h = ((unsigned)q->x * 73856093u ^ (unsigned)q->y * 19349663u ^ (unsigned)q->z * 83492791u) & (unsigned)(cap - 1);
            q->next = head[h];
            head[h] = corners++;
        }
    }
    float cosine = cosf(crease_degrees * 3.14159265f / 180.0f);
    for (int i = 0; i < count; i++) {
        render_polygon* p = &polygons[i];
        if (!(p->flags & RENDER_POLY_SMOOTH))
            continue;
        for (int k = 0; k < 4; k++) {
            int s = (p->flags & RENDER_POLY_QUAD) || k < 3 ? k : 2;
            int x = (int)lroundf(p->position[s][0]), y = (int)lroundf(p->position[s][1]), z = (int)lroundf(p->position[s][2]);
            unsigned h = ((unsigned)x * 73856093u ^ (unsigned)y * 19349663u ^ (unsigned)z * 83492791u) & (unsigned)(cap - 1);
            float sum[3] = { 0, 0, 0 };
            for (int j = head[h]; j >= 0; j = list[j].next) {
                const corner_t* q = &list[j];
                if (q->x != x || q->y != y || q->z != z)
                    continue;
                float len = sqrtf(q->n[0] * q->n[0] + q->n[1] * q->n[1] + q->n[2] * q->n[2]);
                float d = len > 0 ? (q->n[0] * face[i][0] + q->n[1] * face[i][1] + q->n[2] * face[i][2]) / len : 0;
                if (len <= 0 || fabsf(d) < cosine)
                    continue;
                float sign = d < 0 ? -1.0f : 1.0f; /* (a face wound the other way is the same surface: the normal that points the same way as this polygon's) */
                sum[0] += sign * q->n[0], sum[1] += sign * q->n[1], sum[2] += sign * q->n[2];
            }
            float len = sqrtf(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
            for (int a = 0; a < 3; a++)
                p->vnormal[k][a] = len > 0 ? sum[a] / len : face[i][a];
        }
    }
    free(head), free(list), free(face);
}
/* Four vertices per polygon (triangles repeat their last). */
static mesh_vertex* mesh_vertices(const render_polygon* polygons, int count, const uint16_t* scope, const uint16_t* variant)
{
    mesh_vertex* vertices = calloc((size_t)count * 4, sizeof *vertices);
    if (!vertices)
        return NULL;
    for (int i = 0; i < count; i++) {
        const render_polygon* p = &polygons[i];
        float n[3] = { p->normal[0], p->normal[1], p->normal[2] };
        int sprite = (p->flags & RENDER_POLY_SPRITE) != 0, ribbon = (p->flags & RENDER_POLY_RIBBON) != 0;
        if (!sprite && !ribbon && n[0] == 0 && n[1] == 0 && n[2] == 0)
            face_normal(p, n);
        for (int k = 0; k < 4; k++) {
            int s = (p->flags & RENDER_POLY_QUAD) || k < 3 ? k : 2;
            mesh_vertex* v = &vertices[i * 4 + k];
            memcpy(v->position, p->position[sprite ? 0 : s], sizeof v->position);
            memcpy(v->normal, (p->flags & RENDER_POLY_SMOOTH) && !sprite ? p->vnormal[s] : n, sizeof n);
            if (ribbon) /* the sample's jitter, width and the joins, in place of the normal */
                memcpy(v->normal, p->vnormal[s], sizeof v->normal);
            if (sprite) {
                /* The vertex's screen offset and the depth it was measured
                 * at, in place of the normal (sprites face the camera). */
                v->normal[0] = p->offset[s][0];
                v->normal[1] = p->offset[s][1];
                v->normal[2] = p->offset_depth;
            }
            v->r = p->rgb[s][0], v->g = p->rgb[s][1], v->b = p->rgb[s][2];
            v->code = p->code;
            v->u = p->uv[s][0], v->v = p->uv[s][1];
            v->flags = p->flags;
            v->bone = p->bone[s];
            v->tpage = p->tpage, v->clut = p->clut;
            v->bias = p->bias;
            v->uv_effect = p->uv_effect;
            v->emissive_scope = scope ? scope[i] : 0;
            v->variant = variant ? variant[i] : 0;
            v->image = p->image;
        }
    }
    return vertices;
}
/* The room images a mesh's polygons read their key cells by (mesh_slot.room_images). */
static uint8_t mesh_room_images(const render_polygon* polygons, int count)
{
    unsigned bits = 0;
    for (int i = 0; i < count; i++)
        if (polygons[i].image >= ROOM_IMAGE_FIRST && polygons[i].image < ROOM_IMAGE_FIRST + ROOM_IMAGES)
            bits |= 1u << (polygons[i].image - ROOM_IMAGE_FIRST);
    return (uint8_t)bits;
}
static void mesh_attributes(void)
{
    gl_EnableVertexAttribArray(0);
    gl_VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(mesh_vertex), (void*)offsetof(mesh_vertex, position));
    gl_EnableVertexAttribArray(1);
    gl_VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(mesh_vertex), (void*)offsetof(mesh_vertex, normal));
    gl_EnableVertexAttribArray(2);
    gl_VertexAttribIPointer(2, 4, GL_UNSIGNED_BYTE, sizeof(mesh_vertex), (void*)offsetof(mesh_vertex, r));
    gl_EnableVertexAttribArray(3);
    gl_VertexAttribIPointer(3, 4, GL_UNSIGNED_BYTE, sizeof(mesh_vertex), (void*)offsetof(mesh_vertex, u));
    gl_EnableVertexAttribArray(4);
    gl_VertexAttribIPointer(4, 2, GL_UNSIGNED_SHORT, sizeof(mesh_vertex), (void*)offsetof(mesh_vertex, tpage));
    gl_EnableVertexAttribArray(5);
    gl_VertexAttribIPointer(5, 1, GL_UNSIGNED_BYTE, sizeof(mesh_vertex), (void*)offsetof(mesh_vertex, bias));
    gl_EnableVertexAttribArray(6);
    gl_VertexAttribIPointer(6, 1, GL_UNSIGNED_BYTE, sizeof(mesh_vertex), (void*)offsetof(mesh_vertex, uv_effect));
    gl_EnableVertexAttribArray(7);
    gl_VertexAttribIPointer(7, 1, GL_UNSIGNED_SHORT, sizeof(mesh_vertex), (void*)offsetof(mesh_vertex, emissive_scope));
}

render_mesh render_mesh_create(const render_polygon* polygons, int count)
{
    if (!pc_hw_active || count <= 0)
        return 0;
    for (int i = 0; i < count; i++)
        for (int k = 0; k < 4; k++)
            if (polygons[i].bone[k] >= RENDER_MAX_BONES)
                return 0;
    int index = 0;
    while (index < mesh_count && ((slot_at(index)->generation & 1) || __atomic_load_n(&slot_at(index)->retiring, __ATOMIC_ACQUIRE)))
        ++index;
    if (index == mesh_count) {
        if (mesh_count == 0xffff)
            return 0;
        if (!mesh_pages[mesh_count / MESH_PAGE]) {
            mesh_slot* page = calloc(MESH_PAGE, sizeof *page);
            if (!page)
                return 0;
            __atomic_store_n(&mesh_pages[mesh_count / MESH_PAGE], page, __ATOMIC_RELEASE);
        }
        __atomic_store_n(&mesh_count, mesh_count + 1, __ATOMIC_RELEASE);
    }
    mesh_vertex* vertices = mesh_vertices(polygons, count, NULL, NULL);
    render_polygon* cpu = malloc((size_t)count * sizeof *cpu);
    if (!vertices || !cpu) {
        free(vertices);
        free(cpu);
        return 0;
    }
    memcpy(cpu, polygons, (size_t)count * sizeof *cpu);
    mesh_slot* slot = slot_at(index);
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        slot->vao = 0;
        slot->vbo = pc_vk_mesh_create(vertices, (size_t)count * 4 * sizeof *vertices);
        if (!slot->vbo) {
            free(vertices);
            free(cpu);
            return 0;
        }
        goto created;
    }
#endif
    gl_GenVertexArrays(1, &slot->vao);
    gl_GenBuffers(1, &slot->vbo);
    gl_BindVertexArray(slot->vao);
    gl_BindBuffer(GL_ARRAY_BUFFER, slot->vbo);
    gl_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)count * 4 * sizeof *vertices), vertices, GL_STATIC_DRAW);
    mesh_attributes();
    gl_BindVertexArray(0);
    gl_BindBuffer(GL_ARRAY_BUFFER, 0);
#ifdef ROOD_VULKAN
created:
#endif
    free(vertices);
    slot->polygons = count;
    slot->cpu = cpu;
    slot->scope = NULL;
    slot->variant = NULL;
    slot->rest = NULL;
    slot->rest_bones = 0;
    slot->room_images = mesh_room_images(polygons, count);
    slot->triangles = 0;
    for (int i = 0; i < count; i++)
        slot->triangles += polygons[i].flags & RENDER_POLY_QUAD ? 2 : 1;
    ++live_meshes;
    live_polygons += count;
    uint32_t generation = ((slot->generation + 1) | 1) & 0xffff;
    __atomic_store_n(&slot->generation, generation, __ATOMIC_RELEASE); /* published last: the renderer thread sees a whole slot or none */
    return (generation << 16) | (uint32_t)(index + 1);
}
/* New contents for a live mesh with the same polygon count (the game
 * rewrote its data: room texture animations change UVs in place). The
 * handle stays valid; on Vulkan the vertices move to a new range and the
 * old one is freed once the frames in flight that read it are done. */
int render_mesh_update(render_mesh mesh, const render_polygon* polygons, int count)
{
    mesh_slot* slot = lookup(mesh);
    if (!slot || count != slot->polygons)
        return 0;
    for (int i = 0; i < count; i++)
        for (int k = 0; k < 4; k++)
            if (polygons[i].bone[k] >= RENDER_MAX_BONES)
                return 0;
    mesh_vertex* vertices = mesh_vertices(polygons, count, slot->scope, slot->variant);
    if (!vertices)
        return 0;
    size_t bytes = (size_t)count * 4 * sizeof *vertices;
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        uint32_t vbo = pc_vk_mesh_create(vertices, bytes);
        free(vertices);
        if (!vbo)
            return 0;
        render_polygon* fresh = malloc((size_t)count * sizeof *fresh);
        if (!fresh) {
            mesh_retire(&(mesh_retired) { .vbo = vbo });
            return 0;
        }
        memcpy(fresh, polygons, (size_t)count * sizeof *fresh);
        /* (its room images before its vertices, with the old ones kept: a draw names every image its vertices may read) */
        __atomic_or_fetch(&slot->room_images, mesh_room_images(polygons, count), __ATOMIC_RELEASE);
        /* new polygons and a new vertex range, the old ones freed once the frames posted before this have run */
        mesh_retire(&(mesh_retired) { .part = { __atomic_exchange_n(&slot->cpu, fresh, __ATOMIC_ACQ_REL) }, .vbo = slot->vbo });
        __atomic_store_n(&slot->vbo, vbo, __ATOMIC_RELEASE);
        __atomic_add_fetch(&slot->contents, 1, __ATOMIC_RELEASE);
        ++mesh_updates;
        return 1;
    }
#endif
    gl_BindBuffer(GL_ARRAY_BUFFER, slot->vbo);
    gl_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)bytes, vertices, GL_STATIC_DRAW);
    gl_BindBuffer(GL_ARRAY_BUFFER, 0);
    free(vertices);
    memcpy(slot->cpu, polygons, (size_t)count * sizeof *slot->cpu);
    slot->room_images |= mesh_room_images(polygons, count);
    ++mesh_updates;
    return 1;
}
static int mesh_rebuild(mesh_slot* slot);
/* Emissive scopes (emissive.cpp): the vertices again with the polygons'
 * scope bits (the polygons stay). */
int render_mesh_emissive_scope(render_mesh mesh, const uint16_t* bits)
{
    mesh_slot* slot = lookup(mesh);
    if (!slot || !slot->cpu)
        return 0;
    if (!bits && !slot->scope)
        return 1;
    if (bits) {
        if (!slot->scope && !(slot->scope = malloc((size_t)slot->polygons * sizeof *slot->scope)))
            return 0;
        memcpy(slot->scope, bits, (size_t)slot->polygons * sizeof *slot->scope);
    } else {
        free(slot->scope);
        slot->scope = NULL;
    }
    return mesh_rebuild(slot);
}
/* The vertices again from the polygons, the scope bits and the variants. */
static int mesh_rebuild(mesh_slot* slot)
{
    mesh_vertex* vertices = mesh_vertices(slot->cpu, slot->polygons, slot->scope, slot->variant);
    if (!vertices)
        return 0;
    size_t bytes = (size_t)slot->polygons * 4 * sizeof *vertices;
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        uint32_t vbo = pc_vk_mesh_create(vertices, bytes);
        free(vertices);
        if (!vbo)
            return 0;
        mesh_retire(&(mesh_retired) { .vbo = slot->vbo });
        __atomic_store_n(&slot->vbo, vbo, __ATOMIC_RELEASE);
        __atomic_add_fetch(&slot->contents, 1, __ATOMIC_RELEASE);
        return 1;
    }
#endif
    gl_BindBuffer(GL_ARRAY_BUFFER, slot->vbo);
    gl_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)bytes, vertices, GL_STATIC_DRAW);
    gl_BindBuffer(GL_ARRAY_BUFFER, 0);
    free(vertices);
    return 1;
}
/* Materials by object (emissive.cpp): each polygon's variant (0 none; NULL: all none), the vertices again when they
 * changed. */
int render_mesh_variants(render_mesh mesh, const uint16_t* ids)
{
    mesh_slot* slot = lookup(mesh);
    if (!slot || !slot->cpu)
        return 0;
    if (!ids && !slot->variant)
        return 1;
    if (ids) {
        if (!slot->variant && !(slot->variant = malloc((size_t)slot->polygons * sizeof *slot->variant)))
            return 0;
        if (!memcmp(slot->variant, ids, (size_t)slot->polygons * sizeof *slot->variant))
            return 1;
        memcpy(slot->variant, ids, (size_t)slot->polygons * sizeof *slot->variant);
    } else {
        free(slot->variant);
        slot->variant = NULL;
    }
    return mesh_rebuild(slot);
}
/* A skinned model's bind pose (material detail's object frame): where each bone's origin is in the model's own frame at rest, in the
 * vertices' units. A vertex's position in that frame is its bone-local one plus its bone's entry: one continuous frame across the seams
 * between bones (a triangle's corners sit on different bones, in different local frames). NULL or 0 clears it. */
int render_mesh_rest(render_mesh mesh, const float (*offset)[3], int bones)
{
    mesh_slot* slot = lookup(mesh);
    if (!slot)
        return 0;
    /* (a reader takes the pointer and the count in two loads, so every array holds the most bones there can be: any pair it sees is in range) */
    float(*fresh)[3] = NULL;
    if (offset && bones > 0) {
        if (bones > RENDER_MAX_BONES)
            bones = RENDER_MAX_BONES;
        if (!(fresh = calloc(RENDER_MAX_BONES, sizeof *fresh)))
            return 0;
        memcpy(fresh, offset, (size_t)bones * sizeof *fresh);
    } else {
        bones = 0;
    }
    mesh_retire(&(mesh_retired) { .part = { __atomic_exchange_n(&slot->rest, fresh, __ATOMIC_ACQ_REL) } });
    __atomic_store_n(&slot->rest_bones, bones, __ATOMIC_RELEASE);
    return 1;
}
/* A polygon's texture as the mesh holds it now: page and depth (tpage & 0x19f), CLUT and UV box (u0, v0, u1, v1);
 * 0 for a polygon without a texture or an index out of range. */
int render_mesh_polygon_texture(render_mesh mesh, int index, unsigned* tpage, unsigned* clut, unsigned char box[4])
{
    mesh_slot* slot = lookup(mesh);
    if (!slot || !slot->cpu || index < 0 || index >= slot->polygons)
        return 0;
    const render_polygon* p = &slot->cpu[index];
    if (!(p->code & 4))
        return 0;
    int n = p->flags & RENDER_POLY_QUAD ? 4 : 3;
    box[0] = box[1] = 255, box[2] = box[3] = 0;
    for (int v = 0; v < n; v++) {
        box[0] = p->uv[v][0] < box[0] ? p->uv[v][0] : box[0], box[1] = p->uv[v][1] < box[1] ? p->uv[v][1] : box[1];
        box[2] = p->uv[v][0] > box[2] ? p->uv[v][0] : box[2], box[3] = p->uv[v][1] > box[3] ? p->uv[v][1] : box[3];
    }
    *tpage = p->tpage & 0x19f, *clut = p->clut;
    return 1;
}
void render_mesh_destroy(render_mesh mesh)
{
    mesh_slot* slot = lookup(mesh);
    if (!slot)
        return;
    pc_hwc_emissive_mesh_gone(mesh);
    mesh_retired gone = { .slot = slot, .part = { slot->cpu, slot->scope, slot->variant, slot->rest } };
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        gone.vbo = slot->vbo;
    else
#endif
    {
        gl_DeleteBuffers(1, &slot->vbo);
        gl_DeleteVertexArrays(1, &slot->vao);
        slot->vao = slot->vbo = 0;
    }
    /* The slot keeps its parts (a frame the renderer thread is drawing may still read them) until the retire message frees them. */
    __atomic_store_n(&slot->retiring, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&slot->generation, (slot->generation + 1) & 0xffff, __ATOMIC_RELEASE); /* even: free */
    --live_meshes;
    live_polygons -= slot->polygons;
    mesh_retire(&gone);
}
/* Transient meshes: destroyed once no replayable list can name them (the
 * list ring keeps a few frames; replays redraw the newest). */
#define TRANSIENT_FRAMES 12
static struct {
    render_mesh mesh;
    uint32_t serial;
} *transient;
static int transient_count, transient_capacity;
static uint32_t frame_serial;
static int frame_drawn; /* the game drew a frame since the last field's present (render_frame_drawn) */
render_mesh render_mesh_transient(const render_polygon* polygons, int count)
{
    render_mesh mesh = render_mesh_create(polygons, count);
    if (!mesh)
        return 0;
    if (transient_count == transient_capacity) {
        int capacity = transient_capacity ? transient_capacity * 2 : 64;
        void* grown = realloc(transient, (size_t)capacity * sizeof *transient);
        if (!grown) {
            render_mesh_destroy(mesh);
            return 0;
        }
        transient = grown;
        transient_capacity = capacity;
    }
    transient[transient_count].mesh = mesh;
    transient[transient_count++].serial = frame_serial;
    return mesh;
}
static void expire_transient(void)
{
    int kept = 0;
    for (int i = 0; i < transient_count; i++) {
        if ((uint32_t)(frame_serial - transient[i].serial) > TRANSIENT_FRAMES)
            render_mesh_destroy(transient[i].mesh);
        else
            transient[kept++] = transient[i];
    }
    transient_count = kept;
}
int render_mesh_polygons(render_mesh mesh)
{
    mesh_slot* slot = lookup(mesh);
    return slot ? slot->polygons : -1;
}

/* ---- lists ----
 * A ring of recent lists: frame interpolation redraws the newest frame's
 * lists (with an interpolated camera and blended palettes) after the game
 * has begun the next. A frame has one room list and a list per drawn model,
 * so the ring holds several frames' worth.
 * A list's slot is its id % LIST_RING (render_state.h: the game frame << 7 and the place in it), so the ring is the lists of the last
 * 8 game frames, up to 127 a frame (rooms begin 3 to 11, and a list per drawn model). What holds a list id from an earlier frame: the hardware renderer's recordings
 * (three game frames, and the kept frames' composes) through the markers in their packets; a photo checkpoint copies the whole ring
 * (render_photo_mark_from) and looks its lists up by id % LIST_RING (render_photo.inc, photo_room_keys.inc). A smaller ring must still
 * cover the lists of the frames those hold. */

#define LIST_RING 1024
typedef struct {
    render_mesh mesh, previous_mesh;
    int bias, subdivision_level;
    int actor_bucket_shift;
    int actor_slot, actor_attachment;
    int actor_matrix_first;
    int actor_pose_first, actor_pose_inherited, actor_in_world;
    int actor_vertex_first, actor_vertex_count;
    photo_projection actor_projection;
    int first, bones; /* palette in the list's transforms; the previous one follows when has_previous */
    int has_previous;
    int override;
    uint8_t color[3];
    uint16_t tpage, clut;
    int blend;
    uint16_t twin; /* render_instance's twin image and its place in the page */
    int16_t twin_place[4];
    uint16_t twin_page;
    uint32_t owner; /* diagnostics (anim_trace) */
    /* Skeleton blending: each bone's parent as found in the two palettes
     * (SKELETON_ROOT: blended on its own). */
    uint8_t parent[RENDER_MAX_BONES];
    /* The bone of another instance of this frame that carries this one's
     * root (a weapon in a hand): list id (0: none), instance, bone. */
    uint32_t carrier_list;
    uint16_t carrier_instance;
    uint8_t carrier_bone;
    uint64_t carried; /* render_instance's */
    uint32_t carried_list;
    int carried_instance, carried_bone;
    float blend_offset, blend_scale; /* render_instance's (scale 1 when 0) */
    float cut, cut_previous; /* render_instance's dithered share left out (see-through walls: the region's share) */
    int see_faces, blend_effect;
    int rigid_mover, rigid_moving; /* render_instance's */
    int wave; /* render_instance.wave: its index in the list's waves, -1 none */
    float rim[4], rim_offset[4]; /* render_instance's rim light */
} list_instance;
typedef struct {
    unsigned group, flags, traits;
    photo_room_pose pose;
    render_mesh mesh;
    render_transform transform;
    int bias, subdivision_level;
} room_candidate;
typedef struct {
    render_mesh mesh;
    render_transform transform;
    int actor;
    photo_bone_pose pose[2];
} shadow_candidate;
typedef struct {
    uint32_t id;
    int kind; /* render_list_kind: whose pool its arrays come from and go back to */
    uint32_t serial; /* render_frame_serial() when begun: the game frame */
    render_camera camera;
    render_rules rules;
    int tint[4];
    list_instance* instances;
    int count, capacity;
    room_candidate* room_candidates;
    int room_candidate_count, room_candidate_capacity;
    shadow_candidate* shadow_candidates;
    int shadow_candidate_count, shadow_candidate_capacity;
    photo_matrix* actor_matrices;
    int actor_matrix_count, actor_matrix_capacity;
    photo_bone_pose* actor_poses;
    int actor_pose_count, actor_pose_capacity;
    photo_model_vertex* actor_vertices;
    int actor_vertex_count, actor_vertex_capacity;
    render_transform* transforms;
    int transform_count, transform_capacity;
    render_wave* waves; /* the wave grids' states (render_instance.wave) */
    int wave_count, wave_capacity;
    uint32_t* order; /* PS1 draw order: instance << 16 | polygon */
    int order_used, order_capacity;
    uint32_t* translucent; /* translucent sequence: instance << 16 | polygon */
    uint8_t* translucent_flags; /* RENDER_TRANSLUCENT_* per entry */
    int translucent_used, translucent_capacity;
    render_uv_effect uv_effects[RENDER_MAX_UV_EFFECTS]; /* animated materials (render_list_uv_effects) */
    int uv_effect_count;
    render_texture_motion texture_motion[RENDER_MAX_UV_EFFECTS];
    int texture_motion_count;
} draw_list;
/* Candidate-only actor lists rotate with the rendered frame. Their IDs
 * are renderer-local and never occupy a native marker. */
#define PHOTO_ACTOR_FRAMES 4
#define PHOTO_ACTOR_LIST (UINT32_C(1) << 24)
#define STUDIO_LIST_FIRST (PHOTO_ACTOR_LIST + PHOTO_ACTOR_FRAMES)
#define STUDIO_LIST_COUNT 4
#define PHOTO_LIST_COUNT (LIST_RING + PHOTO_ACTOR_FRAMES + STUDIO_LIST_COUNT)
static draw_list lists[PHOTO_LIST_COUNT];

static unsigned list_slot(uint32_t id)
{
    if (id >= PHOTO_ACTOR_LIST && id < STUDIO_LIST_FIRST + STUDIO_LIST_COUNT)
        return LIST_RING + id - PHOTO_ACTOR_LIST;
    return id % LIST_RING;
}
static draw_list* photo_lists;
static draw_list photo_moved_room, photo_moved_shadows;
static draw_list* photo_moved_actors[PHOTO_LIST_COUNT];
static int photo_scene_active;
static GLuint program;
static int program_failed;

static draw_list* find_list(uint32_t id)
{
    draw_list* list = &lists[list_slot(id)];
    if (photo_scene_active) {
        if (id == photo_moved_room.id)
            list = &photo_moved_room;
        else if (id == photo_moved_shadows.id)
            list = &photo_moved_shadows;
        else if (photo_moved_actors[list_slot(id)])
            list = photo_moved_actors[list_slot(id)];
        else
            list = &photo_lists[list_slot(id)];
    }
    return id && list->id == id ? list : NULL;
}
static void list_add_instance(draw_list*, const render_instance*, int);
/* ---- the lists' arrays, by kind ----
 * A list's arrays (instances, room and shadow candidates, transforms, waves, the actor arrays, the draw order, the translucent sequence)
 * belong to its kind (render_list_kind), not to its ring slot. Before slots went by frame block and place, the ring's slots changed kind
 * every round, and arrays kept by the slot held the union of two kinds' arrays and were freed and regrown every round; a place's kind can
 * still change between frames. Now when a slot is
 * reused its arrays go to their kind's pool and the incoming list takes a set from its own kind's pool: a set only ever holds one kind's
 * lists, so a steady room reallocates nothing (render_stats list_array_events).
 *
 * How each kind sizes its arrays (the need, the fit, the growth, their constants): render_list_need.h. A pool's sets that no list took for
 * a whole round of the ring (LIST_RING lists of any kind: a kind the room no longer draws) are freed at the round's end. */
#include "render_list_need.h"
enum {
    LIST_POOL_IDLE = 16, /* sets a kind's pool keeps idle beyond what its lists in the ring hold (more are freed) */
};
enum {
    ARR_INSTANCES, ARR_ROOM_CANDIDATES, ARR_SHADOW_CANDIDATES, ARR_TRANSFORMS, ARR_WAVES, ARR_ACTOR_MATRICES, ARR_ACTOR_POSES,
    ARR_ACTOR_VERTICES, ARR_ORDER, ARR_TRANSLUCENT, LIST_ARRAYS
};
typedef struct {
    void* data[LIST_ARRAYS];
    uint8_t* translucent_flags;
    int capacity[LIST_ARRAYS];
} list_arrays;
static unsigned long long list_array_events; /* every allocation, reallocation and free of a list's arrays (render_stats) */
static long long list_need[RENDER_LIST_KINDS][LIST_ARRAYS]; /* in 1/LIST_NEED_ONE entries */
static int list_unused[RENDER_LIST_KINDS][LIST_ARRAYS]; /* the kind's lists in a row that did not use the array */
static struct {
    list_arrays* sets;
    int count, capacity;
    int low; /* the fewest sets it held since the ring's round began: that many no list took */
} list_pool[RENDER_LIST_KINDS];
static size_t list_array_size(int a)
{
    static const size_t sizes[LIST_ARRAYS] = { sizeof(list_instance), sizeof(room_candidate), sizeof(shadow_candidate),
        sizeof(render_transform), sizeof(render_wave), sizeof(photo_matrix), sizeof(photo_bone_pose), sizeof(photo_model_vertex),
        sizeof(uint32_t), sizeof(uint32_t) + 1 /* (and its flag) */ };
    return sizes[a];
}
#define LIST_ARRAY_FIELDS(X) \
    X(ARR_INSTANCES, instances, count, capacity) \
    X(ARR_ROOM_CANDIDATES, room_candidates, room_candidate_count, room_candidate_capacity) \
    X(ARR_SHADOW_CANDIDATES, shadow_candidates, shadow_candidate_count, shadow_candidate_capacity) \
    X(ARR_TRANSFORMS, transforms, transform_count, transform_capacity) \
    X(ARR_WAVES, waves, wave_count, wave_capacity) \
    X(ARR_ACTOR_MATRICES, actor_matrices, actor_matrix_count, actor_matrix_capacity) \
    X(ARR_ACTOR_POSES, actor_poses, actor_pose_count, actor_pose_capacity) \
    X(ARR_ACTOR_VERTICES, actor_vertices, actor_vertex_count, actor_vertex_capacity) \
    X(ARR_ORDER, order, order_used, order_capacity) \
    X(ARR_TRANSLUCENT, translucent, translucent_used, translucent_capacity)
/* The list's arrays move out (the list holds none after). */
static list_arrays list_arrays_take(draw_list* list)
{
    list_arrays set = { .translucent_flags = list->translucent_flags };
#define X(a, member, used, cap) set.data[a] = list->member, set.capacity[a] = list->cap, list->member = NULL, list->cap = 0;
    LIST_ARRAY_FIELDS(X)
#undef X
    list->translucent_flags = NULL;
    return set;
}
static void list_arrays_give(draw_list* list, const list_arrays* set)
{
#define X(a, member, used, cap) list->member = set->data[a], list->cap = set->capacity[a];
    LIST_ARRAY_FIELDS(X)
#undef X
    list->translucent_flags = set->translucent_flags;
}
static void list_uses(const draw_list* list, int used[LIST_ARRAYS])
{
#define X(a, member, u, cap) used[a] = list->u;
    LIST_ARRAY_FIELDS(X)
#undef X
}
static int list_arrays_empty(const list_arrays* set)
{
    for (int a = 0; a < LIST_ARRAYS; ++a)
        if (set->capacity[a] || set->data[a])
            return 0;
    return !set->translucent_flags;
}
static void list_arrays_free(list_arrays* set)
{
    for (int a = 0; a < LIST_ARRAYS; ++a) {
        if (set->data[a])
            ++list_array_events;
        free(set->data[a]);
    }
    free(set->translucent_flags);
    memset(set, 0, sizeof *set);
}
/* A list's array to `capacity` entries (0: freed); 0 when the memory was not there (the array is as it was). */
static int list_array_resize(list_arrays* set, int a, int capacity)
{
    ++list_array_events;
    if (!capacity) {
        free(set->data[a]);
        set->data[a] = NULL, set->capacity[a] = 0;
        if (a == ARR_TRANSLUCENT)
            free(set->translucent_flags), set->translucent_flags = NULL;
        return 1;
    }
    size_t size = a == ARR_TRANSLUCENT ? sizeof(uint32_t) : list_array_size(a);
    void* data = realloc(set->data[a], (size_t)capacity * size);
    if (!data)
        return 0;
    set->data[a] = data;
    if (a == ARR_TRANSLUCENT) {
        /* (the capacity counts for both: it changes only once the flags hold it too) */
        uint8_t* flags = realloc(set->translucent_flags, (size_t)capacity);
        if (!flags) {
            if (capacity < set->capacity[a])
                set->capacity[a] = capacity; /* (the entries shrank; the flags hold more, which is enough) */
            return 0;
        }
        set->translucent_flags = flags;
    }
    set->capacity[a] = capacity;
    return 1;
}
/* A list ends its time in its slot (the slot is reused): its kind's need follows its use, and its arrays go to its kind's pool. */
static void list_retire(draw_list* list)
{
    list_arrays set = list_arrays_take(list);
    int kind = list->kind;
    list->kind = RENDER_LIST_NONE;
    if (kind <= RENDER_LIST_NONE || kind >= RENDER_LIST_KINDS) {
        list_arrays_free(&set); /* (a slot never begun, or one a photo restore emptied) */
        return;
    }
    int used[LIST_ARRAYS];
    list_uses(list, used);
    for (int a = 0; a < LIST_ARRAYS; ++a) {
        list_need_update(&list_need[kind][a], &list_unused[kind][a], used[a]);
    }
    if (list_arrays_empty(&set))
        return;
    /* A kind's pool holds the sets of its lists that left the ring and have not been taken again: in steady play about none (a list leaves
     * as one of its kind begins). More than LIST_POOL_IDLE idle (the room has fewer lists of the kind) are freed. */
    if (list_pool[kind].count >= LIST_POOL_IDLE) {
        list_arrays_free(&set);
        return;
    }
    if (list_pool[kind].count == list_pool[kind].capacity) {
        int capacity = list_pool[kind].capacity ? list_pool[kind].capacity * 2 : 4;
        list_arrays* grown = realloc(list_pool[kind].sets, (size_t)capacity * sizeof *grown);
        if (!grown) {
            list_arrays_free(&set);
            return;
        }
        list_pool[kind].sets = grown, list_pool[kind].capacity = capacity;
    }
    list_pool[kind].sets[list_pool[kind].count++] = set;
}
/* A set of arrays for a list of `kind` beginning, fitted to the kind's need. */
static void list_fit(draw_list* list, int kind)
{
    list_arrays set = { 0 };
    if (list_pool[kind].count) {
        set = list_pool[kind].sets[--list_pool[kind].count];
        if (list_pool[kind].low > list_pool[kind].count)
            list_pool[kind].low = list_pool[kind].count;
    }
    for (int a = 0; a < LIST_ARRAYS; ++a) {
        int fitted = list_fit_capacity(set.capacity[a], list_need_entries(list_need[kind][a]));
        if (fitted != set.capacity[a] || (!fitted && set.data[a]))
            list_array_resize(&set, a, fitted);
    }
    list_arrays_give(list, &set);
    list->kind = kind;
}
/* A round of the ring ends (LIST_RING lists begun, render_state.h pc_render_lists_begun): each pool's sets that no list took during it are freed. */
static void list_pools_age(void)
{
    for (int k = 0; k < RENDER_LIST_KINDS; ++k) {
        while (list_pool[k].low > 0 && list_pool[k].count > 0) {
            list_arrays_free(&list_pool[k].sets[--list_pool[k].count]);
            --list_pool[k].low;
        }
        list_pool[k].low = list_pool[k].count;
    }
}
/* A list grows an array past its capacity while it is filled (its kind's need was under its use): to `minimum` plus the slack, and by at
 * least a quarter (a list filled one entry at a time grows geometrically). */
static void* list_grow(draw_list* list, int a, int minimum)
{
    list_arrays set = list_arrays_take(list);
    int ok = list_array_resize(&set, a, list_grow_capacity(set.capacity[a], minimum));
    list_arrays_give(list, &set);
    return ok ? set.data[a] : NULL;
}
/* The bytes the ring's lists and the pools hold for their arrays (render_stats list_bytes); of those, the arrays a list's kind no longer
 * uses (its need is 0: list_bytes_unneeded, 0 since each kind keeps its own) and the pools' (list_bytes_pooled). */
static long long list_bytes(long long* unneeded, long long* pooled)
{
    long long n = 0;
    *unneeded = *pooled = 0;
    for (int i = 0; i < PHOTO_LIST_COUNT; ++i) {
        const draw_list* l = &lists[i];
        long long bytes[LIST_ARRAYS];
#define X(a, member, used, cap) bytes[a] = (long long)l->cap * (long long)list_array_size(a);
        LIST_ARRAY_FIELDS(X)
#undef X
        for (int a = 0; a < LIST_ARRAYS; ++a) {
            n += bytes[a];
            if (l->kind > RENDER_LIST_NONE && l->kind < RENDER_LIST_KINDS && !list_need[l->kind][a])
                *unneeded += bytes[a];
        }
    }
    for (int k = 0; k < RENDER_LIST_KINDS; ++k)
        for (int j = 0; j < list_pool[k].count; ++j)
            for (int a = 0; a < LIST_ARRAYS; ++a)
                *pooled += (long long)list_pool[k].sets[j].capacity[a] * (long long)list_array_size(a);
    return n + *pooled;
}
#include "render_photo.inc"
static int ensure_program(void);
int render_list_camera(uint32_t id, render_camera* out)
{
    draw_list* list = find_list(id);
    if (!list)
        return 0;
    *out = list->camera;
    return 1;
}
static void begin_list(draw_list* list, uint32_t id, render_list_kind kind, const render_camera* camera, const render_rules* rules)
{
    if (kind <= RENDER_LIST_NONE || kind >= RENDER_LIST_KINDS) {
        /* Every list says what it draws (render.h render_list_kind): its arrays are sized by that. A caller that does not is a bug to fix. */
        fprintf(stderr, "[render] a draw list begun without a kind (%d): every caller of render_list_begin names one\n", (int)kind);
        abort();
    }
    list_retire(list); /* (its counts are still the last list's) */
    list_fit(list, kind);
    list->id = id;
    list->serial = frame_serial;
    list->camera = *camera;
    list->rules = *rules;
    memset(list->tint, 0, sizeof list->tint);
    list->count = 0;
    list->room_candidate_count = 0;
    list->shadow_candidate_count = 0;
    list->transform_count = 0;
    list->wave_count = 0;
    list->actor_matrix_count = 0;
    list->actor_pose_count = 0;
    list->actor_vertex_count = 0;
    list->order_used = 0;
    list->translucent_used = 0;
    list->uv_effect_count = list->texture_motion_count = 0;
}

uint32_t render_list_begin(render_list_kind kind, const render_camera* camera, const render_rules* rules)
{
    if (!pc_hw_active || !ensure_program())
        return 0;
    uint32_t id = pc_render_list_id_take(); /* (render_state.h: the game frame and the list's place in it) */
    if (!id)
        return 0;
    if ((id & (PC_RENDER_LIST_PLACES - 1)) == 1) {
        /* A game frame's first list: the lists of its block of the ring (8 game frames old, past what the recordings hold) end their time in
         * it, as a slot's list does when the slot is begun again: a frame that begins fewer lists than one 8 frames before leaves none holding
         * arrays (they go to their kinds' pools). */
        const unsigned block = id % LIST_RING;
        for (unsigned s = block + 1; s < block + PC_RENDER_LIST_PLACES - 1; ++s)
            if (lists[s].kind != RENDER_LIST_NONE && lists[s].id >> 7 != id >> 7) {
                list_retire(&lists[s]);
                lists[s].id = 0;
#define X(a, member, used, cap) lists[s].used = 0; /* (no arrays now: nothing in them, for a reader of the ring such as a photo mark) */
                LIST_ARRAY_FIELDS(X)
#undef X
            }
    }
    if (pc_render_lists_begun() % LIST_RING == 0)
        list_pools_age();
    begin_list(&lists[list_slot(id)], id, kind, camera, rules);
    return id;
}

uint32_t render_list_studio_begin(int slot, render_list_kind kind, const render_camera* camera, const render_rules* rules)
{
    if ((unsigned)slot >= STUDIO_LIST_COUNT || !pc_hw_active || !ensure_program())
        return 0;
    uint32_t id = STUDIO_LIST_FIRST + (unsigned)slot;
    begin_list(&lists[list_slot(id)], id, kind, camera, rules);
    return id;
}

void render_list_studio_clear(void)
{
    for (unsigned slot = 0; slot < STUDIO_LIST_COUNT; ++slot)
        photo_list_free(&lists[list_slot(STUDIO_LIST_FIRST + slot)]);
}

uint32_t render_list_rejected_actors(const render_camera* camera)
{
    if (!pc_hw_active || !ensure_program())
        return 0;
    uint32_t id = PHOTO_ACTOR_LIST + frame_serial % PHOTO_ACTOR_FRAMES;
    draw_list* list = &lists[list_slot(id)];
    if (list->id != id || list->serial != frame_serial) {
        const render_rules rules = { .objects = 1, .far_bucket = 1 << 20, .lod_bucket = INT32_MAX };
        begin_list(list, id, RENDER_LIST_REJECTED_ACTORS, camera, &rules);
    }
    return id;
}
void render_list_uv_effects(uint32_t id, const render_uv_effect* effects, int count)
{
    draw_list* list = find_list(id);
    if (!list)
        return;
    if (count > RENDER_MAX_UV_EFFECTS)
        count = RENDER_MAX_UV_EFFECTS;
    list->uv_effect_count = count > 0 ? count : 0;
    if (count > 0)
        memcpy(list->uv_effects, effects, (size_t)count * sizeof *effects);
    counting.uv_effects += list->uv_effect_count;
}
void render_list_texture_motion(uint32_t id, const render_texture_motion* parts, int count)
{
    draw_list* list = find_list(id);
    if (list && count > 0 && count <= RENDER_MAX_UV_EFFECTS) {
        memcpy(list->texture_motion, parts, (size_t)count * sizeof *parts);
        list->texture_motion_count = count;
    }
}

/* The shaders' table of animated materials for a draw at blend t (entry 0:
 * none; entry i + 1: the list's effect i): integer offsets, the window
 * (base, size) and, while interpolating, the part of the offset still to
 * come (-(1 - t) * shift) with the wrap period. Returns the entries. */
typedef struct {
    int32_t offset[4]; /* u, v, -, - */
    int32_t window[4]; /* base u, base v, size u, size v */
    float shift[4]; /* fractional offset u, v (texels), period u, v */
} uv_effect_gpu;
unsigned long long render_atlas_motion_lists; /* (lists drawn with actor atlas motion whose resources were not made current: gpu_hw.c tex_unresolved) */
static int uv_effect_table(const draw_list* list, float t, int interp_effects, uv_effect_gpu* out)
{
    memset(out, 0, sizeof *out);
    int n = list->uv_effect_count;
    float back = t < 1.0f ? 1.0f - (t > 0 ? t : 0) : 0;
    for (int i = 0; i < n; i++) {
        const render_uv_effect* e = &list->uv_effects[i];
        uv_effect_gpu* g = &out[i + 1];
        memset(g, 0, sizeof *g);
        for (int a = 0; a < 2; a++) {
            g->offset[a] = e->offset[a];
            g->window[a] = e->base[a];
            g->window[a + 2] = e->size[a];
            g->shift[a] = -back * e->shift[a];
            g->shift[a + 2] = e->period[a];
        }
    }
    if (interp_effects && t > 0 && t < 1 && list->texture_motion_count) {
        out[0].offset[0] = n + 1; /* first atlas entry, after the polygon UV offsets */
        for (int i = 0; i < list->texture_motion_count && n < RENDER_MAX_UV_EFFECTS; i++) {
            const render_texture_motion* part = &list->texture_motion[i];
            if (!part->destination[2])
                continue;
            uv_effect_gpu* g = &out[++n];
            memset(g, 0, sizeof *g);
            for (int k = 0; k < 4; k++) {
                g->offset[k] = part->destination[k];
                g->window[k] = part->source[k];
            }
            g->shift[0] = t;
            g->shift[3] = part->period_y;
        }
    }
    return n + 1;
}
/* The offsets the room list's first animated material was drawn with, per
 * draw (RPC uv_effects "drawn": what frame interpolation does with them, and
 * which frame's offsets a picture drawn again for the screen has). */
#define UV_TRACE 512
static float uv_trace[UV_TRACE][5]; /* t, offset u + fraction, offset v + fraction, the recording (seq), 1 if drawn again for the screen */
static int uv_trace_count;
static unsigned uv_trace_redraw;
void render_uv_trace_redraw(unsigned seq) { uv_trace_redraw = seq; }
extern unsigned pc_hw_recording_seq(void) __attribute__((weak)); /* gpu_hw.c: the recording in progress */
static void uv_trace_record(const draw_list* list, float t)
{
    if (!list->uv_effect_count || list->rules.objects || list->rules.layered || list->rules.effects)
        return;
    uv_effect_gpu table[2];
    draw_list one = *list; /* (only the first entry) */
    one.uv_effect_count = 1;
    uv_effect_table(&one, t, 0, table);
    float* r = uv_trace[uv_trace_count++ % UV_TRACE];
    r[0] = t;
    r[1] = (float)table[1].offset[0] + table[1].shift[0];
    r[2] = (float)table[1].offset[1] + table[1].shift[1];
    r[3] = (float)(uv_trace_redraw ? uv_trace_redraw : pc_hw_recording_seq ? pc_hw_recording_seq() : 0);
    r[4] = uv_trace_redraw != 0;
}
int render_uv_trace(float (*out)[5], int max)
{
    int n = uv_trace_count < UV_TRACE ? uv_trace_count : UV_TRACE;
    if (n > max)
        n = max;
    for (int i = 0; i < n; i++)
        memcpy(out[i], uv_trace[(uv_trace_count - n + i) % UV_TRACE], sizeof out[i]);
    uv_trace_count = 0;
    return n;
}
static render_transform* reserve_transforms(draw_list* list, int count)
{
    if (list->transform_count + count > list->transform_capacity && !list_grow(list, ARR_TRANSFORMS, list->transform_count + count))
        return NULL;
    render_transform* out = &list->transforms[list->transform_count];
    list->transform_count += count;
    return out;
}
/* A palette entry at blend t (linear in the affine transform: each vertex
 * moves on the straight line between its two positions, as the packet
 * path's matched triangles did). */
static void blend_transform(const render_transform* a, const render_transform* b, float t, render_transform* out)
{
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 3; k++)
            out->rotation[i][k] = a->rotation[i][k] + (b->rotation[i][k] - a->rotation[i][k]) * t;
        out->translation[i] = a->translation[i] + (b->translation[i] - a->translation[i]) * t;
    }
}
/* ---- skeleton blending (frame interpolation of bone palettes) ----
 * Linear blending of the affine transforms shortens bones that turn fast
 * (a 96 degree sword swing in one game frame: 31% shorter halfway) and
 * moves joints on chords. Instead each bone's rotation (its matrix with the
 * column scales divided out) is slerped relative to its parent's, the
 * rest of the matrix (scales, fixed-point skew) lerped, and each joint is
 * carried by its blended parent
 * (its offset in the parent's frame lerped), so limbs swing on arcs at full
 * length. The game builds bone i at parent * (-length, 0, 0) with
 * Rz*Ry*Rx angles keyed linearly per 30 Hz tick (vs_actors_drawActorModel,
 * vs_actors_decodeAnimationTrack); the hierarchy is not passed in but found in the data:
 * each bone's parent is the earlier bone in whose frame its offset stays
 * the same in both palettes. Both palettes are reproduced exactly at t = 0
 * and 1 whatever the parents found, since offsets and relative rotations
 * come from the palettes themselves. */
#define SKELETON_ROOT 0xff
static int inverse3(const float m[3][3], float out[3][3])
{
    float c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2],
          c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    float det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    if (fabsf(det) < 1e-12f)
        return 0;
    float k = 1.0f / det;
    out[0][0] = c00 * k, out[1][0] = c01 * k, out[2][0] = c02 * k;
    out[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * k;
    out[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * k;
    out[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * k;
    out[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * k;
    out[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * k;
    out[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * k;
    return 1;
}
/* `x`'s translation relative to `parent`, in the parent's frame. */
static int local_offset(const render_transform* parent, const render_transform* x, float out[3])
{
    float inv[3][3];
    if (!inverse3(parent->rotation, inv))
        return 0;
    float d[3] = { x->translation[0] - parent->translation[0], x->translation[1] - parent->translation[1],
        x->translation[2] - parent->translation[2] };
    for (int a = 0; a < 3; a++)
        out[a] = inv[a][0] * d[0] + inv[a][1] * d[1] + inv[a][2] * d[2];
    return 1;
}
static void find_parents(const render_transform* now, const render_transform* was, int bones, uint8_t* parent)
{
    for (int i = 0; i < bones; i++) {
        parent[i] = SKELETON_ROOT;
        float best = 0;
        for (int p = 0; p < i; p++) {
            float a[3], b[3];
            if (!local_offset(&now[p], &now[i], a) || !local_offset(&was[p], &was[i], b))
                continue;
            float size = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
            float err = sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
            /* the offset stays (GTE rounding: about a unit), prefer the nearest */
            float score = err + 0.001f * size;
            if (err <= 3.0f + 0.01f * size && (parent[i] == SKELETON_ROOT || score < best))
                parent[i] = (uint8_t)p, best = score;
        }
    }
}
/* The rotation of a bone matrix (its columns normalised; the game scales
 * columns) as a unit quaternion (w, x, y, z); `scale`: the column lengths. */
static int to_quaternion(const float m[3][3], float q[4], float scale[3])
{
    float r[3][3];
    for (int c = 0; c < 3; c++) {
        scale[c] = sqrtf(m[0][c] * m[0][c] + m[1][c] * m[1][c] + m[2][c] * m[2][c]);
        if (scale[c] < 1e-6f)
            return 0;
        for (int k = 0; k < 3; k++)
            r[k][c] = m[k][c] / scale[c];
    }
    float det = r[0][0] * (r[1][1] * r[2][2] - r[1][2] * r[2][1]) - r[0][1] * (r[1][0] * r[2][2] - r[1][2] * r[2][0])
              + r[0][2] * (r[1][0] * r[2][1] - r[1][1] * r[2][0]);
    if (det <= 0.5f)
        return 0; /* mirrored or degenerate: blended linearly */
    float trace = r[0][0] + r[1][1] + r[2][2];
    if (trace > 0) {
        float k = 0.5f / sqrtf(trace + 1.0f);
        q[0] = 0.25f / k, q[1] = (r[2][1] - r[1][2]) * k, q[2] = (r[0][2] - r[2][0]) * k, q[3] = (r[1][0] - r[0][1]) * k;
    } else if (r[0][0] > r[1][1] && r[0][0] > r[2][2]) {
        float k = 2.0f * sqrtf(1.0f + r[0][0] - r[1][1] - r[2][2]);
        q[0] = (r[2][1] - r[1][2]) / k, q[1] = 0.25f * k, q[2] = (r[0][1] + r[1][0]) / k, q[3] = (r[0][2] + r[2][0]) / k;
    } else if (r[1][1] > r[2][2]) {
        float k = 2.0f * sqrtf(1.0f + r[1][1] - r[0][0] - r[2][2]);
        q[0] = (r[0][2] - r[2][0]) / k, q[1] = (r[0][1] + r[1][0]) / k, q[2] = 0.25f * k, q[3] = (r[1][2] + r[2][1]) / k;
    } else {
        float k = 2.0f * sqrtf(1.0f + r[2][2] - r[0][0] - r[1][1]);
        q[0] = (r[1][0] - r[0][1]) / k, q[1] = (r[0][2] + r[2][0]) / k, q[2] = (r[1][2] + r[2][1]) / k, q[3] = 0.25f * k;
    }
    float n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int k = 0; k < 4; k++)
        q[k] /= n;
    return 1;
}
static void from_quaternion(const float q[4], float m[3][3])
{
    float w = q[0], x = q[1], y = q[2], z = q[3];
    m[0][0] = 1 - 2 * (y * y + z * z), m[0][1] = 2 * (x * y - w * z), m[0][2] = 2 * (x * z + w * y);
    m[1][0] = 2 * (x * y + w * z), m[1][1] = 1 - 2 * (x * x + z * z), m[1][2] = 2 * (y * z - w * x);
    m[2][0] = 2 * (x * z - w * y), m[2][1] = 2 * (y * z + w * x), m[2][2] = 1 - 2 * (x * x + y * y);
}
static void quaternion_multiply(const float a[4], const float b[4], float out[4])
{
    out[0] = a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3];
    out[1] = a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2];
    out[2] = a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1];
    out[3] = a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0];
}
static void slerp(const float a[4], const float b[4], float t, float out[4])
{
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3], sign = 1;
    if (d < 0)
        d = -d, sign = -1; /* the shorter way round */
    float wa = 1 - t, wb = t;
    if (d < 0.9995f) {
        float angle = acosf(d), s = sinf(angle);
        wa = sinf((1 - t) * angle) / s, wb = sinf(t * angle) / s;
    }
    float n = 0;
    for (int k = 0; k < 4; k++) {
        out[k] = wa * a[k] + wb * sign * b[k];
        n += out[k] * out[k];
    }
    n = sqrtf(n);
    for (int k = 0; k < 4; k++)
        out[k] /= n;
}
/* Bone `i` (was, now -> out, with quaternions qa, qb -> qo) carried by its
 * parent (pw, pn -> po, quaternions pqa, pqb -> pqo): the relative rotation
 * parent^-1 * bone slerped, the offset in the parent's frame lerped. */
static int blend_child(const render_transform* pw, const render_transform* pn, const render_transform* po,
    const float pqa[4], const float pqb[4], const float pqo[4], const render_transform* was, const render_transform* now,
    const float qa[4], const float qb[4], float t, render_transform* out, float qo[4])
{
    float oa[3], ob[3];
    if (!local_offset(pw, was, oa) || !local_offset(pn, now, ob))
        return 0;
    float ia[4] = { pqa[0], -pqa[1], -pqa[2], -pqa[3] }, ib[4] = { pqb[0], -pqb[1], -pqb[2], -pqb[3] };
    float la[4], lb[4], lo[4];
    quaternion_multiply(ia, qa, la);
    quaternion_multiply(ib, qb, lb);
    slerp(la, lb, t, lo);
    quaternion_multiply(pqo, lo, qo);
    for (int a = 0; a < 3; a++) {
        float sum = po->translation[a];
        for (int k = 0; k < 3; k++)
            sum += po->rotation[a][k] * (oa[k] + (ob[k] - oa[k]) * t);
        out->translation[a] = sum;
    }
    return 1;
}
#define SKELETON_CARRIER 0xfe
/* Blend a whole palette (`was` -> `now`) at t with the parents found;
 * `carrier` (was, now, blended), when not NULL, carries the bones whose
 * parent is SKELETON_CARRIER (a weapon on its holder's hand). */
static void blend_skeleton(const render_transform* was, const render_transform* now, const uint8_t* parent, int bones,
    float t, const render_transform* carrier, render_transform* out)
{
    float qa[RENDER_MAX_BONES][4], qb[RENDER_MAX_BONES][4], qo[RENDER_MAX_BONES][4];
    float scale[3], cqa[4], cqb[4], cqo[4], unused[3];
    unsigned char ok[RENDER_MAX_BONES];
    int carried = carrier && to_quaternion(carrier[0].rotation, cqa, unused)
               && to_quaternion(carrier[1].rotation, cqb, unused) && to_quaternion(carrier[2].rotation, cqo, unused);
    for (int i = 0; i < bones; i++) {
        ok[i] = to_quaternion(was[i].rotation, qa[i], scale) && to_quaternion(now[i].rotation, qb[i], scale);
        int p = parent[i];
        int done = 0;
        if (ok[i]) {
            if (p == SKELETON_CARRIER)
                done = carried
                    && blend_child(&carrier[0], &carrier[1], &carrier[2], cqa, cqb, cqo, &was[i], &now[i], qa[i], qb[i],
                        t, &out[i], qo[i]);
            else if (p != SKELETON_ROOT)
                done = ok[p]
                    && blend_child(&was[p], &now[p], &out[p], qa[p], qb[p], qo[p], &was[i], &now[i], qa[i], qb[i], t,
                        &out[i], qo[i]);
            if (!done) {
                /* on its own: slerped rotation, lerped position */
                slerp(qa[i], qb[i], t, qo[i]);
                for (int k = 0; k < 3; k++)
                    out[i].translation[k] = was[i].translation[k] + (now[i].translation[k] - was[i].translation[k]) * t;
                done = 1;
            }
        }
        if (!ok[i]) {
            blend_transform(&was[i], &now[i], t, &out[i]); /* degenerate: linear, as before */
            continue;
        }
        /* The rest of each matrix after its rotation (Q^T M: the column
         * scales, and the small skew of the GTE's fixed-point matrices) is
         * blended linearly, so both palettes come back exactly at t = 0
         * and 1 and an unchanged bone stays exactly as it was. */
        float m[3][3], ma[3][3], mb[3][3];
        from_quaternion(qo[i], m);
        from_quaternion(qa[i], ma);
        from_quaternion(qb[i], mb);
        float rest[3][3];
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++) {
                float a = 0, b = 0;
                for (int k = 0; k < 3; k++) {
                    a += ma[k][r] * was[i].rotation[k][c];
                    b += mb[k][r] * now[i].rotation[k][c];
                }
                rest[r][c] = a + (b - a) * t;
            }
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++)
                out[i].rotation[r][c] = m[r][0] * rest[0][c] + m[r][1] * rest[1][c] + m[r][2] * rest[2][c];
    }
}
/* An attachment: the bone of an instance drawn earlier this frame (an
 * object list) in whose frame `in`'s root keeps its offset in both
 * palettes while that bone turns (a weapon or shield in a hand: the
 * game places them from the holder's bone matrix, vs_actors_buildWeaponBoneChain). Blending
 * the root through it keeps the weapon in the hand mid-swing. */
static void find_carrier(const draw_list* self, list_instance* in, const render_transform* now,
    const render_transform* was)
{
    float best = 0;
    for (uint32_t back = 0; back < 64; back++) {
        uint32_t id = (self->id - back) & 0xffffff;
        const draw_list* list = find_list(id);
        if (!list || list->serial != self->serial)
            break;
        if (!list->rules.objects)
            continue;
        int count = list == self ? list->count - 1 : list->count; /* not itself */
        for (int k = 0; k < count; k++) {
            const list_instance* c = &list->instances[k];
            if (!c->has_previous || (in->owner && c->owner == in->owner))
                continue;
            const render_transform* cn = &list->transforms[c->first];
            const render_transform* cw = cn + c->bones;
            for (int b = 0; b < c->bones; b++) {
                float a[3], o[3];
                if (!local_offset(&cn[b], &now[0], a) || !local_offset(&cw[b], &was[0], o))
                    continue;
                float size = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
                float err = sqrtf((a[0] - o[0]) * (a[0] - o[0]) + (a[1] - o[1]) * (a[1] - o[1]) + (a[2] - o[2]) * (a[2] - o[2]));
                if (size > 256.0f || err > 3.0f + 0.02f * size || (in->carrier_list && err + 0.001f * size >= best))
                    continue;
                /* The carrier moved enough to tell: a root left where it was
                 * would be well off its offset in the carrier's new frame
                 * (else any bone at rest would do). The attached root may
                 * turn on its own (weapons keep their own angles). */
                float still[3];
                if (!local_offset(&cn[b], &was[0], still))
                    continue;
                float moved = sqrtf((still[0] - o[0]) * (still[0] - o[0]) + (still[1] - o[1]) * (still[1] - o[1])
                                    + (still[2] - o[2]) * (still[2] - o[2]));
                if (moved < 8.0f * (3.0f + 0.02f * size))
                    continue;
                in->carrier_list = list->id;
                in->carrier_instance = (uint16_t)k;
                in->carrier_bone = (uint8_t)b;
                best = err + 0.001f * size;
            }
        }
    }
    if (in->carrier_list)
        in->parent[0] = SKELETON_CARRIER;
}
void render_blend_palette(const render_transform* was, const render_transform* now, int bones, float t,
    render_transform* out)
{
    if (bones <= 0 || bones > RENDER_MAX_BONES)
        return;
    uint8_t parent[RENDER_MAX_BONES];
    find_parents(now, was, bones, parent);
    blend_skeleton(was, now, parent, bones, t, NULL, out);
}
static void list_add_instance(draw_list* list, const render_instance* instance, int note_emissive)
{
    if (list->count == list->capacity && !list_grow(list, ARR_INSTANCES, list->count + 1))
        return;
    int bones = instance->bones > 0 ? instance->bones : 1;
    if (bones > RENDER_MAX_BONES)
        return;
    int previous = instance->bones > 0 && instance->previous;
    int first = list->transform_count;
    render_transform* palette = reserve_transforms(list, bones * (previous ? 2 : 1));
    if (!palette)
        return;
    if (instance->bones > 0) {
        memcpy(palette, instance->palette, (size_t)bones * sizeof *palette);
        if (previous)
            memcpy(palette + bones, instance->previous, (size_t)bones * sizeof *palette);
    } else {
        memcpy(palette->rotation, instance->rotation, sizeof palette->rotation);
        memcpy(palette->translation, instance->translation, sizeof palette->translation);
    }
    /* Emissive texels: the textures this instance draws (not effects:
     * transient meshes rebuilt every frame). */
    if (!list->rules.effects && note_emissive) {
        mesh_slot* slot = lookup(instance->mesh);
        if (slot && slot->cpu)
            pc_hwc_emissive_note(instance->mesh, slot->cpu, slot->polygons, instance->override, instance->tpage,
                instance->clut);
    }
    list_instance* in = &list->instances[list->count++];
    in->mesh = instance->mesh;
    in->previous_mesh = instance->previous_mesh;
    in->bias = instance->bias;
    in->actor_bucket_shift = 0;
    in->actor_slot = -1;
    in->actor_attachment = 0;
    in->actor_matrix_first = -1;
    in->actor_pose_first = -1;
    in->actor_pose_inherited = 0;
    in->actor_vertex_first = 0;
    in->actor_vertex_count = 0;
    in->actor_projection = (photo_projection){0};
    in->subdivision_level = instance->subdivision_level;
    in->first = first;
    in->bones = bones;
    in->has_previous = previous;
    in->override = instance->override;
    memcpy(in->color, instance->color, sizeof in->color);
    in->tpage = instance->tpage;
    in->twin = instance->twin;
    memcpy(in->twin_place, instance->twin_place, sizeof in->twin_place);
    in->twin_page = instance->twin_page;
    in->clut = instance->clut;
    in->blend = instance->blend;
    in->owner = instance->owner;
    in->blend_offset = instance->blend_offset;
    in->cut = instance->cut;
    in->cut_previous = instance->cut_previous;
    in->see_faces = instance->see_faces;
    in->blend_effect = instance->blend_effect;
    in->rigid_mover = instance->rigid_mover;
    in->rigid_moving = instance->rigid_moving;
    memcpy(in->rim, instance->rim, sizeof in->rim);
    memcpy(in->rim_offset, instance->rim_offset, sizeof in->rim_offset);
    in->blend_scale = instance->blend_scale > 0 ? instance->blend_scale : 1.0f;
    in->carrier_list = 0;
    in->carried = instance->carried;
    in->carried_list = instance->carried_list;
    in->carried_instance = instance->carried_instance;
    in->carried_bone = instance->carried_bone;
    in->wave = -1;
    if (previous && instance->wave) {
        if (list->wave_count == list->wave_capacity)
            list_grow(list, ARR_WAVES, list->wave_count + 1);
        if (list->wave_count < list->wave_capacity) {
            list->waves[list->wave_count] = *instance->wave;
            in->wave = list->wave_count++;
        }
    }
    if (previous && list->rules.objects) {
        find_parents(palette, palette + bones, bones, in->parent);
        if (in->parent[0] == SKELETON_ROOT)
            find_carrier(list, in, palette, palette + bones);
    } else
        memset(in->parent, SKELETON_ROOT, sizeof in->parent); /* each entry on its own (particles) */
}
void render_list_add(uint32_t id, const render_instance* instance)
{
    draw_list* list = find_list(id);
    if (list)
        list_add_instance(list, instance, id >= STUDIO_LIST_FIRST || (id < PHOTO_ACTOR_LIST && !photo_scene_active));
}

void render_list_order(uint32_t id, const uint32_t* order, int count)
{
    draw_list* list = find_list(id);
    if (!list)
        return;
    list->order_used = 0;
    if (count > list->order_capacity && !list_grow(list, ARR_ORDER, count))
        return;
    if (count > 0)
        memcpy(list->order, order, (size_t)count * sizeof *order);
    list->order_used = count > 0 ? count : 0;
}
static float list_gain[4] = { 1.0f, 1.0f, 1.0f, 0.0f };
void render_gain(const float* rgb)
{
    for (int i = 0; i < 3; i++)
        list_gain[i] = rgb ? rgb[i] : 1.0f;
}
void render_list_tint(uint32_t id, int dr, int dg, int db, int fade)
{
    draw_list* list = find_list(id);
    if (list) {
        list->tint[0] = dr, list->tint[1] = dg, list->tint[2] = db, list->tint[3] = fade;
    }
}
int render_list_objects(uint32_t id)
{
    draw_list* list = find_list(id);
    return !list ? -1 : list->rules.objects ? 1 : list->rules.layered ? 2 : list->rules.effects ? 3 : 0;
}
int render_list_effects(uint32_t id)
{
    draw_list* list = find_list(id);
    return list ? list->rules.effects : -1;
}
int render_list_translucent(uint32_t id, const uint32_t* entries, const uint8_t* flags, int count)
{
    draw_list* list = find_list(id);
    if (!list || count < 0)
        return -1;
    if (list->translucent_used + count > list->translucent_capacity
        && !list_grow(list, ARR_TRANSLUCENT, list->translucent_used + count))
        return -1;
    int first = list->translucent_used;
    if (count) {
        memcpy(list->translucent + first, entries, (size_t)count * sizeof *entries);
        if (flags)
            memcpy(list->translucent_flags + first, flags, (size_t)count);
        else
            memset(list->translucent_flags + first, 0, (size_t)count);
    }
    list->translucent_used += count;
    return first;
}
int render_list_instances(uint32_t id)
{
    draw_list* list = find_list(id);
    return list ? list->count : -1;
}
int render_list_translucent_count(uint32_t id)
{
    draw_list* list = find_list(id);
    return list ? list->translucent_used : -1;
}
void render_list_translucent_clear(uint32_t id)
{
    draw_list* list = find_list(id);
    if (list)
        list->translucent_used = 0;
}
/* A native list's draw as an item placed at the head of `*ot_entry` with a marker made at `packet`; returns the packet cursor past it. */
uint32_t* render_list_link(uint32_t list, uint32_t* ot_entry, uint32_t* packet)
{
    int first = pc_frame_count();
    pc_item* it = pc_frame_add(PC_ITEM_NATIVE, 0);
    if (!it)
        return packet;
    it->mode = PC_ITEM_INHERIT, it->native_list = list & 0xffffff;
    return pc_frame_place(first, 1, ot_entry, packet);
}
uint32_t* render_list_link_translucent(uint32_t list, int first, int count, uint32_t* ot_entry, uint32_t* packet)
{
    int index = pc_frame_count();
    pc_item* it = pc_frame_add(PC_ITEM_NATIVE, 0);
    if (!it)
        return packet;
    it->mode = PC_ITEM_INHERIT, it->verts = 1, it->native_list = list & 0xffffff, it->native_first = first, it->native_count = count;
    return pc_frame_place(index, 1, ot_entry, packet);
}
/* Whether the palettes of `in` jump between the previous frame and this
 * one (teleport, respawn into the same slot): not blended. */
static int instance_jumps(const draw_list* list, const list_instance* in)
{
    if (!in->has_previous)
        return 0;
    const render_transform* now = &list->transforms[in->first];
    const render_transform* was = now + in->bones;
    float jump = 0;
    for (int b = 0; b < in->bones; b++)
        for (int k = 0; k < 3; k++)
            jump = fmaxf(jump, fabsf(now[b].translation[k] - was[b].translation[k]));
    return jump > 512.0f;
}
/* A wave grid's points at blend t (render_wave): its parameters blended, the waves evaluated at their blended phases, the grid's transform
 * blended as a bone is (a slerp of its rotation, a lerp of the rest). */
static void wave_palette(const render_wave* w, int bones, float t, render_transform* out)
{
    static const uint8_t root = SKELETON_ROOT;
    const render_wave_state *a = &w->was, *b = &w->now;
    render_transform frame;
    blend_skeleton(&a->transform, &b->transform, &root, 1, t, NULL, &frame);
#define WAVE_LERP(f) (a->f + (b->f - a->f) * t)
    const double turn = 6.283185307179586 / 4096.0;
    float ax = WAVE_LERP(amplitude[0]), az = WAVE_LERP(amplitude[1]), y = WAVE_LERP(y);
    float px = WAVE_LERP(phase[0]), pz = WAVE_LERP(phase[1]), rx = WAVE_LERP(row_step[0]), rz = WAVE_LERP(row_step[1]);
    float cx = WAVE_LERP(column_step[0]), cz = WAVE_LERP(column_step[1]);
    for (int i = 0; i < bones; i++) {
        int r = w->row0 + i / w->cols, c = i % w->cols;
        r = r > 8 ? 8 : r, c = c > 8 ? 8 : c; /* (a grid has 9 x 9 points) */
        double p[3] = { WAVE_LERP(x[c]) + ax * sin((px + r * (double)rx + c * (double)cx) * turn), y,
            WAVE_LERP(z[r]) + az * cos((pz + r * (double)rz + c * (double)cz) * turn) };
        memset(&out[i], 0, sizeof out[i]);
        for (int k = 0; k < 3; k++) {
            out[i].rotation[k][k] = 1;
            out[i].translation[k] = (float)(frame.rotation[k][0] * p[0] + frame.rotation[k][1] * p[1] + frame.rotation[k][2] * p[2]) + frame.translation[k];
        }
    }
#undef WAVE_LERP
}
/* The palette to draw `in` with at blend t into `out`; returns 1 when it
 * was blended. A jump (teleport, respawn into the same slot) is not. */
static int blended_palette(const draw_list* list, const list_instance* in, float t, render_transform* out);
static int instance_palette(const draw_list* list, const list_instance* in, float t, render_transform* out)
{
    int blended = blended_palette(list, in, t, out);
    const draw_list* holder = in->carried ? find_list(in->carried_list) : NULL;
    if (!holder || in->carried_instance >= holder->count || in->carried_bone >= holder->instances[in->carried_instance].bones)
        return blended;
    const list_instance* c = &holder->instances[in->carried_instance];
    render_transform drawn[RENDER_MAX_BONES];
    if (!blended_palette(holder, c, t, drawn))
        return blended;
    const render_transform* to = &drawn[in->carried_bone];
    for (int b = 0; b < in->bones; b++) {
        float at[3];
        if (!(in->carried >> b & 1) || !local_offset(&holder->transforms[c->first + in->carried_bone], &list->transforms[in->first + b], at))
            continue;
        for (int k = 0; k < 3; k++)
            out[b].translation[k] = to->rotation[k][0] * at[0] + to->rotation[k][1] * at[1] + to->rotation[k][2] * at[2] + to->translation[k];
    }
    return 1;
}
static int blended_palette(const draw_list* list, const list_instance* in, float t, render_transform* out)
{
    const render_transform* now = &list->transforms[in->first];
    if (in->has_previous)
        t = (in->blend_offset + t) * in->blend_scale; /* a blend over several game frames */
    if (!in->has_previous || t >= 1.0f || instance_jumps(list, in)) {
        memcpy(out, now, (size_t)in->bones * sizeof *out);
        return 0;
    }
    const render_transform* was = now + in->bones;
    if (in->wave >= 0 && in->wave < list->wave_count) {
        wave_palette(&list->waves[in->wave], in->bones, t, out);
        return 1;
    }
    /* the carrier's bone (was, now, blended at t) */
    render_transform carrier[3], palette[RENDER_MAX_BONES];
    const draw_list* holder = in->carrier_list ? find_list(in->carrier_list) : NULL;
    const list_instance* c = holder && in->carrier_instance < holder->count ? &holder->instances[in->carrier_instance] : NULL;
    int carried = c && c->has_previous && in->carrier_bone < c->bones && !instance_jumps(holder, c)
               && blended_palette(holder, c, t, palette);
    if (carried) {
        carrier[1] = holder->transforms[c->first + in->carrier_bone];
        carrier[0] = holder->transforms[c->first + c->bones + in->carrier_bone];
        carrier[2] = palette[in->carrier_bone];
    }
    blend_skeleton(was, now, in->parent, in->bones, t, carried ? carrier : NULL, out);
    return 1;
}
/* A model as it stands in the newest list that draws `mesh`: the scene dump's format (scene_capture.c pc_scene_dump: "v x y z r g b",
 * "f i j k # tpage .. clut .. group .. flags .. uv .. code .. quad .. polygon .."), the polygons' vertices through the instance's bone
 * palette (game units, the pose of that frame), a quad as its two triangles. Returns the triangles written, -1 when no list draws it
 * or the file cannot be written (the model painting round trip: pc/docs/Materials.md). */
/* The newest unblended instance of `mesh` in the draw lists, with its palette at t = 1 (the pose of that frame); 0 when no list draws it. */
extern int pc_hw_present_lists(uint32_t*, int, float*) __attribute__((weak));
extern int pc_photo_holding(void) __attribute__((weak));
static render_camera posed_camera; /* the camera of the list posed_instance found (render_mesh_reference) */
static int posed_instance(render_mesh mesh, mesh_slot** slot_out, const list_instance** in_out, render_transform* palette)
{
    mesh_slot* slot = lookup(mesh);
    if (!slot || !slot->cpu)
        return 0;
    const draw_list* list = NULL;
    const list_instance* in = NULL;
    /* In a photo hold, prefer lists belonging to the presented picture. Otherwise
     * a running game's newest list is the one its actor state belongs to. */
    uint32_t shown[64];
    float shown_t;
    int shown_count = pc_hw_present_lists && pc_photo_holding && pc_photo_holding() ? pc_hw_present_lists(shown, 64, &shown_t) : 0;
    for (int pass = shown_count > 0 ? 0 : 1; pass < 2 && !list; pass++)
        for (int i = 0; i < PHOTO_LIST_COUNT; i++) {
            if (i >= LIST_RING && i < LIST_RING + PHOTO_ACTOR_FRAMES)
                continue;
            const draw_list* l = &lists[i];
            if (!l->id || (list && l->id < list->id))
                continue;
            if (!pass) {
                int is_shown = 0;
                for (int j = 0; j < shown_count && !is_shown; j++)
                    is_shown = shown[j] == l->id;
                if (!is_shown)
                    continue;
            }
            for (int k = 0; k < l->count; k++)
                if (l->instances[k].mesh == mesh && !l->instances[k].blend)
                    list = l, in = &l->instances[k];
        }
    if (!list)
        return 0;
    if (in->bones > 0)
        instance_palette(list, in, 1.0f, palette);
    posed_camera = list->camera;
    *slot_out = slot, *in_out = in;
    return 1;
}
/* A polygon's vertex `c` in world space through the instance's palette. */
static void posed_vertex(const render_polygon* p, int c, const render_transform* palette, int bones, float world[3])
{
    world[0] = p->position[c][0], world[1] = p->position[c][1], world[2] = p->position[c][2];
    if (bones > 0) { /* (a model without a skeleton has one transform) */
        const render_transform* b = &palette[p->bone[c] < bones ? p->bone[c] : 0];
        for (int a = 0; a < 3; a++)
            world[a] = b->rotation[a][0] * p->position[c][0] + b->rotation[a][1] * p->position[c][1]
                + b->rotation[a][2] * p->position[c][2] + b->translation[a];
    }
}
static const int quad_order[2][3] = { { 0, 1, 2 }, { 1, 3, 2 } };
/* (the page and CLUT as the draw takes them: an instance's override over the polygon's own, emissive.cpp note_instance) */
static void posed_texture(const render_polygon* p, const list_instance* in, unsigned* page, unsigned* clut)
{
    *page = p->tpage | ((in->override & RENDER_OVERRIDE_TEXTURE) ? in->tpage : 0);
    *clut = (in->override & RENDER_OVERRIDE_TEXTURE) ? (in->clut + p->clut) & 0xffff : p->clut;
}
int render_mesh_dump(render_mesh mesh, const char* path)
{
    mesh_slot* slot;
    const list_instance* in;
    render_transform palette[RENDER_MAX_BONES];
    if (!posed_instance(mesh, &slot, &in, palette))
        return -1;
    int bones = in->bones;
    FILE* f = fopen(path, "w");
    if (!f)
        return -1;
    int triangles = 0;
    fprintf(f, "# rood-boi model dump, %d polygons\n", slot->polygons);
    for (int pass = 0; pass < 2; pass++) { /* vertices, then faces */
        int v = 0;
        for (int i = 0; i < slot->polygons; i++) {
            const render_polygon* p = &slot->cpu[i];
            if (p->flags & (RENDER_POLY_SPRITE | RENDER_POLY_RIBBON))
                continue;
            int quad = (p->flags & RENDER_POLY_QUAD) != 0;
            for (int t = 0; t < (quad ? 2 : 1); t++) {
                if (!pass) {
                    for (int k = 0; k < 3; k++) {
                        float world[3];
                        posed_vertex(p, quad_order[t][k], palette, bones, world);
                        fprintf(f, "v %g %g %g %.4f %.4f %.4f\n", world[0], world[1], world[2], p->rgb[quad_order[t][k]][0] / 255.0,
                            p->rgb[quad_order[t][k]][1] / 255.0, p->rgb[quad_order[t][k]][2] / 255.0);
                    }
                } else {
                    unsigned page, clut;
                    posed_texture(p, in, &page, &clut);
                    fprintf(f, "f %d %d %d # tpage %04x clut %04x group 0 flags 00000000 uv %d %d %d %d %d %d code %02x quad %d polygon %x\n",
                        v * 3 + 1, v * 3 + 2, v * 3 + 3, page, clut, p->uv[quad_order[t][0]][0], p->uv[quad_order[t][0]][1],
                        p->uv[quad_order[t][1]][0], p->uv[quad_order[t][1]][1], p->uv[quad_order[t][2]][0], p->uv[quad_order[t][2]][1], p->code,
                        quad ? 1 + t : 0, (unsigned)i);
                    ++triangles;
                }
                ++v;
            }
        }
    }
    return fclose(f) ? -1 : triangles;
}
/* The model as the newest list draws it, for parity checks against a decoder that builds the same model (rood-studio, pc/docs/plans/2026-11-24-
 * standalone-studio-design.md): "RMR1", polygon count, bone count, the instance's override, tpage, clut and colour, the polygons (render_polygon
 * as the renderer holds them) and the bones' palette (world transforms, the pose of that frame). Returns the polygons written, -1 when no list draws it. */
int render_mesh_reference(render_mesh mesh, const char* path)
{
    mesh_slot* slot;
    const list_instance* in;
    render_transform palette[RENDER_MAX_BONES];
    if (!posed_instance(mesh, &slot, &in, palette))
        return -1;
    FILE* f = fopen(path, "wb");
    if (!f)
        return -1;
    int32_t head[8] = { 0x31524d52, slot->polygons, in->bones, in->override, in->tpage, in->clut,
        (int32_t)(in->color[0] | in->color[1] << 8 | in->color[2] << 16), (int32_t)sizeof(render_polygon) };
    fwrite(head, sizeof head, 1, f);
    fwrite(slot->cpu, sizeof(render_polygon), (size_t)slot->polygons, f);
    fwrite(palette, sizeof(render_transform), (size_t)(in->bones > 0 ? in->bones : 0), f);
    fwrite(&posed_camera, sizeof posed_camera, 1, f);
    return fclose(f) ? -1 : slot->polygons;
}
/* The same triangles as render_mesh_dump, in memory (the model studio's texel locator): up to `max`; returns how many (the whole model's
 * count is more than `max` when it is cut off: the return is then max), -1 when no list draws the mesh. Textured polygons only. */
static int mesh_triangles(render_mesh mesh, render_posed_triangle* out, int max, int bind)
{
    mesh_slot* slot;
    const list_instance* in;
    render_transform palette[RENDER_MAX_BONES];
    if (!posed_instance(mesh, &slot, &in, palette))
        return -1;
    int n = 0;
    for (int i = 0; i < slot->polygons && n < max; i++) {
        const render_polygon* p = &slot->cpu[i];
        if ((p->flags & (RENDER_POLY_SPRITE | RENDER_POLY_RIBBON)) || (!bind && !(p->code & 4)))
            continue;
        int quad = (p->flags & RENDER_POLY_QUAD) != 0;
        for (int t = 0; t < (quad ? 2 : 1) && n < max; t++, n++) {
            render_posed_triangle* o = &out[n];
            for (int k = 0; k < 3; k++) {
                int c = quad_order[t][k];
                if (bind) {
                    int bone = p->bone[c] < slot->rest_bones ? p->bone[c] : 0;
                    for (int a = 0; a < 3; ++a)
                        o->position[k][a] = p->position[c][a] + (slot->rest ? slot->rest[bone][a] : 0);
                } else {
                    posed_vertex(p, c, palette, in->bones, o->position[k]);
                }
                o->uv[k][0] = p->uv[c][0], o->uv[k][1] = p->uv[c][1];
            }
            unsigned page, clut;
            posed_texture(p, in, &page, &clut);
            o->tpage = p->code & 4 ? (uint16_t)page : UINT16_MAX, o->clut = (uint16_t)clut;
            o->polygon = i;
            o->quad = quad ? 1 + t : 0;
        }
    }
    return n;
}
int render_mesh_posed(render_mesh mesh, render_posed_triangle* out, int max)
{
    return mesh_triangles(mesh, out, max, 0);
}
int render_mesh_bind_triangles(render_mesh mesh, render_posed_triangle* out, int max)
{
    return mesh_triangles(mesh, out, max, 1);
}
static float surface_material(int objects)
{
    const float object_surface = 0.75f;
    return objects ? object_surface : 1.0f;
}

/* A list carries the viewport's horizontal projection at submission. An
 * interpolated or held camera can replace the lens and pose for the draw. */
static float viewport_focal_x(const render_camera* viewport, float focal_length)
{
    return focal_length * pc_view_k(viewport->view_n);
}

/* Both rasterizers and bounds projection use the same lens and target offset. */
static const render_camera* list_projection(const draw_list* list, const render_target* target, float projection[4])
{
    const render_camera* cam = target->camera ? target->camera : &list->camera;
    projection[0] = viewport_focal_x(&list->camera, cam->h);
    projection[1] = cam->h;
    projection[2] = cam->ofx + (float)target->ox;
    projection[3] = cam->ofy + (float)target->oy;
    return cam;
}

/* Where list `id` draws in `target` (native VRAM pixels x, y, w, h within
 * its drawing area; MSAA copies and syncs only that much): each instance's
 * per-bone boxes of its polygons through the palette it is drawn with,
 * projected. Returns 0 (with the whole drawing area) when that cannot be
 * told (a vertex at or behind the eye), 1 otherwise (w = 0: nothing). */
int render_list_screen_bounds(uint32_t id, const render_target* target, int out[4])
{
    memcpy(out, target->clip, 4 * sizeof(int));
    draw_list* list = find_list(id);
    if (!list)
        return 0;
    float projection[4];
    const render_camera* cam = list_projection(list, target, projection);
    float hx = projection[0];
    float lo[2] = { 1e30f, 1e30f }, hi[2] = { -1e30f, -1e30f };
    static float box[RENDER_MAX_BONES][6];
    render_transform palette[RENDER_MAX_BONES];
    for (int i = 0; i < list->count; i++) {
        const list_instance* in = &list->instances[i];
        mesh_slot* mesh = lookup(in->mesh);
        if (!mesh || in->bones <= 0 || in->bones > RENDER_MAX_BONES)
            continue;
        for (int b = 0; b < in->bones; b++)
            box[b][0] = box[b][1] = box[b][2] = 1e30f, box[b][3] = box[b][4] = box[b][5] = -1e30f;
        for (int p = 0; p < mesh->polygons; p++) {
            const render_polygon* poly = &mesh->cpu[p];
            int corners = poly->flags & RENDER_POLY_QUAD ? 4 : 3;
            for (int c = 0; c < corners; c++) {
                int b = poly->bone[c] < in->bones ? poly->bone[c] : 0;
                for (int k = 0; k < 3; k++) {
                    box[b][k] = fminf(box[b][k], poly->position[c][k]);
                    box[b][k + 3] = fmaxf(box[b][k + 3], poly->position[c][k]);
                }
            }
        }
        instance_palette(list, in, target->t, palette);
        for (int b = 0; b < in->bones; b++) {
            if (box[b][0] > box[b][3])
                continue;
            for (int c = 0; c < 8; c++) {
                float m[3] = { box[b][(c & 1) ? 3 : 0], box[b][(c & 2) ? 4 : 1], box[b][(c & 4) ? 5 : 2] }, w[3], v[3];
                for (int k = 0; k < 3; k++)
                    w[k] = palette[b].rotation[k][0] * m[0] + palette[b].rotation[k][1] * m[1]
                         + palette[b].rotation[k][2] * m[2] + palette[b].translation[k];
                for (int k = 0; k < 3; k++)
                    v[k] = cam->rotation[k][0] * w[0] + cam->rotation[k][1] * w[1] + cam->rotation[k][2] * w[2]
                         + cam->translation[k];
                if (v[2] <= 1.0f)
                    return 0;
                float sx = cam->ofx + hx * v[0] / v[2], sy = cam->ofy + cam->h * v[1] / v[2];
                lo[0] = fminf(lo[0], sx), lo[1] = fminf(lo[1], sy);
                hi[0] = fmaxf(hi[0], sx), hi[1] = fmaxf(hi[1], sy);
            }
        }
    }
    if (lo[0] > hi[0]) {
        out[2] = out[3] = 0;
        return 1;
    }
    /* Into the drawing area (the drawing offset), with a margin. */
    int x0 = (int)floorf(lo[0]) + target->ox - 4, y0 = (int)floorf(lo[1]) + target->oy - 4;
    int x1 = (int)ceilf(hi[0]) + target->ox + 4, y1 = (int)ceilf(hi[1]) + target->oy + 4;
    const int* clip = target->clip;
    x0 = x0 < clip[0] ? clip[0] : x0, y0 = y0 < clip[1] ? clip[1] : y0;
    x1 = x1 > clip[0] + clip[2] ? clip[0] + clip[2] : x1, y1 = y1 > clip[1] + clip[3] ? clip[1] + clip[3] : y1;
    out[0] = x0, out[1] = y0, out[2] = x1 > x0 ? x1 - x0 : 0, out[3] = y1 > y0 ? y1 - y0 : 0;
    return 1;
}
/* The polygon's effective code and texture page in instance `in` (blend,
 * texture override), as the geometry shader computes them. */
static unsigned effective_code(const list_instance* in, const render_polygon* poly)
{
    return in->blend ? (poly->code | 6u) & ~1u : poly->code;
}
static unsigned effective_tpage(const list_instance* in, const render_polygon* poly)
{
    unsigned tpage = poly->tpage;
    if (in->blend) /* the instance's mode replaces the polygon's */
        tpage = (tpage & ~0x60u) | (unsigned)((in->blend - 1) & 3) << 5;
    if (in->override & RENDER_OVERRIDE_TEXTURE)
        tpage |= in->tpage;
    return tpage;
}
static unsigned effective_clut(const list_instance* in, const render_polygon* poly)
{
    return in->override & RENDER_OVERRIDE_TEXTURE ? (in->clut + poly->clut) & 0xffffu : poly->clut;
}
/* The inverse of the list's camera rotation (0: it has none). */
int render_camera_inverse(const render_camera* cam, double inv[3][3])
{
    double r[3][3];
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++)
            r[a][b] = cam->rotation[a][b];
    double det = r[0][0] * (r[1][1] * r[2][2] - r[1][2] * r[2][1]) - r[0][1] * (r[1][0] * r[2][2] - r[1][2] * r[2][0])
               + r[0][2] * (r[1][0] * r[2][1] - r[1][1] * r[2][0]);
    if (det > -1e-12 && det < 1e-12)
        return 0;
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++) {
            int a1 = (b + 1) % 3, a2 = (b + 2) % 3, b1 = (a + 1) % 3, b2 = (a + 2) % 3;
            inv[a][b] = (r[a1][b1] * r[a2][b2] - r[a1][b2] * r[a2][b1]) / det;
        }
    return 1;
}

/* The point of the world `c` projects to, moved on the screen by (dx, dy) pixels (scaled by `k`), at its depth, in the world: as the geometry shader
 * places a sprite's or a ribbon's corner (facing the list's camera). 0: behind the camera. */
static int screen_offset_corner(const render_camera* cam, const double inv[3][3], const float c[3], float dx, float dy, float k, float world[3])
{
    float view[3];
    for (int a = 0; a < 3; a++)
        view[a] = cam->rotation[a][0] * c[0] + cam->rotation[a][1] * c[1] + cam->rotation[a][2] * c[2] + cam->translation[a];
    float z = floorf(view[2]);
    if (z < 1.0f || cam->h <= 0)
        return 0;
    float hx = viewport_focal_x(cam, cam->h);
    float sx = floorf(hx * floorf(view[0]) / z), sy = floorf(cam->h * floorf(view[1]) / z);
    float q[3] = { (sx + dx * k * (hx / cam->h)) * z / hx, (sy + dy * k) * z / cam->h, z };
    for (int a = 0; a < 3; a++) {
        double sum = 0;
        for (int b = 0; b < 3; b++)
            sum += inv[a][b] * (q[b] - cam->translation[b]);
        world[a] = (float)sum;
    }
    return 1;
}

static void posed_point(const render_transform* x, const float position[3], float out[3])
{
    for (int k = 0; k < 3; k++)
        out[k] = x->rotation[k][0] * position[0] + x->rotation[k][1] * position[1] + x->rotation[k][2] * position[2] + x->translation[k];
}

/* A sprite's corners in world space: as the geometry shader places them
 * (facing the list's camera at the centre's depth), back through the camera. */
static int sprite_corners(const draw_list* list, const render_polygon* poly, const render_transform* x,
    float world[4][3])
{
    const render_camera* cam = &list->camera;
    double inv[3][3];
    float c[3], view_z;
    posed_point(x, poly->position[0], c);
    view_z = floorf(cam->rotation[2][0] * c[0] + cam->rotation[2][1] * c[1] + cam->rotation[2][2] * c[2] + cam->translation[2]);
    if (view_z < 1.0f || !render_camera_inverse(cam, inv))
        return 0;
    float k = poly->offset_depth ? (float)poly->offset_depth / view_z : 1.0f;
    for (int v = 0; v < 4; v++)
        if (!screen_offset_corner(cam, inv, c, poly->offset[v][0], poly->offset[v][1], k, world[v]))
            return 0;
    return 1;
}

#define RIBBON_PI 3.14159265358979323846
/* (the geometry stage's snap: whole units and pixels when vertex snapping is on) */
static double snapped(double x)
{
    return pc_vertex_snap ? floor(x) : x;
}
/* A ribbon's edge angle at a segment on the screen (x in the game's pixels: `k` the widescreen narrowing): the game's, the segment's atan2 less a quarter
 * turn (no segment: atan2's 0). The difference is taken to 1/256 of a pixel, so samples the game drew on one row or column, or one pixel, keep their exact
 * angle at its camera (the same row going left: a half turn, as the game's). */
static double ribbon_angle(const double a[2], const double b[2], double k)
{
    double dx = round((b[0] - a[0]) / k * 256.0) / 256.0, dy = round((b[1] - a[1]) * 256.0) / 256.0;
    /* (on one row the game's angle is a half turn when going left, whatever the sign of a zero: a difference that rounds to 0 from below is -0) */
    return (dy == 0 ? (dx < 0 ? RIBBON_PI : 0.0) : atan2(dy, dx)) - RIBBON_PI / 2;
}
/* The edge angle where two segments meet (PC_RIBBON_SHORTER: the mean the shorter way round; PC_RIBBON_MEAN: the plain mean). */
static double ribbon_join(double first, double second, unsigned bits)
{
    double mean = (first + second) / 2, turn = second - first;
    if ((bits & 1u) && fabs(turn) >= RIBBON_PI * 2047.5 / 2048.0) /* (the game's: a turn of 2048 4096ths or more, either way) */
        mean += RIBBON_PI;
    return mean;
}
/* A ribbon quad's edge offsets (screen pixels) at its two samples, from the four samples' screen positions (`on`: in front of the camera), the widths and
 * the join bits (render.h RENDER_POLY_RIBBON; native.geom ribbon_main is the same). */
/* PC_RIBBON_WHOLE: the join in the game's fixed point, angles in 4096ths of a turn: the mean rounded toward zero, the shorter way a half turn more
 * when the turn is 2048 or more either way. */
static double ribbon_join_whole(double first, double second, unsigned bits)
{
    double a = round(first * 2048.0 / RIBBON_PI), b = round(second * 2048.0 / RIBBON_PI), mean = trunc((a + b) / 2);
    if ((bits & 1u) && fabs(b - a) >= 2048)
        mean += 2048;
    return mean * RIBBON_PI / 2048.0;
}
static void ribbon_edges(const double screen[4][2], const int on[4], const float width[2], unsigned bits, double k, double edge[2][2])
{
    double (*join)(double, double, unsigned) = (bits & 16u) ? ribbon_join_whole : ribbon_join;
    double segment = ribbon_angle(screen[0], screen[1], k), at[2] = { segment, segment };
    if ((bits & 3u) && (bits & 4u) && on[2])
        at[0] = join(ribbon_angle(screen[2], screen[0], k), segment, bits);
    if ((bits & 3u) && (bits & 8u) && on[3])
        at[1] = join(segment, ribbon_angle(screen[1], screen[3], k), bits);
    for (int i = 0; i < 2; i++) {
        double x = cos(at[i]) * width[i], y = sin(at[i]) * width[i];
        if (bits & 16u) { /* (as the game's fixed point: the angle in 4096ths, its sine and cosine to 1/4096 (the game's table), the products rounded down) */
            double units = round(at[i] * 2048.0 / RIBBON_PI) * RIBBON_PI / 2048.0;
            x = floor(round(cos(units) * 4096.0) * width[i] / 4096.0), y = floor(round(sin(units) * 4096.0) * width[i] / 4096.0);
        }
        edge[i][0] = x * k, edge[i][1] = y;
    }
}
/* A ribbon's corners in world space: each sample's projection (whole units and pixels, as the geometry stage snaps them) moved by its jitter, plus and
 * minus its edge, at the sample's depth. */
static int ribbon_corners(const draw_list* list, const render_polygon* poly, const render_transform* palette, int bones, float world[4][3])
{
    const render_camera* cam = &list->camera;
    double inv[3][3], view[4][3], screen[4][2], edge[2][2];
    int on[4];
    if (cam->h <= 0 || !render_camera_inverse(cam, inv))
        return 0;
    const double hx = viewport_focal_x(cam, cam->h), k = hx / cam->h;
    for (int v = 0; v < 4; v++) {
        float c[3];
        posed_point(&palette[poly->bone[v] < bones ? poly->bone[v] : 0], poly->position[v], c);
        for (int a = 0; a < 3; a++)
            view[v][a] = snapped(cam->rotation[a][0] * c[0] + cam->rotation[a][1] * c[1] + cam->rotation[a][2] * c[2] + cam->translation[a]);
        on[v] = view[v][2] >= 1.0;
        if (on[v])
            screen[v][0] = snapped(hx * view[v][0] / view[v][2]) + poly->vnormal[v][0] * k, screen[v][1] = snapped(cam->h * view[v][1] / view[v][2]) + poly->vnormal[v][1];
    }
    if (!on[0] || !on[1])
        return 0;
    const float width[2] = { poly->vnormal[0][2], poly->vnormal[1][2] };
    ribbon_edges(screen, on, width, (unsigned)poly->vnormal[2][2], k, edge);
    for (int v = 0; v < 4; v++) {
        int at = v & 1;
        double sign = v < 2 ? 1.0 : -1.0, z = view[at][2];
        double q[3] = { (screen[at][0] + sign * edge[at][0]) * z / hx, (screen[at][1] + sign * edge[at][1]) * z / cam->h, z };
        for (int a = 0; a < 3; a++) {
            double sum = 0;
            for (int b = 0; b < 3; b++)
                sum += inv[a][b] * (q[b] - cam->translation[b]);
            world[v][a] = (float)sum;
        }
    }
    return 1;
}
static uint32_t emit_source, emit_mesh;
static const render_polygon* emit_polygon;
static int emit_index;
void render_emit_tag(uint32_t* source, uint32_t* mesh)
{
    *source = emit_source;
    *mesh = emit_mesh;
}
const render_polygon* render_emit_polygon(void) { return emit_polygon; }
int render_emit_polygon_index(void) { return emit_index; }
static int emit_triangles(uint32_t id, int translucent, int (*keep)(void*, uint32_t), render_triangle_sink emit,
    void* context)
{
    draw_list* list = find_list(id);
    if (!list || list->rules.see_through || list->rules.hole == 2)
        return 0; /* (see-through walls, the hole's region list: the room's own polygons, already the scene's) */
    int emitted = 0;
    render_transform palette[RENDER_MAX_BONES];
    for (int i = 0; i < list->count; i++) {
        const list_instance* in = &list->instances[i];
        mesh_slot* mesh = lookup(in->mesh);
        if (!mesh || !mesh->cpu || (keep && !keep(context, in->mesh)))
            continue;
        instance_palette(list, in, 1.0f, palette);
        for (int p = 0; p < mesh->polygons; p++) {
            const render_polygon* poly = &mesh->cpu[p];
            unsigned code = effective_code(in, poly);
            if (!(code & 2) != !translucent)
                continue;
            float world[4][3];
            int count = poly->flags & RENDER_POLY_QUAD ? 4 : 3;
            if (poly->flags & RENDER_POLY_RIBBON) {
                if (!ribbon_corners(list, poly, palette, in->bones, world))
                    continue;
            } else if (poly->flags & RENDER_POLY_SPRITE) {
                if (!sprite_corners(list, poly, &palette[poly->bone[0] < in->bones ? poly->bone[0] : 0], world))
                    continue;
                count = 4;
            } else
                for (int v = 0; v < count; v++) {
                const render_transform* x = &palette[poly->bone[v] < in->bones ? poly->bone[v] : 0];
                for (int k = 0; k < 3; k++)
                    world[v][k] = x->rotation[k][0] * poly->position[v][0] + x->rotation[k][1] * poly->position[v][1]
                                + x->rotation[k][2] * poly->position[v][2] + x->translation[k];
            }
            unsigned tpage = effective_tpage(in, poly), clut = effective_clut(in, poly);
            emit_source = poly->source, emit_mesh = in->mesh, emit_polygon = poly, emit_index = p;
            static const int corners[2][3] = { { 0, 1, 2 }, { 1, 3, 2 } };
            for (int t = 0; t < (count == 4 ? 2 : 1); t++) {
                float tri[9];
                uint8_t rgb[9], uv[6];
                for (int c = 0; c < 3; c++) {
                    int v = corners[t][c];
                    memcpy(tri + c * 3, world[v], sizeof world[v]);
                    for (int k = 0; k < 3; k++)
                        {
                            int own = poly->rgb[v][k] * in->color[k] >> 7;
                            rgb[c * 3 + k] = in->override & RENDER_OVERRIDE_COLOR ? in->color[k]
                                : in->override & RENDER_OVERRIDE_TINT             ? (uint8_t)(own > 255 ? 255 : own)
                                                                                  : poly->rgb[v][k];
                        }
                    uv[c * 2] = poly->uv[v][0], uv[c * 2 + 1] = poly->uv[v][1];
                }
                emit(context, tri, rgb, uv, code, tpage, clut);
                ++emitted;
            }
        }
    }
    return emitted;
}
int render_list_images(uint32_t id, int (*visit)(void*, unsigned), void* context)
{
    draw_list* list = find_list(id);
    if (!list)
        return -1;
    unsigned last = 0;
    for (int i = 0; i < list->count; i++) {
        unsigned twin = list->instances[i].twin;
        if (twin && twin != last && visit(context, twin))
            return 1;
        last = twin ? twin : last; /* (an actor's instances come together: the twin asked again is cheap once current) */
    }
    return 0;
}
int render_list_pages(uint32_t id, int (*visit)(void*, unsigned, unsigned), void* context)
{
    draw_list* list = find_list(id);
    if (!list)
        return -1;
    unsigned seen[8][2];
    int seen_count = 0;
    for (int i = 0; i < list->count; i++) {
        const list_instance* in = &list->instances[i];
        mesh_slot* mesh = lookup(in->mesh);
        if (!mesh || !mesh->cpu)
            continue;
        for (int p = 0; p < mesh->polygons; p++) {
            const render_polygon* poly = &mesh->cpu[p];
            unsigned tpage = effective_tpage(in, poly), clut = effective_clut(in, poly);
            int known = 0;
            for (int k = 0; k < seen_count && !known; k++)
                known = seen[k][0] == tpage && seen[k][1] == clut;
            if (known)
                continue;
            if (visit(context, tpage, clut))
                return 1;
            seen[seen_count % 8][0] = tpage, seen[seen_count % 8][1] = clut;
            if (seen_count < 8)
                ++seen_count;
            else
                seen_count = 8; /* (a ring of recent pairs: the rest are asked again, which is cheap once current) */
        }
    }
    /* Actor atlas motion (uv_effect_table; native_frag.glsl atlas_texel) samples its source windows, one texel past them for the filter: their
     * pages, at the depth of the list's polygons (the palette is the polygon's own, visited above). */
    for (int i = 0; i < list->texture_motion_count && seen_count; i++) {
        const render_texture_motion* part = &list->texture_motion[i];
        if (!part->destination[2])
            continue;
        const int w = part->destination[2] + 1, h = (part->period_y ? part->period_y : part->destination[3]) + 1;
        for (int at = 0; at < (part->period_y ? 1 : 2); at++) {
            const int x = part->source[at * 2], y = part->source[at * 2 + 1];
            for (int py = y / 256; py <= (y + h - 1) / 256 && py < 2; py++)
                for (int px = x / 64; px <= (x + w - 1) / 64 && px < 16; px++)
                    if (px >= 0 && py >= 0 && visit(context, (seen[0][0] & 0x180u) | (unsigned)px | (unsigned)py << 4, seen[0][1]))
                        return 1;
        }
    }
    return 0;
}
/* The census of the actors' textures drawn without an actor's list (draw_items.c): every textured polygon of the lists begun since the last
 * call (in game frames after `*last`, which it moves on), of the kinds other than the actors' and the room's: its list's kind, its page,
 * palette and texel box. */
void render_lists_census(uint32_t* last, void (*visit)(void* context, int kind, int x, int y, int w, int h, int depth), void* context)
{
    uint32_t since = *last;
    for (int i = 0; i < PHOTO_LIST_COUNT; ++i) {
        const draw_list* list = &lists[i];
        if ((int32_t)(list->serial - since) <= 0 || list->kind <= RENDER_LIST_NONE)
            continue;
        if ((int32_t)(list->serial - *last) > 0)
            *last = list->serial;
        if (list->kind == RENDER_LIST_ACTOR || list->kind == RENDER_LIST_ROOM
            || list->kind == RENDER_LIST_ROOM_HOLE || list->kind == RENDER_LIST_ROOM_SEE)
            continue;
        for (int k = 0; k < list->count; k++) {
            const list_instance* in = &list->instances[k];
            mesh_slot* mesh = lookup(in->mesh);
            for (int p = 0; mesh && mesh->cpu && p < mesh->polygons; p++) {
                const render_polygon* poly = &mesh->cpu[p];
                if (!(poly->code & 4))
                    continue;
                int corners = poly->flags & RENDER_POLY_QUAD ? 4 : 3, box[4] = { 255, 255, 0, 0 };
                for (int c = 0; c < corners; c++) {
                    box[0] = poly->uv[c][0] < box[0] ? poly->uv[c][0] : box[0], box[2] = poly->uv[c][0] > box[2] ? poly->uv[c][0] : box[2];
                    box[1] = poly->uv[c][1] < box[1] ? poly->uv[c][1] : box[1], box[3] = poly->uv[c][1] > box[3] ? poly->uv[c][1] : box[3];
                }
                /* decoded here, where the polygon is known: the place it reads in texels of its depth (0: 4-bit, 1: 8-bit, 2: 15-bit) */
                int depth = pc_tex_depth(effective_tpage(in, poly)), shift = depth == 0 ? 2 : depth == 1 ? 1 : 0;
                visit(context, list->kind, pc_tex_page_x(effective_tpage(in, poly)) + (box[0] >> shift),
                    pc_tex_page_y(effective_tpage(in, poly)) + box[1], ((box[2] - box[0]) >> shift) + 1, box[3] - box[1] + 1, depth);
            }
        }
    }
}
int render_list_triangles(uint32_t id, render_triangle_sink emit, void* context)
{
    return emit_triangles(id, 0, NULL, emit, context);
}
int render_list_triangles_where(uint32_t id, int (*keep)(void* context, uint32_t mesh), render_triangle_sink emit,
    void* context)
{
    return emit_triangles(id, 0, keep, emit, context);
}
int render_list_translucent_triangles(uint32_t id, render_triangle_sink emit, void* context)
{
    return emit_triangles(id, 1, NULL, emit, context);
}

/* ---- animation trace (RPC anim_trace) ----
 * File: "ANTR", version, then per presented image a frame header and its
 * instances (see pc/tools/anim_trace.py, which reads it). Palette entries
 * are 12 floats (rotation rows, then translation). */
static FILE* trace_file;
static int trace_left;
int render_anim_trace(const char* path, int count)
{
    if (trace_file)
        fclose(trace_file);
    trace_file = NULL;
    trace_left = 0;
    if (count <= 0)
        return 0;
    trace_file = fopen(path, "wb");
    if (!trace_file)
        return -1;
    const uint32_t header[2] = { 0x52544e41u /* "ANTR" */, 3 };
    fwrite(header, sizeof header, 1, trace_file);
    trace_left = count;
    return 0;
}
int render_effect_lists(uint32_t* ids, int max)
{
    uint32_t newest = 0;
    int n = 0;
    for (int i = 0; i < PHOTO_LIST_COUNT; i++)
        if (lists[i].rules.effects && lists[i].count > 0 && lists[i].serial - newest < 0x80000000u)
            newest = lists[i].serial;
    for (int i = 0; i < PHOTO_LIST_COUNT && n < max; i++)
        if (lists[i].rules.effects && lists[i].count > 0 && lists[i].serial == newest)
            ids[n++] = lists[i].id;
    return n;
}
int render_anim_trace_effects; /* RPC anim_trace `effects`: the lists that are not object lists too (the effects' world-space polygons) */
int render_anim_trace_remaining(void) { return trace_left; }
static void trace_palette(const render_transform* p, int bones)
{
    float f[RENDER_MAX_BONES * 12];
    for (int b = 0; b < bones; b++) {
        for (int r = 0; r < 3; r++)
            memcpy(f + b * 12 + r * 3, p[b].rotation[r], 3 * sizeof(float));
        memcpy(f + b * 12 + 9, p[b].translation, 3 * sizeof(float));
    }
    fwrite(f, sizeof(float) * 12, (size_t)bones, trace_file);
}
void render_anim_trace_present(unsigned vsync, int replayed, float t, const uint32_t* lists, int count)
{
    if (!trace_file || trace_left <= 0)
        return;
    int instances = 0;
    for (int l = 0; l < count; l++) {
        const draw_list* list = find_list(lists[l]);
        instances += list ? list->count : 0;
    }
    /* frame: vsync, serial of the newest finished frame, replayed, t,
     * instances, phase (the fraction of the vsync: extra presents) */
    extern float pc_present_phase;
    uint32_t frame[6] = { vsync, frame_serial, (uint32_t)replayed, 0, (uint32_t)instances, 0 };
    memcpy(&frame[3], &t, sizeof t);
    memcpy(&frame[5], &pc_present_phase, sizeof pc_present_phase);
    fwrite(frame, sizeof frame, 1, trace_file);
    for (int l = 0; l < count; l++) {
        const draw_list* list = find_list(lists[l]);
        for (int i = 0; list && i < list->count; i++) {
            const list_instance* in = &list->instances[i];
            render_transform drawn[RENDER_MAX_BONES];
            int blended = instance_palette(list, in, t, drawn);
            /* instance: mesh, owner, list id, list serial, index in list,
             * bones | has_previous << 8 | jumped << 9 | blended << 10 |
             * wave << 11 | blend << 12, carrier list id, carrier instance << 8 | bone */
            uint32_t head[8] = { in->mesh, in->owner, list->id, list->serial, (uint32_t)i,
                (uint32_t)in->bones | (uint32_t)in->has_previous << 8 | (uint32_t)instance_jumps(list, in) << 9
                    | (uint32_t)blended << 10 | (uint32_t)(in->wave >= 0) << 11 | (uint32_t)(in->blend & 7) << 12,
                in->carrier_list, (uint32_t)in->carrier_instance << 8 | in->carrier_bone };
            fwrite(head, sizeof head, 1, trace_file);
            const render_transform* now = &list->transforms[in->first];
            trace_palette(drawn, in->bones);
            trace_palette(now, in->bones);
            if (in->has_previous)
                trace_palette(now + in->bones, in->bones);
        }
    }
    if (--trace_left <= 0) {
        fclose(trace_file);
        trace_file = NULL;
    }
}

/* ---- vertex trace (RPC vertex_trace) ---- */
static FILE* vtrace_file;
static int vtrace_left;
int render_vertex_trace(const char* path, int count)
{
    if (vtrace_file)
        fclose(vtrace_file);
    vtrace_file = NULL;
    vtrace_left = 0;
    if (count <= 0)
        return 0;
    vtrace_file = fopen(path, "w");
    if (!vtrace_file)
        return -1;
    fprintf(vtrace_file, "# vsync mesh occurrence polygon corner objects raw(x y z) floored(x y z) raw_screen(x y) floored_screen(x y)\n");
    vtrace_left = count;
    return 0;
}
int render_vertex_trace_remaining(void) { return vtrace_left; }
void render_vertex_trace_present(unsigned vsync, float t, const uint32_t* ids, int count)
{
    extern int pc_hw_view_camera_now(float r[3][3], float tr[3], float* h, float* ofx, float* ofy) __attribute__((weak));
    if (!vtrace_file || vtrace_left <= 0)
        return;
    render_camera cam;
    memset(&cam, 0, sizeof cam);
    if (!pc_hw_view_camera_now || !pc_hw_view_camera_now(cam.rotation, cam.translation, &cam.h, &cam.ofx, &cam.ofy))
        return;
    fprintf(vtrace_file, "# camera %u %g %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.4f %.4f %.4f\n", vsync, t, cam.rotation[0][0], cam.rotation[0][1],
        cam.rotation[0][2], cam.rotation[1][0], cam.rotation[1][1], cam.rotation[1][2], cam.rotation[2][0], cam.rotation[2][1], cam.rotation[2][2],
        cam.translation[0], cam.translation[1], cam.translation[2]);
    for (int l = 0; l < count; l++) {
        const draw_list* list = find_list(ids[l]);
        if (!list)
            continue;
        const float hx = viewport_focal_x(&list->camera, cam.h);
        for (int i = 0; i < list->count; i++) {
            const list_instance* in = &list->instances[i];
            mesh_slot* slot = lookup(in->mesh);
            if (!slot || !slot->cpu || in->blend)
                continue;
            int occurrence = l * 1000; /* the list's place in the frame, then the instance among those of its mesh */
            for (int k = 0; k < i; k++)
                occurrence += list->instances[k].mesh == in->mesh;
            render_transform palette[RENDER_MAX_BONES];
            if (in->bones > 0)
                instance_palette(list, in, t, palette);
            /* the instance's first palette entry (world): a room group's origin, a character's root */
            fprintf(vtrace_file, "# origin %u %d %d %d %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f\n", vsync, list->rules.objects != 0, l, i,
                in->bones > 0 ? palette[0].translation[0] : 0.0f, in->bones > 0 ? palette[0].translation[1] : 0.0f,
                in->bones > 0 ? palette[0].translation[2] : 0.0f, palette[0].rotation[0][0], palette[0].rotation[1][1], palette[0].rotation[2][2],
                palette[0].rotation[0][1], palette[0].rotation[0][2], palette[0].rotation[1][2]);
            int step = slot->polygons / 24 + 1;
            for (int pi = 0; pi < slot->polygons; pi += step) {
                const render_polygon* p = &slot->cpu[pi];
                if (p->flags & (RENDER_POLY_SPRITE | RENDER_POLY_RIBBON))
                    continue;
                for (int c = 0; c < 1; c++) {
                    float w[3], v[3], f[3], a[2], b[2];
                    posed_vertex(p, c, palette, in->bones, w);
                    for (int k = 0; k < 3; k++)
                        v[k] = cam.rotation[k][0] * w[0] + cam.rotation[k][1] * w[1] + cam.rotation[k][2] * w[2] + cam.translation[k];
                    for (int k = 0; k < 3; k++)
                        f[k] = floorf(v[k]);
                    if (v[2] < 64 || f[2] < 1)
                        continue;
                    a[0] = cam.ofx + hx * v[0] / v[2], a[1] = cam.ofy + cam.h * v[1] / v[2];
                    b[0] = cam.ofx + hx * f[0] / f[2], b[1] = cam.ofy + cam.h * f[1] / f[2];
                    if (a[0] < 8 || a[0] > 312 || a[1] < 8 || a[1] > 232)
                        continue; /* (a path that leaves the picture ends: only vertices in view) */
                    fprintf(vtrace_file, "%u %u %d %d %d %d %.4f %.4f %.4f %.0f %.0f %.0f %.4f %.4f %.4f %.4f\n", vsync, in->mesh, occurrence, pi, c,
                        list->rules.objects != 0, v[0], v[1], v[2], f[0], f[1], f[2], a[0], a[1], b[0], b[1]);
                }
            }
        }
    }
    if (--vtrace_left <= 0) {
        fclose(vtrace_file);
        vtrace_file = NULL;
    }
}

/* ---- statistics ---- */

void render_frame_end(const render_stats* hardware)
{
    finished = counting;
    finished.legacy_other_triangles = hardware->legacy_other_triangles;
    finished.narrowed_triangles = hardware->narrowed_triangles;
    finished.skipped_effect_triangles = hardware->skipped_effect_triangles;
    finished.legacy_effect_triangles = hardware->legacy_effect_triangles;
    finished.vram_syncs = hardware->vram_syncs;
    finished.stale_rects = hardware->stale_rects;
    memset(&counting, 0, sizeof counting);
}
/* The game drew a frame (an ordering table: hw_cmd.c pc_hwc_begin_ot), on the game thread. */
void render_frame_drawn(void)
{
    if (!pc_rt_on_thread())
        frame_drawn = 1;
}
/* A field's present (boot_runtime.c pc_field_present): when the game drew a frame in it, the frame serial advances and the meshes no list can
 * name any more go. The serial counts the game's frames, on the game thread, whatever the renderer has done by then: game-side code keys "this
 * frame" on it (a list begun this frame is still the frame's), so it must move once per drawn frame. Counting the frames the renderer closed
 * made it move by none or by two when the renderer had not closed the last frame yet, and a frame then added to the one before (its platform
 * shadows into a list already drawn). The transient and restored meshes and the retire queue are the game thread's too (a destroy is a record
 * in its stream, after the frames that drew the mesh): destroying from the renderer thread wrote into the batch the game thread was filling. */
void render_frame_sync(void)
{
    if (pc_rt_on_thread() || !frame_drawn)
        return;
    frame_drawn = 0;
    ++frame_serial;
    expire_transient();
    photo_meshes_expire();
    mesh_retire_flush(); /* (after the frames this game frame posted: the renderer thread frees what the frame's meshes had) */
}
uint32_t render_frame_serial(void) { return frame_serial; }
/* Game-side code counts its mesh builds here (actor_native.c). */
void render_count_object_mesh_built(void) { counting.object_meshes_built++; }
void render_stats_get(render_stats* stats)
{
    *stats = finished;
    if (photo_presented_instances >= 0)
        stats->instances = photo_presented_instances;
    stats->meshes = live_meshes;
    stats->mesh_polygons = live_polygons;
    stats->mesh_updates = mesh_updates;
    stats->list_bytes = list_bytes(&stats->list_bytes_unneeded, &stats->list_bytes_pooled);
    stats->list_array_events = list_array_events;
    stats->lists_begun = pc_render_lists_begun();
}

/* ---- the editor's cutaway ---- */

/* While the editor's free camera flies (editor_view.cpp sets it every game
 * frame), room polygons standing between the eye and a focus point (the
 * selected light or glow, else Ashley) are cut inside a cone of radius
 * pc_editor_cutaway_radius at the focus, narrowing to the eye (a circle of
 * constant size on screen), with a dithered rim. Cut is a ghost, not a
 * hole: a share of the surface's pixels stays (pc_editor_cutaway_opacity,
 * an ordered dither, so the G-buffer, depth and lighting stay exact for the
 * pixels drawn) and so do its polygon edges, so the room keeps its shape
 * instead of opening onto the black void around it. editor_view.cpp cuts
 * only while the focus is hidden from the eye and fades the cut in and out
 * (`amount`). Ghost pixels carry G-buffer normal alpha 0.55 (a surface,
 * lit as moving geometry), which picking looks through (gpu_hw.c).
 * Room lists only (characters, effects and the ray-traced scene are not
 * touched); off for the game camera. */
int pc_editor_cutaway = 1;
float pc_editor_cutaway_radius = 320;
float pc_editor_cutaway_opacity = 0.3f;
int pc_editor_cutaway_auto = 1;
static int cutaway_on;
static float cutaway_focus[3], cutaway_amount;
void render_cutaway(int on, const float focus[3], float amount)
{
    cutaway_on = on && pc_editor_cutaway && pc_editor_cutaway_radius > 0 && amount > 0.001f;
    cutaway_amount = amount < 0 ? 0 : amount > 1 ? 1 : amount;
    if (cutaway_on)
        memcpy(cutaway_focus, focus, sizeof cutaway_focus);
}
/* The shaders' cut_focus (the focus in the camera's view space with the
 * rows' scales divided out, and the radius; w 0: off) and cut_scale (xyz:
 * 1 / the rows' scales; w: the share of a cut surface's pixels kept, 0 a
 * hole as before ghosts, edges drawn when above 0). */
static void cutaway_params(const draw_list* list, const render_camera* cam, float focus[4], float scale[4])
{
    memset(focus, 0, 4 * sizeof *focus);
    for (int a = 0; a < 3; a++) {
        float length = sqrtf(cam->rotation[a][0] * cam->rotation[a][0] + cam->rotation[a][1] * cam->rotation[a][1]
            + cam->rotation[a][2] * cam->rotation[a][2]);
        scale[a] = length > 1e-9f ? 1.0f / length : 1.0f;
    }
    scale[3] = 1;
    if (!cutaway_on || list->rules.objects || list->rules.effects)
        return;
    float opacity = pc_editor_cutaway_opacity < 0 ? 0 : pc_editor_cutaway_opacity > 1 ? 1 : pc_editor_cutaway_opacity;
    scale[3] = 1 - cutaway_amount * (1 - opacity);
    for (int a = 0; a < 3; a++)
        focus[a] = (cam->rotation[a][0] * cutaway_focus[0] + cam->rotation[a][1] * cutaway_focus[1]
                       + cam->rotation[a][2] * cutaway_focus[2] + cam->translation[a])
            * scale[a];
    focus[3] = pc_editor_cutaway_radius;
}

/* ---- occlusion in play (occlusion.c) ----
 * Per draw: the subjects in the camera's view space with the rows' scales
 * divided out (as v_view; xyz, w the fade at the draw's t), their ellipse
 * (x, y half axes in world units at the subject, z the depth margin, w the
 * silhouette's strength) and the shared parameters (x visibility kept, y
 * softness, z subject count (0 off for this list), w dither: 0 Bayer, 1
 * noise). The geometry stage marks the polygons whose plane separates the
 * eye from a subject (v_cut bits 4-7); the fragment stage leaves out a
 * dithered share of such a polygon's pixels nearer than the subject inside
 * its ellipse. Per instance: x 1 for a character's mesh (never faded), y
 * its silhouette's strength (a subject's own meshes, PS1-ordered object
 * lists: its hidden pixels drawn in a dither of `tint`), z rim weight. */
typedef struct {
    float subject[PC_OCCLUSION_SUBJECTS][4], shape[PC_OCCLUSION_SUBJECTS][4], params[4];
    /* style: x the look (0 dither, 1 soft), y the dither's cell (internal pixels), z its density, w the animated
     * pattern's offset this game frame (0: fixed). Set for every draw (a silhouette reads it with no fade). */
    float style[4];
    /* up: the world's up in the same view space (xyz); feet: each subject's
     * middle above its feet (world units). A fragment more than a little
     * above a subject's feet, nearer than it and inside its ellipse is in
     * front of it whatever its plane (a pillar's narrow side seen edge on,
     * a blade, the cap on a post); the floor it stands on never is. */
    float up[4], feet[4];
} occlusion_draw;
/* Subjects whose meshes have been drawn in this 3D picture (bits; the room list begins one): in the soft look a
 * prop in front of such a subject blends over it, and one drawn before a subject is solid (the subject's hidden
 * pixels blend through it instead: whichever is drawn second blends). */
static unsigned occlusion_drawn;
static void occlusion_list_drawn(const draw_list* list)
{
    if (!list->rules.objects) {
        if (!list->rules.layered && !list->rules.effects)
            occlusion_drawn = 0;
        return;
    }
    const pc_occlusion_subject* s;
    if (!pc_occlusion_subjects_get(&s))
        return;
    for (int i = 0; i < list->count; i++) {
        int subject;
        if (!list->instances[i].blend && pc_occlusion_character(list->transforms[list->instances[i].first].translation, &subject)
            && subject >= 0)
            occlusion_drawn |= 1u << subject;
    }
}
static void occlusion_params(const draw_list* list, const render_camera* cam, float t, occlusion_draw* o)
{
    memset(o, 0, sizeof *o);
    o->style[0] = pc_occlusion_style == PC_OCCLUSION_SOFT ? 1.0f : 0.0f;
    o->style[1] = pc_occlusion_dither_scale < 1 ? 1.0f : pc_occlusion_dither_scale > 16 ? 16.0f : floorf(pc_occlusion_dither_scale + 0.5f);
    o->style[2] = pc_occlusion_dither_density < 0 ? 0.0f : pc_occlusion_dither_density > 2 ? 2.0f : pc_occlusion_dither_density;
    /* Animated: every threshold steps on by the golden ratio each game frame, so a pixel's share over frames is the cover. */
    o->style[3] = pc_occlusion_dither_animate ? (float)fmod((double)render_frame_serial() * 0.6180339887, 1.0) : 0.0f;
    const pc_occlusion_subject* s;
    int n = pc_occlusion_subjects_get(&s);
    if (!n || list->rules.effects || cutaway_on)
        return;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    float scale[3];
    for (int a = 0; a < 3; a++) {
        float length = sqrtf(cam->rotation[a][0] * cam->rotation[a][0] + cam->rotation[a][1] * cam->rotation[a][1]
            + cam->rotation[a][2] * cam->rotation[a][2]);
        scale[a] = length > 1e-9f ? 1.0f / length : 1.0f;
    }
    int any = 0;
    for (int i = 0; i < n && i < PC_OCCLUSION_SUBJECTS; i++) {
        float w[3];
        for (int a = 0; a < 3; a++)
            w[a] = s[i].previous[a] + (s[i].center[a] - s[i].previous[a]) * t;
        for (int a = 0; a < 3; a++)
            o->subject[i][a]
                = (cam->rotation[a][0] * w[0] + cam->rotation[a][1] * w[1] + cam->rotation[a][2] * w[2] + cam->translation[a])
                * scale[a];
        float fade = s[i].fade_previous + (s[i].fade - s[i].fade_previous) * t;
        o->subject[i][3] = o->subject[i][2] > 16 ? fade : 0;
        float strength = s[i].enemy ? pc_occlusion_silhouette_enemy : pc_occlusion_silhouette_ashley;
        o->shape[i][0] = s[i].half_w;
        o->shape[i][1] = s[i].half_h;
        o->shape[i][2] = s[i].body;
        o->shape[i][3] = s[i].hidden * (strength < 0 ? 0 : strength > 1 ? 1 : strength);
        o->feet[i] = s[i].feet_y - s[i].center[1];
        any |= o->subject[i][3] > 0.001f || o->shape[i][3] > 0.001f;
    }
    if (!any)
        return;
    float v = pc_occlusion_visibility < 0 ? 0 : pc_occlusion_visibility > 1 ? 1 : pc_occlusion_visibility;
    float soft = pc_occlusion_softness < 0.01f ? 0.01f : pc_occlusion_softness > 1 ? 1 : pc_occlusion_softness;
    o->params[0] = v, o->params[1] = soft, o->params[2] = (float)(n < PC_OCCLUSION_SUBJECTS ? n : PC_OCCLUSION_SUBJECTS);
    o->params[3] = pc_occlusion_dither ? 1.0f : 0.0f;
    /* world up (y is down) */
    float up[3], length = 0;
    for (int a = 0; a < 3; a++)
        up[a] = -cam->rotation[a][1] * scale[a], length += up[a] * up[a];
    length = sqrtf(length);
    for (int a = 0; a < 3; a++)
        o->up[a] = length > 1e-9f ? up[a] / length : 0;
}
/* See-through cut walls (render_rules.see_through; Native_Rendering.md "See-through cut walls"): per subject (Ashley,
 * and in battle the enemies near him) a capsule from its feet (a) to its head (b) in the list camera's view space with
 * the rows' scales divided out (as the shaders' v_view), a.w the region's radius at the subject (world units), b.w how
 * far in front of its middle a wall must stand to be seen through (its body); params: the wall's opacity in the
 * middle of the region, the edge's share of the radius, the dither's cell (pixels) and pattern (0 Bayer, 1 noise).
 * count 0: nothing to see through (the wall solid everywhere). */
typedef struct {
    int count, style; /* style: PC_WALLS_SEE_SOFT or _DITHER */
    float a[4][4], b[4][4], params[4];
} walls_draw;
static void walls_params(const render_camera* cam, float t, walls_draw* w)
{
    memset(w, 0, sizeof *w);
    w->style = pc_gameplay_walls_see_style == PC_WALLS_SEE_DITHER ? PC_WALLS_SEE_DITHER : PC_WALLS_SEE_SOFT;
    float opacity = pc_gameplay_walls_see_opacity, soft = pc_gameplay_walls_see_softness, cell = pc_gameplay_walls_see_dither_scale;
    w->params[0] = opacity < 0 ? 0 : opacity > 1 ? 1 : opacity;
    w->params[1] = soft < 0.01f ? 0.01f : soft > 1 ? 1 : soft;
    w->params[2] = cell < 1 ? 1.0f : cell > 16 ? 16.0f : floorf(cell + 0.5f);
    w->params[3] = pc_gameplay_walls_see_dither_noise ? 1.0f : 0.0f;
    float radius = pc_gameplay_walls_see_radius;
    if (!(radius > 0) || w->params[0] >= 1)
        return;
    pc_occlusion_body bodies[4];
    int n = pc_occlusion_bodies(bodies, 4, pc_gameplay_walls_see_enemies);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    float scale[3];
    for (int a = 0; a < 3; a++) {
        float length = sqrtf(cam->rotation[a][0] * cam->rotation[a][0] + cam->rotation[a][1] * cam->rotation[a][1]
            + cam->rotation[a][2] * cam->rotation[a][2]);
        scale[a] = length > 1e-9f ? 1.0f / length : 1.0f;
    }
    for (int i = 0; i < n; i++) {
        float c[3], ends[2][3];
        for (int a = 0; a < 3; a++)
            c[a] = bodies[i].previous[a] + (bodies[i].center[a] - bodies[i].previous[a]) * t;
        memcpy(ends[0], c, sizeof c), memcpy(ends[1], c, sizeof c);
        ends[0][1] += bodies[i].height * 0.5f; /* the feet (y is down) */
        ends[1][1] -= bodies[i].height * 0.45f; /* the head */
        float* out[2] = { w->a[w->count], w->b[w->count] };
        int behind = 0;
        for (int e = 0; e < 2; e++) {
            for (int a = 0; a < 3; a++)
                out[e][a] = (cam->rotation[a][0] * ends[e][0] + cam->rotation[a][1] * ends[e][1]
                                + cam->rotation[a][2] * ends[e][2] + cam->translation[a])
                    * scale[a];
            behind |= out[e][2] < 16;
        }
        if (behind)
            continue; /* (at or behind the eye) */
        w->a[w->count][3] = radius * bodies[i].scale;
        w->b[w->count][3] = 28.0f * bodies[i].scale; /* its body's half width (occlusion.c BODY) */
        w->count++;
    }
}
/* Seeing Ashley through walls (render_rules.hole; see_player.c): his chest in the list camera's view space with the
 * rows' scales divided out (as the shaders' v_view; the eye is the origin, so any camera that draws the room), w
 * the tube's radius; the world's up there, w the floor's height above his feet; params: the surface's opacity in
 * the middle, the edge's share of the radius, how far in front of his chest the cut ends, the strength; look: the
 * dither's cell and pattern, his chest's height above his feet, the taper toward the eye. Returns 0 when nothing is cut in this draw. */
typedef struct {
    float axis[4], up[4], params[4], look[4];
} hole_draw;
static int hole_params(const draw_list* list, const render_camera* cam, float t, hole_draw* h)
{
    memset(h, 0, sizeof *h);
    float chest[3], feet[3];
    if (!list->rules.hole || !(list->rules.hole_strength > 0) || !pc_see_player_body(t, chest, feet))
        return 0;
    float scale[3], up[3], length = 0;
    for (int a = 0; a < 3; a++) {
        float l = sqrtf(cam->rotation[a][0] * cam->rotation[a][0] + cam->rotation[a][1] * cam->rotation[a][1]
            + cam->rotation[a][2] * cam->rotation[a][2]);
        scale[a] = l > 1e-9f ? 1.0f / l : 1.0f;
    }
    for (int a = 0; a < 3; a++) {
        h->axis[a] = (cam->rotation[a][0] * chest[0] + cam->rotation[a][1] * chest[1] + cam->rotation[a][2] * chest[2]
                         + cam->translation[a])
            * scale[a];
        up[a] = -cam->rotation[a][1] * scale[a]; /* (y is down) */
        length += up[a] * up[a];
    }
    if (h->axis[2] < 16)
        return 0; /* his chest at or behind the eye */
    length = sqrtf(length);
    for (int a = 0; a < 3; a++)
        h->up[a] = length > 1e-9f ? up[a] / length : 0;
    h->axis[3] = pc_see_player_radius;
    h->up[3] = pc_see_player_floor;
    float opacity = pc_see_player_opacity, soft = pc_see_player_softness, cell = pc_see_player_dither_scale;
    float strength = list->rules.hole_strength;
    h->params[0] = opacity < 0 ? 0 : opacity > 1 ? 1 : opacity;
    h->params[1] = soft < 0.01f ? 0.01f : soft > 1 ? 1 : soft;
    h->params[2] = pc_see_player_stop;
    h->params[3] = strength > 1 ? 1 : strength;
    h->look[0] = cell < 1 ? 1.0f : cell > 16 ? 16.0f : floorf(cell + 0.5f);
    h->look[1] = pc_see_player_dither_noise ? 1.0f : 0.0f;
    h->look[2] = feet[1] - chest[1];
    h->look[3] = pc_see_player_taper < 0 ? 0 : pc_see_player_taper > 1 ? 1 : pc_see_player_taper;
    return pc_see_player_radius > 0 && h->params[0] < 1;
}
/* The instance's occl_instance and occl_tint (see above). */
static void occlusion_instance(const draw_list* list, const list_instance* in, int ordered, float out[4], float tint[4])
{
    memset(out, 0, 4 * sizeof *out);
    memset(tint, 0, 4 * sizeof *tint);
    if (!list->rules.objects)
        return;
    const pc_occlusion_subject* s;
    int n = pc_occlusion_subjects_get(&s);
    int subject = -1;
    int character = n && pc_occlusion_character(list->transforms[in->first].translation, &subject);
    out[0] = character || !pc_occlusion_props ? 1.0f : 0.0f;
    if (!character || subject < 0 || subject >= n || !ordered || in->blend)
        return;
    out[3] = (float)(subject + 1); /* its subject (the soft look's fade share) */
    float strength = s[subject].enemy ? pc_occlusion_silhouette_enemy : pc_occlusion_silhouette_ashley;
    out[1] = s[subject].hidden * (strength < 0 ? 0 : strength > 1 ? 1 : strength);
    out[2] = pc_occlusion_silhouette_rim < 0 ? 0 : pc_occlusion_silhouette_rim > 1 ? 1 : pc_occlusion_silhouette_rim;
    const float* c = s[subject].enemy ? pc_occlusion_tint_enemy : pc_occlusion_tint_ashley;
    float bright = pc_occlusion_silhouette_brightness < 0 ? 0 : pc_occlusion_silhouette_brightness > 4 ? 4 : pc_occlusion_silhouette_brightness;
    for (int a = 0; a < 3; a++)
        tint[a] = (c[a] < 0 ? 0 : c[a] > 1 ? 1 : c[a]) * bright;
    tint[3] = 1;
}

/* ---- drawing ---- */

static const char* vertex_source =
    "#version 330 core\n"
    "layout(location = 0) in vec3 a_pos;\n"
    "layout(location = 1) in vec3 a_normal;\n"
    "layout(location = 2) in uvec4 a_color;\n" /* r, g, b, GPU code */
    "layout(location = 3) in uvec4 a_uvf;\n" /* u, v, polygon flags, bone */
    "layout(location = 4) in uvec2 a_page;\n" /* tpage, clut */
    "layout(location = 5) in uint a_bias;\n" /* ordering-table bias (objects) */
    "layout(location = 6) in uint a_effect;\n" /* animated material (uv_offset entry, 0: none) */
    "layout(location = 7) in uint a_scope;\n" /* emissive scope bits (render_mesh_emissive_scope) */
    "uniform mat3 bone_rotation[64];\n" /* model -> world, per bone */
    "uniform vec3 bone_translation[64];\n"
    "uniform mat3 cam_rotation;\n" /* world -> GTE view (the camera; world first so coincident vertices of different groups transform alike) */
    "uniform vec3 cam_translation;\n"
    "out vec3 g_pos;\n" /* GTE view space, before the GTE's truncation */
    "out vec3 g_normal;\n"
    "flat out uvec4 g_color;\n"
    "flat out uvec4 g_uvf;\n"
    "flat out uvec2 g_page;\n"
    "flat out uint g_bias;\n"
    "flat out uint g_effect;\n"
    "flat out uint g_scope;\n"
    "void main() {\n"
    "    uint b = min(a_uvf.w, 63u);\n"
    "    g_pos = cam_rotation * (bone_rotation[b] * a_pos + bone_translation[b]) + cam_translation;\n"
    "    g_normal = a_normal; g_color = a_color; g_uvf = a_uvf; g_page = a_page; g_bias = a_bias; g_effect = a_effect;\n"
    "    g_scope = a_scope;\n"
    "}\n";
static const char* geometry_source =
    "#version 330 core\n"
    "layout(lines_adjacency) in;\n"
    "layout(triangle_strip, max_vertices = 6) out;\n"
    "in vec3 g_pos[];\n"
    "in vec3 g_normal[];\n"
    "flat in uvec4 g_color[];\n"
    "flat in uvec4 g_uvf[];\n"
    "flat in uvec2 g_page[];\n"
    "flat in uint g_bias[];\n"
    "flat in uint g_effect[];\n"
    "flat in uint g_scope[];\n"
    "uniform ivec4 uv_offset[65];\n" /* animated materials: the UV offset per entry (render_list_uv_effects) */
    "uniform int uv_count;\n" /* entries (0 is none) */
    "uniform mat3 normal_matrix;\n" /* room: inverse transpose of the model-view rotation */
    "uniform vec4 projection;\n" /* horizontal focal length, vertical focal length, target-space centre */
    "uniform vec2 offset;\n" /* OFX, OFY (screen space, for the PS1 area test) */
    "uniform ivec4 rules;\n" /* near bucket, far bucket, LOD bucket, instance bias */
    "uniform ivec2 split;\n" /* subdivision switch, instance subdivision level */
    "uniform vec3 palette_gain;\n"
    "uniform vec4 tint;\n" /* dr, dg, db, fade (vs_render_tintRoomGeometryPrimitives) */
    "uniform vec2 clip_z;\n" /* near, far planes (view z) */
    "uniform int objects;\n" /* object rules (characters) */
    "uniform int zsf3;\n"
    "uniform int vertex_snap;\n"
    "uniform ivec4 override_color;\n" /* rgb, on */
    "uniform ivec4 override_texture;\n" /* tpage, clut, on */
    "uniform ivec2 instance_blend;\n" /* on, tpage blend bits (render_instance.blend) */
    "uniform int translucent;\n" /* 0: opaque polygons only, 1: semi-transparent ones only, 2: all (effects) */
    "uniform ivec2 forced;\n" /* room translucent entries: decided by the game, UVs halved */
    "uniform int order;\n" /* room lists: the instance's first polygon in the list | sequence shift << 24 */
    "noperspective centroid out vec3 v_color_affine;\n"
    "noperspective centroid out vec2 v_uv_affine;\n"
    "smooth centroid out vec3 v_color_persp;\n"
    "smooth centroid out vec2 v_uv_persp;\n"
    "smooth centroid out float v_z;\n"
    "flat out uint v_order;\n" /* room polygons: PS1 draw order key (bucket << 10 | sequence; smaller paints later); objects: their bucket */
    "flat out uvec4 v_state;\n" /* flags, tpage, clut, 0 */
    "flat out vec3 v_normal;\n"
    "flat out uvec4 v_bounds;\n"
    "uniform vec4 cut_focus;\n" /* the editor's cutaway: focus (view space, rows' scales divided out), radius */
    "uniform vec4 cut_scale;\n" /* 1 / the view rows' scales; w: ghost coverage */
    "uniform vec4 occl_subject[4];\n" /* occlusion (occlusion_params): subjects in view space (rows' scales divided out), fade */
    "uniform vec4 occl_params;\n" /* visibility, softness, subject count, dither */
    "smooth centroid out vec3 v_view;\n"
    "flat out int v_cut;\n" /* bit 0: cut; bits 1-3: the triangle's real edges (opposite corner 0, 1, 2); bits 4-7: occlusion subjects behind it */
    "noperspective out vec3 v_bary;\n" /* the corner weights (a ghost's edges) */
    "vec3 p[4];\n"
    "vec2 uv[4];\n"
    "vec3 col[4];\n"
    "vec2 s[4];\n"
    "uint tpage, clut, pcode;\n"
    "uint effect = 0u, halved = 0u;\n"
    "vec3 n;\n"
    "float z_near = 0.0;\n" /* sprites: tested and written at their nearest point */
    "int cut = 0, occl_bits = 0;\n"
    "int tri_edges = 7, corner = 0;\n" /* a quad's diagonal is no edge */
    "uint order_key = 0u;\n"
    "vec2 screen(vec3 q) { return vec2(offset.x + projection.x * q.x / q.z, offset.y + projection.y * q.y / q.z); }\n"
    "float nclip(vec2 a, vec2 b, vec2 c) { return (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y); }\n"
    "void emit(int i) {\n"
    "    vec3 q = p[i];\n"
    "    float a = clip_z.y + clip_z.x, b = clip_z.y - clip_z.x;\n"
    "    gl_Position = vec4((projection.z * q.z + projection.x * q.x) / 512.0 - q.z,\n"
    "                       (projection.w * q.z + projection.y * q.y) / 256.0 - q.z,\n"
    "                       (a * q.z - 2.0 * clip_z.y * clip_z.x) / b, q.z);\n"
    "    v_color_affine = v_color_persp = col[i] / 255.0;\n"
    "    v_uv_affine = v_uv_persp = uv[i];\n"
    "    v_z = q.z - z_near;\n"
    "    v_state = uvec4(pcode & 7u, tpage, clut, effect | (halved << 8) | (g_scope[0] << 16));\n"
    "    v_normal = n;\n"
    "    v_view = q * cut_scale.xyz;\n"
    "    v_cut = cut | (tri_edges << 1) | (occl_bits << 4);\n"
    "    v_bary = vec3(corner == 0 ? 1.0 : 0.0, corner == 1 ? 1.0 : 0.0, corner == 2 ? 1.0 : 0.0);\n"
    "    v_order = order_key;\n"
    "    EmitVertex();\n"
    "}\n"
    "void triangle(int a, int b, int c) {\n"
    "    vec2 lo = min(min(uv[a], uv[b]), uv[c]), hi = max(max(uv[a], uv[b]), uv[c]);\n"
    "    v_bounds = uvec4(clamp(lo, 0.0, 255.0), clamp(hi, 0.0, 255.0));\n"
    "    corner = 0; emit(a); corner = 1; emit(b); corner = 2; emit(c);\n"
    "    EndPrimitive();\n"
    "}\n"
    /* Facing of triangle a, b, c: NCLIP on the GTE's whole-pixel screen
     * positions; behind the camera, the sign of det(p0, p1, p2). */
    "float facing(int a, int b, int c, float zmin) {\n"
    "    return zmin > 0.0 ? nclip(s[a], s[b], s[c]) : dot(cross(p[b] - p[a], p[c] - p[a]), p[a]);\n"
    "}\n"
    /* The same on the unrounded screen positions the polygon is drawn at:
     * objects keep a polygon the PS1 culls when it faces the camera here
     * (a sliver whose whole-pixel NCLIP is 0, a hole at higher internal
     * resolutions; it covers no pixel on the PS1). */
    "float facing_exact(int a, int b, int c, float zmin) {\n"
    "    return zmin > 0.0 ? nclip(screen(p[a]), screen(p[b]), screen(p[c])) : facing(a, b, c, zmin);\n"
    "}\n"
    /* The editor's cutaway (room lists, free camera): a polygon whose
     * plane separates the eye from the focus stands between them; the
     * fragment stage cuts it inside the cone from the eye to the focus.
     * Floors under the focus and walls behind it never separate the two. */
    "void cutaway_test(bool quad) {\n"
    "    if (cut_focus.w <= 0.0) return;\n"
    "    vec3 a = p[0] * cut_scale.xyz, b = p[1] * cut_scale.xyz, c = p[2] * cut_scale.xyz;\n"
    "    vec3 pn = cross(b - a, c - a);\n"
    "    if (quad && dot(pn, pn) < 1e-3) pn = cross(p[3] * cut_scale.xyz - b, c - b);\n"
    "    float l = length(pn);\n"
    "    if (l < 1e-6) return;\n"
    "    pn /= l;\n"
    "    float eye = dot(pn, -a), focus = dot(pn, cut_focus.xyz - a);\n"
    "    if (eye * focus < 0.0 && abs(focus) > 8.0) cut = 1;\n"
    "}\n"
    /* Occlusion in play: a polygon whose plane separates the eye from a
     * subject stands between them (bit 4 + i); floors under it and walls
     * behind it never do. */
    "void occlusion_test(bool quad) {\n"
    "    if (occl_params.z <= 0.0) return;\n"
    "    vec3 a = p[0] * cut_scale.xyz, b = p[1] * cut_scale.xyz, c = p[2] * cut_scale.xyz;\n"
    "    vec3 pn = cross(b - a, c - a);\n"
    "    if (quad && dot(pn, pn) < 1e-3) pn = cross(p[3] * cut_scale.xyz - b, c - b);\n"
    "    float l = length(pn);\n"
    "    if (l < 1e-6) return;\n"
    "    pn /= l;\n"
    "    float eye = dot(pn, -a);\n"
    "    for (int i = 0; i < 4; i++) {\n"
    "        if (float(i) >= occl_params.z || occl_subject[i].w <= 0.0) continue;\n"
    "        float s = dot(pn, occl_subject[i].xyz - a);\n"
    "        if (eye * s < 0.0 && abs(s) > 8.0) occl_bits |= 1 << i;\n"
    "    }\n"
    "}\n"
    "int sz(int i) { return int(clamp(p[i].z, 0.0, 65535.0)); }\n"
    /* Object rules (BATTLE/4B16C.s vs_render_drawModelFlatPolygons/vs_render_drawModelGouraudPolygons). */
    "void object_triangle(int a, int b, int c, float zmin, int bias) {\n"
    "    if (facing(a, b, c, zmin) <= 0.0 && facing_exact(a, b, c, zmin) <= 0.0) return;\n"
    "    int bucket = ((zsf3 * (sz(a) + sz(b) + sz(c))) >> 12) + bias;\n"
    "    if (bucket >= rules.y) return;\n"
    "    order_key = uint(clamp(bucket, 0, 16383));\n" /* its ordering-table bucket (the fragment stage's room test) */
    "    triangle(a, b, c);\n"
    "}\n"
    "void objects_main(uint flags, bool quad, bool twosided) {\n"
    "    if (override_color.w == 1) for (int i = 0; i < 4; i++) col[i] = vec3(override_color.rgb);\n"
    "    if (override_color.w == 2) for (int i = 0; i < 4; i++) col[i] = min(col[i] * vec3(override_color.rgb) / 128.0, vec3(255.0));\n"
    "    float zmin = min(min(p[0].z, p[1].z), min(p[2].z, quad ? p[3].z : p[2].z));\n"
    "    for (int i = 0; i < 4; i++) s[i] = zmin > 0.0 ? floor(screen(p[i])) : vec2(0.0);\n"
    /* Normal: Newell's over the unrounded view positions (0, 1, 3, 2). */
    "    vec3 q[4] = vec3[4](g_pos[0], g_pos[1], quad ? g_pos[3] : g_pos[2], g_pos[2]);\n"
    "    int count = quad ? 4 : 3;\n"
    "    n = vec3(0.0);\n"
    "    for (int i = 0; i < count; i++) {\n"
    "        vec3 a = q[i], b = q[(i + 1) % count];\n"
    "        n += vec3((a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y));\n"
    "    }\n"
    "    float length_ = length(n);\n"
    "    n = length_ > 1e-6 ? n / length_ : vec3(0.0, 0.0, -1.0);\n"
    "    if (dot(n, p[0]) > 0.0) n = -n;\n"
    "    int bias = int(g_bias[0]);\n"
    "    if ((flags & 4u) != 0u) {\n"
    /* The PS1 picks the diagonal from the GTE's OP of the corners' screen
     * positions and depths: (v3 - v0) . ((v2 - v0) x (v1 - v0)). */
    "        vec3 c0 = vec3(s[0], float(sz(0)));\n"
    "        float d = dot(vec3(s[3], float(sz(3))) - c0, cross(vec3(s[2], float(sz(2))) - c0, vec3(s[1], float(sz(1))) - c0));\n"
    "        if (d < 0.0) { object_triangle(0, 1, 2, zmin, bias); object_triangle(1, 3, 2, zmin, bias); }\n"
    "        else { object_triangle(0, 1, 3, zmin, bias); object_triangle(0, 3, 2, zmin, bias); }\n"
    "        return;\n"
    "    }\n"
    "    bool kept = twosided || facing(0, 1, 2, zmin) > 0.0;\n"
    "    bool first = kept || facing_exact(0, 1, 2, zmin) > 0.0, second = quad && (kept || facing_exact(1, 3, 2, zmin) > 0.0);\n"
    "    if (!first && !second) return;\n"
    "    int depth = quad ? (sz(0) + sz(1) + sz(2) + sz(3)) >> 4 : (zsf3 * (sz(0) + sz(1) + sz(2))) >> 12;\n"
    "    if (depth + bias >= rules.y) return;\n"
    "    order_key = uint(clamp(depth + bias, 0, 16383));\n"
    "    if (first) triangle(0, 1, 2);\n"
    "    if (second) triangle(1, 3, 2);\n"
    "}\n"
    /* A screen-aligned sprite (RENDER_POLY_SPRITE): the centre projected as
     * the GTE projects it, the corners at their screen offsets scaled by
     * the depth they were measured at over the centre's depth (X narrowed
     * in widescreen like everything the GTE projects), all at the centre's
     * depth; tested against the surfaces at the sprite's nearest point. */
    "void sprite_main() {\n"
    "    vec3 c = vertex_snap != 0 ? floor(g_pos[0]) : g_pos[0];\n"
    "    if (c.z < 1.0) return;\n"
    "    vec2 sc = vertex_snap != 0 ? floor(screen(c)) : screen(c);\n"
    "    float k = g_normal[0].z > 0.0 ? g_normal[0].z / c.z : 1.0, r = 0.0;\n"
    "    for (int i = 0; i < 4; i++) {\n"
    "        vec2 d = g_normal[i].xy * k;\n"
    "        r = max(r, length(d));\n"
    "        d.x *= projection.x / projection.y;\n"
    "        vec2 q = sc + d;\n"
    "        p[i] = vec3((q.x - offset.x) * c.z / projection.x, (q.y - offset.y) * c.z / projection.y, c.z);\n"
    "    }\n"
    "    z_near = min(r * c.z / projection.y, c.z - 1.0);\n"
    "    n = vec3(0.0, 0.0, -1.0);\n"
    "    triangle(0, 1, 2);\n"
    "    triangle(1, 3, 2);\n"
    "}\n"
    "void main() {\n"
    "    uint code = g_color[0].a, flags = g_uvf[0].z;\n"
    /* A blended instance: textured, modulated, semi-transparent. */
    "    if (instance_blend.x != 0) code = (code | 6u) & ~1u;\n"
    /* Semi-transparent polygons draw at their translucent markers. */
    "    if (translucent != 2 && ((code & 2u) != 0u) != (translucent != 0)) return;\n"
    "    pcode = code;\n"
    "    bool quad = (flags & 1u) != 0u, twosided = (flags & 2u) != 0u;\n"
    "    for (int i = 0; i < 4; i++) {\n"
    "        p[i] = vertex_snap != 0 ? floor(g_pos[i]) : g_pos[i];\n"
    "        uv[i] = vec2(g_uvf[i].xy);\n"
    "        col[i] = vec3(g_color[i].rgb);\n"
    "    }\n"
    /* An animated material: the offset the game's effect writes into the
     * polygon's UV bytes this frame, added per vertex with the bytes' wrap. */
    "    effect = g_effect[0];\n"
    "    if (effect != 0u && int(effect) < uv_count) {\n"
    "        for (int i = 0; i < 4; i++) uv[i] = vec2((g_uvf[i].xy + uvec2(uv_offset[effect].xy)) & 255u);\n"
    "    } else effect = 0u;\n"
    "    tpage = g_page[0].x;\n"
    "    clut = g_page[0].y;\n"
    /* A blended instance's mode replaces the polygon's own bits. */
    "    if (instance_blend.x != 0) tpage = (tpage & ~0x60u) | uint(instance_blend.y);\n"
    "    if (override_texture.z != 0) { tpage |= uint(override_texture.x); clut = (uint(override_texture.y) + clut) & 0xffffu; }\n"
    "    if ((flags & 8u) != 0u) { sprite_main(); return; }\n"
    "    if (objects != 0) { objects_main(flags, quad, twosided); return; }\n"
    /* Sort depth: the largest vertex SZ (the GTE saturates to 0..65535). */
    "    float zmax = max(max(p[0].z, p[1].z), p[2].z);\n"
    "    if (quad) zmax = max(zmax, p[3].z);\n"
    "    int sz = int(clamp(floor(zmax), 0.0, 65535.0));\n"
    /* Back faces: NCLIP < 0 on the GTE's whole-pixel screen positions, as
     * the PS1 tests them (edge-on slivers have area 0 there and are kept:
     * they fill seams); behind the camera, the sign of det(p0, p1, p2),
     * which is NCLIP's for vertices in front of it. A quad whose first
     * triangle faces away is kept if its other one (3, 2, 1) does not. */
    "    float zmin = min(min(p[0].z, p[1].z), min(p[2].z, quad ? p[3].z : p[2].z));\n"
    "    for (int i = 0; i < 4; i++) s[i] = zmin > 0.0 ? floor(screen(p[i])) : vec2(0.0);\n"
    /* Translucent room polygons the game already kept (its back-face and
     * ordering-table tests, its UV halving decision). */
    "    if (forced.x != 0) {\n"
    "        if (forced.y != 0) {\n"
    "            for (int i = 0; i < 4; i++) uv[i] = floor(uv[i] * 0.5);\n"
    "            tpage = (tpage - 1u) & 0xffffu;\n"
    "            halved = 1u;\n"
    "        }\n"
    "    } else {\n"
    "    float a0 = facing(0, 1, 2, zmin);\n"
    "    float a1 = !quad ? a0 : facing(3, 2, 1, zmin);\n"
    "    if (!twosided && a0 < 0.0 && (!quad || a1 < 0.0)\n"
    "        && (vertex_snap != 0 || (facing_exact(0, 1, 2, zmin) < 0.0 && (!quad || facing_exact(3, 2, 1, zmin) < 0.0)))) return;\n"
    /* Ordering-table range. */
    "    int bucket = sz >> 2;\n"
    "    if (bucket < rules.x) return;\n"
    "    bucket += rules.w;\n"
    "    if (bucket < rules.x || bucket >= rules.y) return;\n"
    /* The PS1 paints the room back to front by bucket; within a bucket the
     * polygon linked first paints last (linking at the bucket's head). */
    "    order_key = (uint(clamp(bucket, 0, 16383)) << 10)\n"
    "        | min(uint(((order & 0xffffff) + gl_PrimitiveIDIn) >> (order >> 24)), 1023u);\n"
    /* Distance UV halving, except for polygons the PS1 subdivides (large
     * on screen and near: their leaves keep full UVs). */
    "    bool subdivided = false;\n"
    "    if (split.x != 0 && split.y - (sz >> 9) > 0 && zmin > 0.0) {\n"
    "        float area = a0;\n"
    "        if (!quad && area < 0.0) area = -area;\n"
    "        if (quad && area < 0.0 && !twosided) area = a1;\n"
    "        subdivided = area < 0.0 || area >= 512.0;\n" /* (unsigned) area >= 0x200 */
    "    }\n"
    "    if (!subdivided && bucket >= rules.z) {\n"
    "        for (int i = 0; i < 4; i++) uv[i] = floor(uv[i] * 0.5);\n"
    "        tpage = (tpage - 1u) & 0xffffu;\n"
    "        halved = 1u;\n"
    "    }\n"
    "    }\n"
    "    if (tint != vec4(0.0)) {\n"
    "        for (int i = 0; i < 4; i++) {\n"
    "            vec3 c = col[i];\n"
    "            if (tint.w != 0.0) {\n"
    "                float grey = (c.r * 5.0 + c.g * 9.0 + c.b * 2.0) / 16.0;\n"
    "                c = clamp(floor(c + (grey - c) * tint.w / 4096.0), 0.0, 255.0);\n"
    "            }\n"
    "            col[i] = clamp(c + tint.xyz, 0.0, 255.0);\n"
    "        }\n"
    "    }\n"
    "    uint clut_row = (clut >> 6) & 511u;\n"
    "    if (palette_gain != vec3(1.0) && (pcode & 5u) == 4u && ((tpage >> 7) & 3u) < 2u\n"
    "        && clut_row >= 224u && clut_row < 227u && (clut & 63u) >= 48u) {\n"
    "        for (int i = 0; i < 4; i++)\n"
    "            col[i] = clamp(col[i] * palette_gain, 0.0, 255.0);\n"
    "    }\n"
    /* View-space normal facing the camera, as gpu_hw.c reconstructs it. */
    "    n = normal_matrix * g_normal[0];\n"
    "    float length_ = length(n);\n"
    "    n = length_ > 1e-6 ? n / length_ : vec3(0.0, 0.0, -1.0);\n"
    "    if (dot(n, p[0]) > 0.0) n = -n;\n"
    "    cutaway_test(quad);\n"
    "    occlusion_test(quad);\n"
    "    tri_edges = quad ? 6 : 7;\n"
    "    triangle(0, 1, 2);\n"
    "    tri_edges = 5;\n"
    "    if (quad) triangle(1, 3, 2);\n"
    "}\n";
static const char* fragment_source =
    "#version 330 core\n"
    "noperspective centroid in vec3 v_color_affine;\n"
    "noperspective centroid in vec2 v_uv_affine;\n"
    "smooth centroid in vec3 v_color_persp;\n"
    "smooth centroid in vec2 v_uv_persp;\n"
    "smooth centroid in float v_z;\n"
    "flat in uint v_order;\n"
    "flat in uvec4 v_state;\n"
    "flat in vec3 v_normal;\n"
    "flat in uvec4 v_bounds;\n"
    "smooth centroid in vec3 v_view;\n"
    "flat in int v_cut;\n"
    "noperspective in vec3 v_bary;\n"
    "uniform vec4 cut_focus;\n"
    "uniform vec4 cut_scale;\n"
    "uniform vec4 instance_cut;\n" /* render_instance.cut: share left out (x) */
    "uniform vec4 occl_subject[4];\n" /* occlusion (occlusion_params): subject (view space), fade */
    "uniform vec4 occl_shape[4];\n" /* ellipse half axes, depth margin (world units), silhouette strength */
    "uniform vec4 occl_params;\n" /* visibility, softness, subject count, dither */
    "uniform vec4 occl_instance;\n" /* a character's mesh (x), its silhouette strength (y), rim weight (z) */
    "uniform vec4 occl_tint;\n" /* its silhouette's colour */
    "uniform vec4 occl_up;\n" /* the world's up in view space (occlusion_draw) */
    "uniform vec4 occl_feet;\n" /* each subject's middle above its feet */
    "uniform vec4 occl_style;\n" /* the dither's cell, density, animated offset (y, z, w; occlusion_draw.style; the soft look is Vulkan's) */
    "uniform int perspective;\n"
    "uniform int filtering;\n"
    "uniform uint window;\n"
    "uniform int mask_set;\n"
    "uniform usampler2D vram;\n"
    "uniform float surface;\n" /* G-buffer normal alpha: 1 room, 0.75 moving (objects) */
    "uniform int depth_pass;\n" /* objects, pass 2: depth of the visible fragments only */
    "uniform sampler2D surface_depth;\n"
    "uniform int painter;\n" /* objects drawn in PS1 order (render_list_order) */
    "uniform sampler2D surface_before;\n" /* the native surfaces' depth before this list */
    /* The room list in PS1 order: its polygon on top's order key (as depth)
     * and its own depth; how far behind it a PS1-ordered polygon painted
     * after it still wins (pc_native_actor_window; 0: off). */
    "uniform sampler2D room_key;\n"
    "uniform sampler2D room_only;\n"
    "uniform float actor_window;\n"
    "uniform int semi_pass;\n" /* translucent draws: 1 opaque texels only, 2 translucent texels only */
    "uniform int surface_test;\n" /* translucent draws: hidden behind surface_depth (1 exact, 2 room tolerance, 3 decal slack);
                                     * 4: a room list's ordered pass (near-coplanar slack, room_slack) */
    "uniform vec2 room_slack;\n" /* surface_test 4: relative, absolute (GTE units) */
    "uniform int room_order;\n" /* a room list's ordered pass: depth is the PS1 draw order key */
    "uniform int layer_slack;\n" /* objects, other room blocks: tested room_slack nearer (1), and written so into the surfaces (2) */
    "uniform usampler2D emissive_map;\n" /* emissive texels' slot map (emissive.glsl) */
    "uniform int emissive_on;\n"
    "uniform ivec4 uv_window[65];\n" /* animated materials: base u, v, size u, v */
    "uniform ivec4 uv_offset[65];\n"
    "uniform int uv_count, objects;\n"
    "uniform vec4 uv_shift[65];\n" /* interpolated offset still to come u, v; wrap period u, v */
    "uniform float actor_rim;\n" /* a character's rim light (actor_rim.h): its slot's tag / 255, 0 none */
    "layout(location = 0) out vec4 color;\n"
    "layout(location = 1) out vec4 normal_out;\n"
    "layout(location = 2) out vec4 albedo_out;\n"
    "layout(location = 3) out vec4 shade_out;\n"
    /* Texel decoding as gpu_hw.c's draw shader. */
    "uint fetch(int x, int y) { return texelFetch(vram, ivec2(x & 1023, y & 511), 0).r; }\n"
    "uint texel_at(uint u, uint v, uint tpage, uint clut, uint win) {\n"
    "    uint mx = (win & 31u) * 8u, my = ((win >> 5) & 31u) * 8u;\n"
    "    u = ((u & ~mx) | ((((win >> 10) & 31u) * 8u) & mx)) & 255u;\n"
    "    v = ((v & ~my) | ((((win >> 15) & 31u) * 8u) & my)) & 255u;\n"
    "    int tx = int(tpage & 15u) * 64, ty = int((tpage >> 4) & 1u) * 256;\n"
    "    int cx = int(clut & 63u) * 16, cy = int((clut >> 6) & 511u);\n"
    "    uint depth = (tpage >> 7) & 3u;\n"
    "    if (depth == 0u)\n"
    "        return fetch(cx + int((fetch(tx + int(u >> 2), ty + int(v)) >> ((u & 3u) * 4u)) & 15u), cy);\n"
    "    if (depth == 1u)\n"
    "        return fetch(cx + int((fetch(tx + int(u >> 1), ty + int(v)) >> ((u & 1u) * 8u)) & 255u), cy);\n"
    "    return fetch(tx + int(u), ty + int(v));\n"
    "}\n"
    "vec3 rgb(uint t) { return vec3(float(t & 31u), float((t >> 5) & 31u), float((t >> 10) & 31u)); }\n"
    PC_GLSL_EMISSIVE
    /* An animated material between game frames: texels past the effect's
     * window wrap back by its period (the game's scroll wraps there). */
    "ivec2 uv_wrap(ivec2 t, uint e, float k) {\n"
    "    for (int a = 0; a < 2; a++) {\n"
    "        if (uv_window[e][a + 2] <= 0) continue;\n"
    "        float r = float(t[a]) - floor(float(uv_window[e][a]) * k);\n"
    "        int p = int(floor(uv_shift[e][a + 2] * k));\n"
    "        if (r >= floor(float(uv_window[e][a + 2]) * k)) t[a] -= p; else if (r < 0.0) t[a] += p;\n"
    "    }\n"
    "    return t;\n"
    "}\n"
    "// An actor scroll samples the atlas at the source window's position at\n"
    "// image time. The original texel still determines coverage and blend mode.\n"
    "uint atlas_texel(ivec2 p, int texels_per_word, uint clut) {\n"
    "    uint word = fetch(p.x / texels_per_word, p.y);\n"
    "    if (texels_per_word == 1) return word;\n"
    "    int bits = 16 / texels_per_word;\n"
    "    int index = int((word >> ((p.x % texels_per_word) * bits)) & ((1u << bits) - 1u));\n"
    "    return fetch(int(clut & 63u) * 16 + index, int((clut >> 6) & 511u));\n"
    "}\n"
    "vec3 atlas_motion(vec3 color, uvec2 at, uint tpage, uint clut, uint texel) {\n"
    "    int first = uv_offset[0].x;\n"
    "    if (first == 0 || (window & 0xfffffu) != 0u || texel == 0u) return color;\n"
    "    int depth = int((tpage >> 7) & 3u);\n"
    "    if (depth > 2) return color;\n"
    "    int pack = 4 >> depth;\n"
    "    ivec2 p = ivec2(int(tpage & 15u) * 64 * pack, int((tpage >> 4) & 1u) * 256) + ivec2(at & 255u);\n"
    "    for (int i = first; i < uv_count; i++) {\n"
    "        float phase = uv_shift[i].x;\n"
    "        ivec4 dest = uv_offset[i];\n"
    "        ivec2 rel = p - dest.xy * ivec2(pack, 1);\n"
    "        if (phase == 0.0 || any(lessThan(rel, ivec2(0))) || any(greaterThanEqual(rel, dest.zw * ivec2(pack, 1))))\n"
    "            continue;\n"
    "        ivec4 sources = uv_window[i];\n"
    "        int period = int(uv_shift[i].w);\n"
    "        vec2 src;\n"
    "        if (period > 0) {\n"
    "            src = vec2(sources.x * pack + rel.x, mod(float(rel.y) + mix(float(sources.z), float(sources.w), phase), float(period)));\n"
    "        } else {\n"
    "            src = mix(vec2(sources.xy), vec2(sources.zw), phase) * vec2(pack, 1) + vec2(rel);\n"
    "        }\n"
    "        ivec2 base = ivec2(floor(src));\n"
    "        vec2 f = fract(src);\n"
    "        vec3 sum = vec3(0.0);\n"
    "        for (int j = 0; j < 4; j++) {\n"
    "            ivec2 axis = ivec2(j & 1, j >> 1);\n"
    "            float w = (axis.x == 0 ? 1.0 - f.x : f.x) * (axis.y == 0 ? 1.0 - f.y : f.y);\n"
    "            if (w == 0.0) continue;\n"
    "            ivec2 sample_at = base + axis;\n"
    "            if (period > 0) sample_at.y = sources.y + sample_at.y % period;\n"
    "            uint sample_texel = atlas_texel(sample_at, pack, clut);\n"
    "            if (sample_texel == 0u || ((sample_texel ^ texel) & 0x8000u) != 0u) return color;\n"
    "            sum += rgb(sample_texel) * w;\n"
    "        }\n"
    "        return sum;\n"
    "    }\n"
    "    return color;\n"
    "}\n"
    /* 4 x 4 ordered dither threshold (Bayer) in [0, 1). */
    "float bayer4(ivec2 q) {\n"
    "    int a = (q.x ^ q.y) & 3, b = q.y & 3;\n"
    "    return float(((a & 1) << 3) | ((b & 1) << 2) | ((a >> 1) << 1) | (b >> 1)) / 16.0 + 1.0 / 32.0;\n"
    "}\n"
    /* Occlusion's dither (fixed to the screen's pixels, the same every
     * frame unless animated): 8 x 8 Bayer, or interleaved gradient noise,
     * in cells of occl_style.y pixels. */
    "float bayer8(ivec2 q) {\n"
    "    int a = (q.x ^ q.y) & 7, b = q.y & 7;\n"
    "    return float(((a & 1) << 5) | ((b & 1) << 4) | ((a & 2) << 2) | ((b & 2) << 1) | ((a & 4) >> 1) | ((b & 4) >> 2)) / 64.0 + 1.0 / 128.0;\n"
    "}\n"
    "float occl_threshold(ivec2 q) {\n"
    "    if (occl_style.y > 1.0) q = ivec2(floor(vec2(q) / occl_style.y));\n"
    "    float t = occl_params.w > 0.5 ? fract(52.9829189 * fract(dot(vec2(q) + 0.5, vec2(0.06711056, 0.00583715)))) : bayer8(q);\n"
    "    return occl_style.w > 0.0 ? fract(t + occl_style.w) : t;\n"
    "}\n"
    "float occl_dense(float cover) { return occl_style.z == 1.0 ? cover : clamp(1.0 - (1.0 - cover) * occl_style.z, 0.0, 1.0); }\n"
    "void main() {\n"
    /* The editor's cutaway: inside the cone from the eye to the focus (its
     * radius at the focus cut_focus.w: a circle of constant size on
     * screen), a ghost out to 3/4 of the radius (cut_scale.w of its pixels
     * kept, and its edges), blending to solid at the radius. */
    "    vec3 bary_step = fwidth(v_bary);\n" /* outside the branch: derivatives stay defined */
    "    bool ghost = false;\n"
    "    if ((v_cut & 1) != 0) {\n"
    "        vec3 f = cut_focus.xyz;\n"
    "        float t = clamp(dot(v_view, f) / max(dot(f, f), 1e-6), 0.0, 1.0);\n"
    "        float keep = clamp((length(v_view - f * t) / max(cut_focus.w * t, 1e-3) - 0.75) * 4.0, 0.0, 1.0);\n"
    "        float cover = mix(cut_scale.w, 1.0, keep);\n"
    "        if (cut_scale.w > 0.0 && cover < 1.0) {\n"
    "            vec3 d = v_bary / max(bary_step, vec3(1e-6));\n" /* pixels to each edge */
    "            int e = v_cut >> 1;\n"
    "            float near_edge = min(min((e & 1) != 0 ? d.x : 1e9, (e & 2) != 0 ? d.y : 1e9), (e & 4) != 0 ? d.z : 1e9);\n"
    "            if (near_edge < 1.0) cover = 1.0;\n"
    "        }\n"
    "        if (cover < bayer4(ivec2(gl_FragCoord.xy))) discard;\n"
    "        ghost = keep < 0.5;\n"
    "    }\n"
    /* A dithered share of the whole instance left out (gameplay smart
     * walls fading). */
    "    if (instance_cut.x > 0.0 && 1.0 - instance_cut.x < bayer4(ivec2(gl_FragCoord.xy))) discard;\n"
    /* Occlusion in play: a polygon between the eye and a subject, nearer
     * than it, inside its ellipse on the screen, keeps occl_params.x of
     * its pixels at the centre, more toward the rim, all beyond it.
     * Semi-transparent texels (a save point's light, glass) hide nothing:
     * never faded (decided below, once the texel is known). */
    "    float occl_cover = 1.0;\n"
    "    if (occl_params.z > 0.0 && occl_instance.x == 0.0 && v_view.z > 1.0) {\n"
    "        vec2 sp = v_view.xy / v_view.z;\n"
    "        float fade = 0.0;\n"
    "        for (int i = 0; i < 4; i++) {\n"
    "            vec4 s = occl_subject[i];\n"
    "            if (s.w <= 0.0 || v_view.z > s.z - occl_shape[i].z * 0.5) continue;\n"
    /* in front: its plane separates the eye from the subject, or it stands
     * above the subject's feet (not the floor under it) */
    "            if (((v_cut >> (4 + i)) & 1) == 0 && dot(v_view - s.xyz, occl_up.xyz) + occl_feet[i] < 12.0) continue;\n"
    "            vec2 d = (sp - s.xy / s.z) * s.z / max(occl_shape[i].xy, vec2(1.0));\n"
    "            fade = max(fade, (1.0 - smoothstep(1.0 - occl_params.y, 1.0, length(d))) * s.w);\n"
    "        }\n"
    "        occl_cover = occl_dense(1.0 - fade * (1.0 - occl_params.x));\n"
    "    }\n"
    "    float depth = clamp(v_z / 65536.0, 0.0, 1.0);\n"
    /* Objects and other room blocks are painted after the room surfaces
     * they lie on (their buckets are nearer): tested as if room_slack
     * nearer, so a model or floor marker on a surface wins as on the PS1. */
    "    float tested = layer_slack != 0 ? max(depth * (1.0 - room_slack.x) - room_slack.y / 65536.0, 0.0) : depth;\n"
    /* PS1 order within a model: hidden only by what was drawn before the
     * model (the room, other models); its own polygons paint over each
     * other in the order drawn. */
    /* Occlusion's silhouettes: a subject's own pixels hidden by a surface
     * drawn before it (by more than 8 units) are drawn, in a dither of
     * occl_instance.y (more toward its rim), in occl_tint, unlit, at the
     * surface's depth. */
    "    bool silhouette = false;\n"
    "    float silhouette_depth = 0.0;\n"
    "    if (painter != 0) {\n"
    "        ivec2 q = ivec2(gl_FragCoord.xy);\n"
    "        float before = texelFetch(surface_before, q, 0).r;\n"
    /* The room's PS1 order near its own surfaces (vk native_frag.glsl). */
    "        bool ordered = actor_window > 0.0 && tested > before && before < 1.0\n"
    "            && v_z <= before * 65536.0 + actor_window && before == texelFetch(room_only, q, 0).r\n"
    "            && v_order < (uint(texelFetch(room_key, q, 0).r * 16777215.0 + 0.5) >> 10);\n"
    "        if (tested > before && !ordered) {\n"
    "            if (occl_instance.y <= 0.0 || depth_pass != 0 || v_z < before * 65536.0 + 8.0) discard;\n"
    "            float rim = smoothstep(0.25, 0.9, 1.0 - abs(dot(normalize(v_normal), normalize(-v_view))));\n"
    "            float cover = occl_instance.y * mix(1.0, rim, occl_instance.z);\n"
    "            if (occl_style.z != 1.0) cover = clamp(cover * occl_style.z, 0.0, 1.0);\n"
    "            if (cover < occl_threshold(ivec2(gl_FragCoord.xy) + ivec2(3, 5))) discard;\n"
    "            silhouette = true;\n"
    "            silhouette_depth = before;\n"
    "        }\n"
    "    }\n"
    "    if (depth_pass != 0 && painter == 0 && tested > texelFetch(surface_depth, ivec2(gl_FragCoord.xy), 0).r + 1.0 / 4194304.0)\n"
    "        discard;\n"
    "    if (surface_test != 0) {\n"
    "        float surface_z = texelFetch(surface_depth, ivec2(gl_FragCoord.xy), 0).r;\n"
    /* Room translucent polygons lie on or against room surfaces (glass in
     * its frame, light over a floor): the packet path's room slack. */
    "        if (surface_test == 1 ? tested > surface_z + 1.0 / 4194304.0\n"
    "            : surface_test == 2 ? surface_z < 1.0 && v_z > surface_z * 65536.0 * 1.002 + 1.0\n"
    /* Drop shadows and effects: the packet path's slack for things on or
     * against surfaces (decals, shadows on the floor). */
    "            : surface_test == 3 ? surface_z < 1.0 && v_z > surface_z * 65536.0 * 1.02 + 8.0\n"
    /* A room list's ordered pass: only fragments on (or within the slack
     * of) the nearest room surface take part. */
    "                                : v_z > surface_z * 65536.0 * (1.0 + room_slack.x) + room_slack.y)\n"
    "            discard;\n"
    "    }\n"
    "    uint code = v_state.x, tpage = v_state.y, clut = v_state.z;\n"
    "    vec3 v_color = perspective != 0 ? v_color_persp : v_color_affine;\n"
    "    vec2 v_uv = perspective != 0 ? v_uv_persp : v_uv_affine;\n"
    "    vec3 c = v_color, albedo = v_color;\n"
    "    vec4 shade = vec4(v_color, 0.5);\n"
    "    uint mask = uint(mask_set);\n"
    "    bool semi = (code & 2u) != 0u;\n"
    "    if ((code & 4u) != 0u) {\n"
    /* Interpolation at the polygon's edge pixels can land just outside its
     * UV range: stay inside it (pages are atlases of unrelated images). */
    "        uvec2 at = uvec2(clamp(floor(v_uv + 0.0001), vec2(v_bounds.xy), vec2(v_bounds.zw)));\n"
    "        uint e = v_state.w & 255u;\n"
    "        float k = (v_state.w & 256u) != 0u ? 0.5 : 1.0;\n"
    "        vec2 sh = e != 0u ? uv_shift[e].xy * k : vec2(0.0);\n"
    "        bool moving = sh != vec2(0.0);\n"
    "        if (moving) at = uvec2(uv_wrap(ivec2(floor(clamp(v_uv + 0.0001, vec2(v_bounds.xy), vec2(v_bounds.zw) + 0.999) + sh)), e, k));\n"
    "        uint t = texel_at(at.x & 255u, at.y & 255u, tpage, clut, window);\n"
    "        vec3 texel = rgb(t);\n"
    "        if (filtering != 0) {\n"
    "            vec2 q = v_uv - 0.5 + sh;\n"
    "            vec2 f = fract(q);\n"
    "            ivec2 base = ivec2(floor(q));\n"
    "            vec3 sum = vec3(0.0);\n"
    "            float cover = 0.0;\n"
    "            for (int i = 0; i < 4; i++) {\n"
    "                ivec2 s = clamp(base + ivec2(i & 1, i >> 1), ivec2(floor(vec2(v_bounds.xy) + sh)), ivec2(floor(vec2(v_bounds.zw) + sh)));\n"
    "                if (moving) s = uv_wrap(s, e, k);\n"
    "                uint tk = texel_at(uint(s.x) & 255u, uint(s.y) & 255u, tpage, clut, window);\n"
    "                float w = ((i & 1) != 0 ? f.x : 1.0 - f.x) * ((i >> 1) != 0 ? f.y : 1.0 - f.y);\n"
    "                if (tk != 0u) { sum += rgb(tk) * w; cover += w; }\n"
    "            }\n"
    "            if (cover < 0.5) discard;\n"
    "            texel = sum / cover;\n"
    "            if (t == 0u) t = 0x7fffu;\n"
    "        }\n"
    "        texel = atlas_motion(texel, at, tpage, clut, t);\n"
    "        if (t == 0u) discard;\n"
    /* Only texels with the STP bit are semi-transparent. */
    "        semi = semi && (t & 0x8000u) != 0u;\n"
    "        mask |= t >> 15;\n"
    "        c = (code & 1u) != 0u ? texel / 31.0 : min(texel * v_color * (255.0 / 128.0), 31.0) / 31.0;\n"
    "        albedo = texel / 31.0;\n"
    "        shade = (code & 1u) != 0u ? vec4(vec3(128.0 / 255.0), 1.0) : vec4(v_color, 1.0);\n"
    /* Emissive texels (emissive.glsl): never darkened; the shade carries the emission. */
    "        if (emissive_on != 0)\n"
    "            emissive_apply(at.x & 255u, at.y & 255u, tpage, window, t, v_state.w >> 16, c, albedo, shade);\n"
    "    }\n"
    "    if ((semi_pass == 1 && semi) || (semi_pass == 2 && !semi)) discard;\n"
    "    uint occl_blend = (tpage >> 5) & 3u;\n" /* additive light (B + F, B + F/4) hides nothing: never faded */
    "    if (occl_cover < 1.0 && !(semi && (occl_blend == 1u || occl_blend == 3u)) && occl_cover < occl_threshold(ivec2(gl_FragCoord.xy))) discard;\n"
    "    if (silhouette) {\n"
    "        color = vec4(occl_tint.rgb, float(mask));\n"
    "        normal_out = vec4(0.5, 0.5, 0.0, 0.0);\n" /* unlit */
    "        albedo_out = vec4(occl_tint.rgb, 1.0);\n"
    "        shade_out = vec4(occl_tint.rgb, 0.5);\n"
    "        gl_FragDepth = silhouette_depth;\n"
    "        return;\n"
    "    }\n"
    "    color = vec4(c, float(mask));\n"
    "    normal_out = vec4(normalize(v_normal) * 0.5 + 0.5, ghost ? 0.55 : surface);\n"
    /* A character with the game's rim light: its slot's tag in the albedo's alpha (1 elsewhere); the present pass
     * lights the band (gl_present.c actor_rim, as Vulkan's scaled.frag). */
    "    albedo_out = vec4(albedo, actor_rim > 0.0 && objects != 0 ? actor_rim : 1.0);\n"
    "    shade_out = shade;\n"
    "    gl_FragDepth = room_order != 0 ? float(v_order) / 16777215.0 : layer_slack == 2 ? tested : depth;\n"
    "}\n";
static GLint u_bone_rotation, u_bone_translation, u_normal_matrix, u_projection, u_offset, u_rules, u_split, u_tint, u_palette_gain,
    u_clip_z, u_perspective, u_filtering, u_window, u_mask_set, u_vram, u_objects, u_zsf3, u_override_color,
    u_override_texture, u_surface, u_depth_pass, u_surface_depth, u_painter, u_surface_before, u_instance_blend,
    u_translucent, u_forced, u_semi_pass, u_surface_test, u_order, u_room_slack, u_room_order, u_layer_slack,
    u_room_key, u_room_only, u_actor_window, u_cut_focus, u_cut_scale, u_instance_cut, u_occl_subject, u_occl_shape, u_occl_params, u_occl_instance, u_occl_tint, u_occl_up, u_occl_feet, u_occl_style, u_uv_offset, u_uv_count, u_uv_window,
    u_uv_shift, u_actor_rim, u_emissive_map, u_emissive_on, u_cam_rotation, u_cam_translation, u_vertex_snap;
static GLuint element_buffer; /* PS1 draw order, streamed per list */

static int ensure_program(void)
{
    if (program)
        return 1;
    if (program_failed)
        return 0;
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        program = 1; /* vk_render.inc builds its pipelines on first use */
        return 1;
    }
#endif
    program = pc_gl_program3(vertex_source, geometry_source, fragment_source);
    if (!program) {
        program_failed = 1;
        fprintf(stderr, "[render] native drawing unavailable (shader)\n");
        return 0;
    }
#define U(name) u_##name = gl_GetUniformLocation(program, #name)
    U(normal_matrix);
    U(projection);
    U(offset);
    U(rules);
    U(split);
    U(tint);
    U(palette_gain);
    U(clip_z);
    U(perspective);
    U(filtering);
    U(window);
    U(mask_set);
    U(vram);
    U(emissive_map);
    U(emissive_on);
    U(objects);
    U(zsf3);
    U(cam_rotation);
    U(cam_translation);
    U(vertex_snap);
    U(override_color);
    U(override_texture);
    U(surface);
    U(depth_pass);
    U(surface_depth);
    U(painter);
    U(surface_before);
    U(instance_blend);
    U(translucent);
    U(forced);
    U(semi_pass);
    U(surface_test);
    U(order);
    U(room_slack);
    U(room_order);
    U(layer_slack);
    U(room_key);
    U(room_only);
    U(actor_window);
    U(cut_focus);
    U(cut_scale);
    U(instance_cut);
    U(occl_subject);
    U(occl_shape);
    U(occl_params);
    U(occl_instance);
    U(actor_rim);
    U(occl_tint);
    U(occl_up);
    U(occl_feet);
    U(occl_style);
#undef U
    gl_GenBuffers(1, &element_buffer);
    u_bone_rotation = gl_GetUniformLocation(program, "bone_rotation[0]");
    u_bone_translation = gl_GetUniformLocation(program, "bone_translation[0]");
    u_uv_offset = gl_GetUniformLocation(program, "uv_offset[0]");
    u_uv_count = gl_GetUniformLocation(program, "uv_count");
    u_uv_window = gl_GetUniformLocation(program, "uv_window[0]");
    u_uv_shift = gl_GetUniformLocation(program, "uv_shift[0]");
    return 1;
}

/* Model -> view for each palette entry (camera * world), uploaded as the
 * bone uniforms; the room's normal matrix from entry 0. */
static void upload_palette(const render_camera* cam, const render_transform* palette, int bones, int room)
{
    static float rot[RENDER_MAX_BONES * 9], tr[RENDER_MAX_BONES * 3];
    double r0[3][3];
    for (int b = 0; b < bones; b++) {
        const render_transform* w = &palette[b];
        if (pc_vertex_snap) {
            /* the PS1's: one camera-composed matrix per bone, as the GTE had it (the same floats the vertex stage always summed;
             * a whole-unit position then floors the same way), the camera stage the identity */
            for (int a = 0; a < 3; a++) {
                double t = cam->translation[a];
                for (int c = 0; c < 3; c++) {
                    double r = 0;
                    for (int k = 0; k < 3; k++)
                        r += (double)cam->rotation[a][k] * w->rotation[k][c];
                    rot[b * 9 + c * 3 + a] = (float)r;
                }
                for (int k = 0; k < 3; k++)
                    t += (double)cam->rotation[a][k] * w->translation[k];
                tr[b * 3 + a] = (float)t;
            }
            continue;
        }
        for (int a = 0; a < 3; a++) {
            for (int c = 0; c < 3; c++)
                rot[b * 9 + c * 3 + a] = w->rotation[a][c]; /* column-major */
            tr[b * 3 + a] = w->translation[a];
        }
    }
    gl_UniformMatrix3fv(u_bone_rotation, bones, GL_FALSE, rot);
    gl_Uniform3fv(u_bone_translation, bones, tr);
    float cr[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 }, ct[3] = { 0, 0, 0 };
    for (int a = 0; a < 3 && !pc_vertex_snap; a++) {
        for (int c = 0; c < 3; c++)
            cr[c * 3 + a] = cam->rotation[a][c];
        ct[a] = cam->translation[a];
    }
    gl_UniformMatrix3fv(u_cam_rotation, 1, GL_FALSE, cr);
    gl_Uniform3fv(u_cam_translation, 1, ct);
    gl_Uniform1i(u_vertex_snap, pc_vertex_snap);
    if (room && bones > 0) {
        for (int a = 0; a < 3; a++)
            for (int c = 0; c < 3; c++) {
                r0[a][c] = 0;
                for (int k = 0; k < 3; k++)
                    r0[a][c] += (double)cam->rotation[a][k] * palette[0].rotation[k][c];
            }
        /* Normals: the inverse transpose (the cofactor matrix; scale does
         * not matter, the shader normalises). */
        float cof[9];
        for (int a = 0; a < 3; a++)
            for (int b = 0; b < 3; b++) {
                int a1 = (a + 1) % 3, a2 = (a + 2) % 3, b1 = (b + 1) % 3, b2 = (b + 2) % 3;
                cof[b * 3 + a] = (float)(r0[a1][b1] * r0[a2][b2] - r0[a1][b2] * r0[a2][b1]);
            }
        gl_UniformMatrix3fv(u_normal_matrix, 1, GL_FALSE, cof);
    }
}
/* render_instance.cut at blend t (frame interpolation between game frames). */
static float instance_cut(const list_instance* in, float t)
{
    if (in->cut <= 0 && in->cut_previous <= 0)
        return 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    float cut = in->cut_previous + (in->cut - in->cut_previous) * t;
    return cut < 0 ? 0 : cut > 1 ? 1 : cut;
}
/* Evaluate continuous vertex attributes before applying the image's palette.
 * Both versions have the same faces. The endpoint uses the tick mesh verbatim. */
static mesh_vertex* morph_vertices(const list_instance* in, const mesh_slot* now, const render_target* target)
{
    if (!target->interp_effects || target->t <= 0.0f || target->t >= 1.0f || !in->previous_mesh)
        return NULL;
    const mesh_slot* old = lookup(in->previous_mesh);
    if (!old || !old->cpu || !now->cpu || old->polygons != now->polygons)
        return NULL;
    mesh_vertex* vertices = mesh_vertices(now->cpu, now->polygons, now->scope, now->variant);
    if (!vertices)
        return NULL;
    for (int i = 0; i < now->polygons; i++) {
        const render_polygon* was = &old->cpu[i];
        for (int j = 0; j < 4; j++) {
            int corner = (was->flags & RENDER_POLY_QUAD) || j < 3 ? j : 2;
            mesh_vertex* v = &vertices[i * 4 + j];
            if (was->flags & RENDER_POLY_SPRITE) {
                v->r = (uint8_t)lroundf(was->rgb[corner][0] + (v->r - was->rgb[corner][0]) * target->t);
                v->g = (uint8_t)lroundf(was->rgb[corner][1] + (v->g - was->rgb[corner][1]) * target->t);
                v->b = (uint8_t)lroundf(was->rgb[corner][2] + (v->b - was->rgb[corner][2]) * target->t);
                /* Both offsets are measured at their own tick's depth.
                 * Put them in the same units before blending, then let the
                 * sprite shader scale to the image's depth as usual. */
                float depth_ratio = was->offset_depth / v->normal[2];
                for (int axis = 0; axis < 2; axis++) {
                    float before = was->offset[corner][axis] * depth_ratio;
                    v->normal[axis] = before + (v->normal[axis] - before) * target->t;
                }
                corner = 0; /* every sprite vertex shares the centre */
            }
            float* pos = v->position;
            for (int k = 0; k < 3; k++)
                pos[k] = was->position[corner][k] + (pos[k] - was->position[corner][k]) * target->t;
        }
    }
    return vertices;
}

static void gl_bind_instance_mesh(const list_instance* in, const mesh_slot* mesh, const render_target* target)
{
    mesh_vertex* vertices = morph_vertices(in, mesh, target);
    if (!vertices) {
        gl_BindVertexArray(mesh->vao);
        return;
    }
    static GLuint vao, vbo;
    if (!vao) {
        gl_GenVertexArrays(1, &vao);
        gl_GenBuffers(1, &vbo);
        gl_BindVertexArray(vao);
        gl_BindBuffer(GL_ARRAY_BUFFER, vbo);
        mesh_attributes();
    } else {
        gl_BindVertexArray(vao);
        gl_BindBuffer(GL_ARRAY_BUFFER, vbo);
    }
    gl_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)mesh->polygons * 4 * sizeof *vertices), vertices, GL_STREAM_DRAW);
    free(vertices);
}

/* Uniforms and vertex array for one instance; returns its mesh. */
static mesh_slot* use_instance(const draw_list* list, const list_instance* in, const render_target* target,
    const render_camera* cam, int pass, int* interpolated)
{
    mesh_slot* mesh = lookup(in->mesh);
    if (!mesh)
        return NULL;
    render_transform palette[RENDER_MAX_BONES];
    if (instance_palette(list, in, target->t, palette) && pass == 0)
        ++*interpolated;
    upload_palette(cam, palette, in->bones, !list->rules.objects);
    gl_Uniform4i(u_rules, list->rules.near_bucket, list->rules.far_bucket, list->rules.lod_bucket, in->bias);
    gl_Uniform2i(u_split, list->rules.subdivision, in->subdivision_level);
    gl_Uniform4i(u_override_color, in->color[0], in->color[1], in->color[2], in->override & RENDER_OVERRIDE_COLOR ? 1 : in->override & RENDER_OVERRIDE_TINT ? 2 : 0);
    gl_Uniform4i(u_override_texture, in->tpage, in->clut, in->override & RENDER_OVERRIDE_TEXTURE ? 1 : 0, 0);
    gl_Uniform2i(u_instance_blend, in->blend != 0, in->blend ? ((in->blend - 1) & 3) << 5 : 0);
    gl_Uniform4f(u_instance_cut, instance_cut(in, target->t), 0, 0, 0);
    float occl[4], tint[4];
    occlusion_instance(list, in, list->order_used > 0 && list->rules.objects && target->surface_before, occl, tint);
    gl_Uniform4fv(u_occl_instance, 1, occl);
    gl_Uniform4fv(u_occl_tint, 1, tint);
    float rim = 0;
    if (in->rim[3] > 0) { /* the rim's slot, its offset through this camera (view = rotation x world; vk_render.inc the same) */
        float view[3];
        for (int a = 0; a < 3; a++)
            view[a] = cam->rotation[a][0] * in->rim_offset[0] + cam->rotation[a][1] * in->rim_offset[1]
                + cam->rotation[a][2] * in->rim_offset[2];
        rim = (float)pc_actor_rim_slot(in->rim, in->rim_offset, view) / 255.0f;
    }
    gl_Uniform1f(u_actor_rim, rim);
    gl_bind_instance_mesh(in, mesh, target);
    return mesh;
}
/* The room order key's sequence (within a bucket): the list's polygons in
 * the order the game walks them, shifted right to fit 10 bits. */
static int order_shift(const draw_list* list)
{
    int total = 0, shift = 0;
    for (int i = 0; i < list->count; i++) {
        mesh_slot* mesh = lookup(list->instances[i].mesh);
        if (mesh)
            total += mesh->polygons;
    }
    while (shift < 20 && (total - 1) >> shift >= 1024)
        ++shift;
    return shift;
}
static void draw_instances(const draw_list* list, const render_target* target, const render_camera* cam, int pass,
    int* interpolated)
{
    int painter = list->order_used > 0 && list->rules.objects && target->surface_before;
    gl_Uniform1i(u_painter, painter);
    if (!painter) {
        int base = 0, shift = order_shift(list);
        for (int i = 0; i < list->count; i++) {
            if (list->instances[i].blend)
                continue; /* wholly semi-transparent: drawn at translucent markers */
            mesh_slot* mesh = use_instance(list, &list->instances[i], target, cam, pass, interpolated);
            if (mesh) {
                gl_Uniform1i(u_order, base | shift << 24);
                gl_DrawArrays(GL_LINES_ADJACENCY, 0, mesh->polygons * 4);
                base += mesh->polygons;
            }
        }
    } else {
        /* PS1 order: each polygon paints over the ones before it (across
         * the list's instances); only the surfaces from before the list
         * hide it. One element range per run of the same instance. */
        static uint32_t* indices;
        static int capacity;
        if (list->order_used * 4 > capacity) {
            capacity = list->order_used * 4;
            uint32_t* grown = realloc(indices, (size_t)capacity * sizeof *indices);
            if (!grown)
                return;
            indices = grown;
        }
        for (int k = 0; k < list->order_used; k++)
            for (int c = 0; c < 4; c++)
                indices[k * 4 + c] = (list->order[k] & 0xffff) * 4 + (unsigned)c;
        gl_BindBuffer(GL_ELEMENT_ARRAY_BUFFER, element_buffer);
        gl_BufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)list->order_used * 4 * sizeof *indices), indices,
            GL_STREAM_DRAW);
        gl_DepthFunc(GL_ALWAYS);
        int current = -1;
        mesh_slot* mesh = NULL;
        for (int k = 0; k < list->order_used;) {
            int instance = (int)(list->order[k] >> 16), run = k;
            while (run < list->order_used && (int)(list->order[run] >> 16) == instance)
                ++run;
            if (instance < list->count && !list->instances[instance].blend) {
                if (instance != current) {
                    mesh = use_instance(list, &list->instances[instance], target, cam, pass, interpolated);
                    current = instance;
                    /* the element buffer is vertex array state */
                    gl_BindBuffer(GL_ELEMENT_ARRAY_BUFFER, element_buffer);
                }
                int valid = mesh != NULL;
                for (int q = k; valid && q < run; q++)
                    valid = (int)(list->order[q] & 0xffff) < mesh->polygons;
                if (valid)
                    gl_DrawElements(GL_LINES_ADJACENCY, (run - k) * 4, GL_UNSIGNED_INT,
                        (void*)(uintptr_t)((size_t)k * 4 * sizeof *indices));
            }
            k = run;
        }
        gl_BindVertexArray(0);
        gl_BindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        gl_DepthFunc(pass == 0 ? GL_LESS : GL_ALWAYS);
    }
    if (target->count_stats && pass == 0)
        for (int i = 0; i < list->count; i++) {
            mesh_slot* mesh = lookup(list->instances[i].mesh);
            if (!mesh)
                continue;
            if (list->rules.objects) {
                counting.object_instances++;
                counting.object_triangles += mesh->triangles;
            } else if (list->rules.layered) {
                counting.layered_instances++;
            } else {
                counting.instances++;
                counting.native_triangles += mesh->triangles;
            }
        }
}

/* Objects and other room blocks lying on room surfaces (pc_native_room_order):
 * 1 when they test with the slack. */
static int layer_slack(const draw_list* list)
{
    return pc_hwc_native_draw_settings()->room_order && (list->rules.objects || list->rules.layered) && !list->rules.effects;
}
/* State shared by list and translucent draws: framebuffer, viewport,
 * drawing area, program and the list's uniforms. */
static const render_camera* begin_draw(const draw_list* list, const render_target* target, GLuint fbo)
{
    float projection[4];
    const render_camera* cam = list_projection(list, target, projection);
    int sx = target->scale_x, sy = target->scale_y;
    const int* clip = target->clip;
    gl_BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl_Viewport(0, 0, 1024 * sx, 512 * sy);
    gl_Enable(GL_SCISSOR_TEST);
    gl_Scissor(clip[0] * sx, clip[1] * sy, clip[2] > 0 ? clip[2] * sx : 0, clip[3] > 0 ? clip[3] * sy : 0);
    gl_DepthMask(GL_TRUE);
    gl_Enable(GL_DEPTH_TEST);
    gl_DepthFunc(GL_LESS);
    gl_Disable(GL_BLEND);
    unsigned emissive_texture = 0;
    int emissive_on = pc_hw_emissive(&emissive_texture);
    gl_UseProgram(program);
    gl_ActiveTexture(GL_TEXTURE1); /* never the depth attached for pass 1 */
    gl_BindTexture(GL_TEXTURE_2D, 0);
    gl_ActiveTexture(GL_TEXTURE7);
    gl_BindTexture(GL_TEXTURE_2D, emissive_texture);
    gl_ActiveTexture(GL_TEXTURE0);
    gl_BindTexture(GL_TEXTURE_2D, target->vram);
    gl_Uniform1i(u_vram, 0);
    gl_Uniform1i(u_emissive_map, 7);
    gl_Uniform1i(u_emissive_on, emissive_on);
    gl_Uniform1i(u_surface_depth, 1);
    gl_Uniform1i(u_surface_before, 2);
    gl_Uniform1i(u_room_key, 3);
    gl_Uniform1i(u_room_only, 4);
    gl_Uniform1f(u_actor_window, 0.0f);
    gl_Uniform1i(u_depth_pass, 0);
    gl_Uniform1i(u_painter, 0);
    gl_Uniform1i(u_translucent, 0);
    gl_Uniform2i(u_forced, 0, 0);
    gl_Uniform1i(u_semi_pass, 0);
    gl_Uniform1i(u_surface_test, 0);
    gl_Uniform1i(u_order, 0);
    gl_Uniform1i(u_room_order, 0);
    gl_Uniform2f(u_room_slack, pc_native_room_slack[0], pc_native_room_slack[1]);
    gl_Uniform1i(u_layer_slack, layer_slack(list));
    gl_Uniform1i(u_perspective, target->perspective);
    gl_Uniform1i(u_filtering, target->filtering);
    gl_Uniform1ui(u_window, target->window);
    gl_Uniform1i(u_mask_set, target->mask_set);
    gl_Uniform4fv(u_projection, 1, projection);
    gl_Uniform2f(u_offset, cam->ofx, cam->ofy);
    gl_Uniform3fv(u_palette_gain, 1, list_gain);
    gl_Uniform4f(u_tint, (float)list->tint[0], (float)list->tint[1], (float)list->tint[2], (float)list->tint[3]);
    gl_Uniform2f(u_clip_z, 1.0f, 65536.0f);
    gl_Uniform1i(u_objects, list->rules.objects != 0);
    gl_Uniform1i(u_zsf3, list->rules.zsf3);
    gl_Uniform1f(u_surface, surface_material(list->rules.objects));
    float cut_focus[4], cut_scale[4];
    cutaway_params(list, cam, cut_focus, cut_scale);
    gl_Uniform4fv(u_cut_focus, 1, cut_focus);
    gl_Uniform4fv(u_cut_scale, 1, cut_scale);
    occlusion_draw occl;
    occlusion_params(list, cam, target->t, &occl);
    gl_Uniform4fv(u_occl_subject, PC_OCCLUSION_SUBJECTS, occl.subject[0]);
    gl_Uniform4fv(u_occl_shape, PC_OCCLUSION_SUBJECTS, occl.shape[0]);
    gl_Uniform4fv(u_occl_params, 1, occl.params);
    gl_Uniform4fv(u_occl_up, 1, occl.up);
    gl_Uniform4fv(u_occl_feet, 1, occl.feet);
    gl_Uniform4fv(u_occl_style, 1, occl.style);
    /* Animated materials (render_list_uv_effects). */
    static uv_effect_gpu table[RENDER_MAX_UV_EFFECTS + 1];
    static GLint offsets[(RENDER_MAX_UV_EFFECTS + 1) * 4], windows[(RENDER_MAX_UV_EFFECTS + 1) * 4];
    static GLfloat shifts[(RENDER_MAX_UV_EFFECTS + 1) * 4];
    int entries = uv_effect_table(list, target->t, target->interp_effects, table);
    for (int i = 0; i < entries; i++)
        for (int k = 0; k < 4; k++) {
            offsets[i * 4 + k] = table[i].offset[k];
            windows[i * 4 + k] = table[i].window[k];
            shifts[i * 4 + k] = table[i].shift[k];
        }
    gl_Uniform1i(u_uv_count, entries);
    gl_Uniform4iv(u_uv_offset, entries, offsets);
    gl_Uniform4iv(u_uv_window, entries, windows);
    gl_Uniform4fv(u_uv_shift, entries, shifts);
    return cam;
}
static void end_draw(void)
{
    gl_BindVertexArray(0);
    gl_Disable(GL_DEPTH_TEST);
    gl_Disable(GL_SCISSOR_TEST);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* Whether the last room list kept its order keys and depth in the
 * target's room_key / room_only (draw_room_ordered; pc_native_actor_window). */
static int room_keyed;
/* The target's depth over its drawing area into `to` (a room key framebuffer). */
static void keep_room_depth(const render_target* target, GLuint to)
{
    int x0 = target->clip[0] * target->scale_x, y0 = target->clip[1] * target->scale_y;
    int x1 = x0 + target->clip[2] * target->scale_x, y1 = y0 + target->clip[3] * target->scale_y;
    gl_Disable(GL_SCISSOR_TEST);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, target->fbo);
    gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
    gl_BlitFramebuffer(x0, y0, x1, y1, x0, y0, x1, y1, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    gl_BindFramebuffer(GL_FRAMEBUFFER, target->fbo);
    gl_Enable(GL_SCISSOR_TEST);
}
static int draw_room_ordered(draw_list* list, const render_target* target)
{
    room_keyed = 0;
    int keep = target->room_key_fbo && target->room_only_fbo;
    static const float far_depth = 1.0f;
    const render_camera* cam = begin_draw(list, target, target->object_fbo);
    uv_trace_record(list, target->t);
    int interpolated = 0;
    /* A: the nearest surface into the surfaces' depth. */
    gl_ClearBufferfv(GL_DEPTH, 0, &far_depth);
    gl_ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    draw_instances(list, target, cam, 0, &interpolated);
    gl_Disable(GL_SCISSOR_TEST);
    if (target->surface_sync) /* MSAA: pass A's depth into the surfaces pass B reads */
        target->surface_sync();
    gl_Enable(GL_SCISSOR_TEST);
    /* B: colour and G-buffer, PS1 order among the surfaces on it. */
    gl_BindFramebuffer(GL_FRAMEBUFFER, target->fbo);
    gl_ClearBufferfv(GL_DEPTH, 0, &far_depth);
    gl_ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gl_ActiveTexture(GL_TEXTURE1);
    gl_BindTexture(GL_TEXTURE_2D, target->surface_depth);
    gl_ActiveTexture(GL_TEXTURE0);
    gl_Uniform1i(u_surface_test, 4);
    gl_Uniform1i(u_room_order, 1);
    draw_instances(list, target, cam, 1, &interpolated);
    gl_Uniform1i(u_surface_test, 0);
    gl_Uniform1i(u_room_order, 0);
    if (keep) /* the winning polygons' order keys, for the object lists after it */
        keep_room_depth(target, target->room_key_fbo);
    /* C: the real depth of the surfaces drawn. */
    gl_ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    gl_DepthFunc(GL_ALWAYS);
    gl_Uniform1i(u_depth_pass, 1);
    draw_instances(list, target, cam, 1, &interpolated);
    gl_Uniform1i(u_depth_pass, 0);
    gl_DepthFunc(GL_LESS);
    gl_ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gl_ActiveTexture(GL_TEXTURE1);
    gl_BindTexture(GL_TEXTURE_2D, 0);
    gl_ActiveTexture(GL_TEXTURE0);
    if (keep) { /* the room's own depth: where an object list's surfaces before it are still the room's */
        keep_room_depth(target, target->room_only_fbo);
        room_keyed = 1;
    }
    end_draw();
    if (target->count_stats)
        counting.lists++;
    else
        counting.interpolated_instances += interpolated;
    return list->count;
}
/* Draw list `id` into the target (render_gl.h). A room list resets depth
 * over the drawing area first: in the ordering table, what came before it
 * is behind it. An object list (or a layered room list) is depth-tested
 * against the native surfaces drawn so far (target->surface_depth) and adds
 * itself to them. Returns the instances drawn, or -1 when the list is gone. */
int render_draw_list(uint32_t id, const render_target* target)
{
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        return vk_draw_list(id, target);
#endif
    draw_list* list = find_list(id);
    if (!list || !program)
        return -1;
    if (list->rules.see_through || list->rules.hole == 2)
        return 0; /* see-through cut walls, seeing Ashley through walls: Vulkan only (OpenGL keeps the game's look) */
    int layered = list->rules.objects || list->rules.layered;
    if (layered && (!target->object_fbo || !target->surface_depth))
        return -1;
    /* A room list in PS1 order (pc_native_room_order): pass A finds the
     * nearest room surface per pixel (the native surfaces' depth, through
     * object_fbo); pass B paints the polygons on it (within the slack) with
     * the PS1's draw order deciding between them (the order key as depth,
     * smaller paints later); pass C writes the winning depth into the frame
     * (what post effects, lighting and the copy to the surfaces read). Real
     * occlusion stays per pixel; only near-coplanar surfaces (a document on
     * a table, a notice on a wall) follow the ordering table. */
    if (!layered && pc_native_room_order && target->object_fbo && target->surface_depth)
        return draw_room_ordered(list, target);
    const render_camera* cam = begin_draw(list, target, layered ? target->object_fbo : target->fbo);
    uv_trace_record(list, target->t);
    if (!layered) {
        static const float far_depth = 1.0f;
        gl_ClearBufferfv(GL_DEPTH, 0, &far_depth);
        room_keyed = 0; /* drawn by depth alone: no order keys */
    }
    if (list->rules.objects) {
        gl_ActiveTexture(GL_TEXTURE2);
        gl_BindTexture(GL_TEXTURE_2D, target->surface_before);
        gl_ActiveTexture(GL_TEXTURE0);
    }
    /* PS1-ordered objects near the room's surfaces: its order keys. */
    int keyed = list->rules.objects && target->surface_before && room_keyed && target->room_key && target->room_only
        && pc_native_actor_window > 0;
    if (keyed) {
        gl_ActiveTexture(GL_TEXTURE3);
        gl_BindTexture(GL_TEXTURE_2D, target->room_key);
        gl_ActiveTexture(GL_TEXTURE4);
        gl_BindTexture(GL_TEXTURE_2D, target->room_only);
        gl_ActiveTexture(GL_TEXTURE0);
        gl_Uniform1f(u_actor_window, pc_native_actor_window);
    }
    int interpolated = 0;
    if (layered && layer_slack(list))
        gl_Uniform1i(u_layer_slack, 2); /* pass 1 writes the surfaces' depth */
    draw_instances(list, target, cam, 0, &interpolated);
    if (layered) {
        gl_Uniform1i(u_layer_slack, layer_slack(list));
        /* Pass 2: the visible fragments' depth into the frame's depth. */
        if (target->surface_sync) { /* MSAA: pass 1's depth into the surfaces pass 2 reads */
            gl_Disable(GL_SCISSOR_TEST);
            target->surface_sync();
            gl_Enable(GL_SCISSOR_TEST);
        }
        gl_BindFramebuffer(GL_FRAMEBUFFER, target->fbo);
        gl_ColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        gl_DepthFunc(GL_ALWAYS);
        gl_ActiveTexture(GL_TEXTURE1);
        gl_BindTexture(GL_TEXTURE_2D, target->surface_depth);
        gl_ActiveTexture(GL_TEXTURE0);
        gl_Uniform1i(u_depth_pass, 1);
        draw_instances(list, target, cam, 1, &interpolated);
        gl_Uniform1i(u_depth_pass, 0);
        gl_ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        gl_DepthFunc(GL_LESS);
        gl_ActiveTexture(GL_TEXTURE1);
        gl_BindTexture(GL_TEXTURE_2D, 0);
        gl_ActiveTexture(GL_TEXTURE2);
        gl_BindTexture(GL_TEXTURE_2D, 0);
        gl_ActiveTexture(GL_TEXTURE0);
    }
    if (keyed) {
        gl_ActiveTexture(GL_TEXTURE3);
        gl_BindTexture(GL_TEXTURE_2D, 0);
        gl_ActiveTexture(GL_TEXTURE4);
        gl_BindTexture(GL_TEXTURE_2D, 0);
        gl_ActiveTexture(GL_TEXTURE0);
    }
    end_draw();
    if (target->count_stats) {
        if (list->rules.objects)
            counting.object_lists++;
        else if (list->rules.layered)
            counting.layered_lists++;
        else
            counting.lists++;
    } else
        counting.interpolated_instances += interpolated;
    return list->count;
}

/* The PS1's semi-transparency equations (as gpu_hw.c's set_blend). */
static void set_blend(int mode)
{
    gl_Enable(GL_BLEND);
    gl_BlendEquation(mode == 2 ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD);
    switch (mode) {
    case 0: /* B/2 + F/2 */
        gl_BlendColor(0, 0, 0, 0.5f);
        gl_BlendFunc(GL_CONSTANT_ALPHA, GL_CONSTANT_ALPHA);
        break;
    case 3: /* B + F/4 */
        gl_BlendColor(0, 0, 0, 0.25f);
        gl_BlendFunc(GL_CONSTANT_ALPHA, GL_ONE);
        break;
    default: /* B + F, B - F */
        gl_BlendFunc(GL_ONE, GL_ONE);
        break;
    }
}
/* Entries [first, first + count) of the list's translucent sequence
 * (render_gl.h). */
int render_draw_translucent(uint32_t id, int first, int count, const render_target* target)
{
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        return vk_draw_translucent(id, first, count, target);
#endif
    draw_list* list = find_list(id);
    if (!list || !program || !target->surface_depth)
        return -1;
    if (first < 0)
        first = 0;
    if (first + count > list->translucent_used)
        count = list->translucent_used - first;
    if (count <= 0)
        return 0;
    static uint32_t* indices;
    static int capacity;
    if (count * 4 > capacity) {
        int grown_capacity = count * 4 > 1024 ? count * 4 : 1024;
        uint32_t* grown = realloc(indices, (size_t)grown_capacity * sizeof *indices);
        if (!grown)
            return -1;
        indices = grown;
        capacity = grown_capacity;
    }
    const uint32_t* entries = list->translucent + first;
    const uint8_t* flags = list->translucent_flags + first;
    for (int k = 0; k < count; k++)
        for (int c = 0; c < 4; c++)
            indices[k * 4 + c] = (entries[k] & 0xffff) * 4 + (unsigned)c;
    const render_camera* cam = begin_draw(list, target, target->fbo);
    gl_BindBuffer(GL_ELEMENT_ARRAY_BUFFER, element_buffer);
    gl_BufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)count * 4 * sizeof *indices), indices, GL_STREAM_DRAW);
    gl_DepthFunc(GL_ALWAYS); /* PS1 order; hidden only behind the surfaces before */
    gl_ActiveTexture(GL_TEXTURE1);
    gl_BindTexture(GL_TEXTURE_2D, target->surface_depth);
    gl_ActiveTexture(GL_TEXTURE0);
    int effects = list->rules.effects;
    gl_Uniform1i(u_translucent, effects ? 2 : 1);
    gl_Uniform1i(u_surface_test, list->rules.objects ? 1 : effects == RENDER_EFFECTS_OVERLAY ? 0 : effects ? 3 : 2);
    if (effects)
        gl_Uniform1f(u_surface, 0.0f); /* unlit: effects light nothing up themselves */
    int interpolated = 0, drawn = 0, current = -1;
    mesh_slot* mesh = NULL;
    for (int k = 0; k < count;) {
        /* A run: one instance, the same flags and blend mode (one GL blend
         * state; the packet path batches the same way). */
        int instance = (int)(entries[k] >> 16);
        if (instance >= list->count) {
            ++k;
            continue;
        }
        const list_instance* in = &list->instances[instance];
        if (instance != current) {
            mesh = use_instance(list, in, target, cam, 0, &interpolated);
            current = instance;
            gl_BindBuffer(GL_ELEMENT_ARRAY_BUFFER, element_buffer);
        }
        int mode = -1, run = k;
        for (; run < count && (int)(entries[run] >> 16) == instance && flags[run] == flags[k]; run++) {
            int polygon = (int)(entries[run] & 0xffff);
            if (!mesh || polygon >= mesh->polygons)
                break;
            int m = (int)(effective_tpage(in, &mesh->cpu[polygon]) >> 5) & 3;
            if (mode >= 0 && m != mode)
                break;
            mode = m;
        }
        if (run == k) { /* a stale entry */
            ++k;
            continue;
        }
        gl_Uniform2i(u_forced, (flags[k] & RENDER_TRANSLUCENT_DECIDED) != 0, (flags[k] & RENDER_TRANSLUCENT_HALVE) != 0);
        void* offset = (void*)(uintptr_t)((size_t)k * 4 * sizeof *indices);
        /* Opaque texels (no STP bit) as opaque surfaces... */
        gl_Uniform1i(u_semi_pass, 1);
        gl_DepthMask(GL_TRUE);
        gl_DrawElements(GL_LINES_ADJACENCY, (run - k) * 4, GL_UNSIGNED_INT, offset);
        /* ...then the semi-transparent ones blended, keeping the depth and
         * the surface behind them. */
        gl_Uniform1i(u_semi_pass, 2);
        set_blend(mode);
        gl_DepthMask(GL_FALSE);
        gl_ColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        gl_ColorMaski(2, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        gl_ColorMaski(3, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        gl_DrawElements(GL_LINES_ADJACENCY, (run - k) * 4, GL_UNSIGNED_INT, offset);
        gl_Disable(GL_BLEND);
        gl_ColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        gl_ColorMaski(2, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        gl_ColorMaski(3, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        drawn += run - k;
        k = run;
    }
    gl_DepthMask(GL_TRUE);
    gl_BindVertexArray(0);
    gl_BindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    gl_Uniform1i(u_translucent, 0);
    gl_Uniform1i(u_semi_pass, 0);
    gl_Uniform1i(u_surface_test, 0);
    gl_ActiveTexture(GL_TEXTURE1);
    gl_BindTexture(GL_TEXTURE_2D, 0);
    gl_ActiveTexture(GL_TEXTURE0);
    end_draw();
    if (target->count_stats) {
        if (effects == RENDER_EFFECTS_SHADOWS) {
            counting.shadow_markers++;
            counting.shadow_polygons += drawn;
        } else if (effects) {
            counting.effect_markers++;
            counting.effect_polygons += drawn;
        } else {
            counting.translucent_markers++;
            counting.translucent_polygons += drawn;
        }
    }
    return drawn;
}
#ifdef ROOD_VULKAN
#include "vk_render.inc"
#endif
