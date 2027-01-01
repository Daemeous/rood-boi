/* Native drop shadows and effect particles (phase 2 step 4; design notes in
 * pc/docs/Native_Rendering.md, "Drop shadows and effects").
 *
 * Both still build their PS1 packets (the CPU's reference VRAM draws them);
 * what is added here is an effects list (render_rules.effects) per draw:
 * every polygon goes into the list's translucent sequence, and translucent
 * markers linked into the ordering table where the packets are draw them
 * in the PS1's order, in world space, hidden behind the native surfaces
 * before them. The first marker drawn covers the draw's packets, which the
 * hardware path then skips; if no marker can draw (no room list earlier in
 * that ordering table, the switch turned off) the packets draw as before.
 *
 * - Drop shadows (actor_shadow.c, vs_render_drawActorGroundShadow): three rings of untextured
 *   Gouraud triangles under each actor, subtractive (B-F). The ring is a
 *   fixed disc (vs_render_shadowDiscVertices: 18 vertices in the XZ plane, vs_render_shadowDiscFaces: 24
 *   faces); the game transforms it by camera x terrain slope x actor yaw x
 *   size. Native: one mesh per light value (the rings' colours: light,
 *   light / 2 and black), an instance whose world transform is camera^-1 x
 *   that matrix (and the actor's previous one, so frame interpolation moves
 *   it with the actor), and the triangles the game kept (its NCLIP and
 *   bucket tests) as decided entries, one marker per bucket.
 * - Particles (effect_particles.c, vs_effects_drawAnimatedSpriteParticles): per node a centre
 *   projected through the view (or a parent's) matrix and textured quads
 *   (POLY_FT4) placed around it in screen space, sized by the projection
 *   over the depth. Native: sprites (RENDER_POLY_SPRITE) at the centre's
 *   world position with the corners' screen offsets and the depth they were
 *   measured at, in a transient mesh per call; one marker per node at the
 *   node's bucket. Nodes the game puts on fixed layers (depth modes 5-8:
 *   the far end or in front of the whole table) are sprites of a list of
 *   their own that nothing of the room hides, at the layer's slot. */
#define _POSIX_C_SOURCE 200809L
#include "draw_items.h"
#include "gte_value_core.h"
#include "hw_registry.h"
#include "psx_types.h"
#include "render.h"
#include "render_state.h"
#include "photo_actor_pose.h"
#include "view.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int pc_hw_active;
extern void pc_hw_effect_packets(const void* start, const void* end, uint32_t list) __attribute__((weak));
extern int pc_native_camera(render_camera* out);
extern void pc_native_world_transform(const void* matrix, render_transform* out);
extern int pc_native_view_is_camera(const vs_gte_view* view);
extern void pc_native_world_point(const double view[3], float out[3]);

static int compare_desc(const void* a, const void* b)
{
    uint32_t x = *(const uint32_t*)a, y = *(const uint32_t*)b;
    return x < y ? 1 : x > y ? -1 : 0;
}

/* ---- drop shadows ---- */

/* The disc (vs_render_shadowDiscVertices) and its faces (vs_render_shadowDiscFaces), passed by actor_shadow.c
 * (battle data: absent from the plain build). */
static const unsigned *vs_render_shadowDiscVertices, *vs_render_shadowDiscFaces;
#define SHADOW_FACES 24
static render_mesh shadow_meshes[256]; /* by light */
static unsigned shadow_data_hash;

static unsigned shadow_hash(void)
{
    unsigned h = 2166136261u;
    for (int i = 0; i < 18; i++)
        h = (h ^ vs_render_shadowDiscVertices[i]) * 16777619u;
    for (int i = 0; i < SHADOW_FACES; i++)
        h = (h ^ vs_render_shadowDiscFaces[i]) * 16777619u;
    return h;
}
/* The disc with the rings' colours for `light` (vs_render_drawActorGroundShadow: the inner
 * ring light at the centre and light / 2 at its edge, the middle ring
 * light / 2 to black, the outer ring black at its first vertex and light / 2
 * at the others). Untextured, subtractive. */
static render_mesh shadow_mesh(int light)
{
    unsigned hash = shadow_hash();
    if (hash != shadow_data_hash) {
        for (int i = 0; i < 256; i++)
            if (shadow_meshes[i]) {
                render_mesh_destroy(shadow_meshes[i]);
                shadow_meshes[i] = 0;
            }
        shadow_data_hash = hash;
    }
    if (shadow_meshes[light] && render_mesh_polygons(shadow_meshes[light]) == SHADOW_FACES)
        return shadow_meshes[light];
    render_polygon polygons[SHADOW_FACES];
    memset(polygons, 0, sizeof polygons);
    for (int i = 0; i < SHADOW_FACES; i++) {
        render_polygon* p = &polygons[i];
        int first = i < 8 ? light : i < 16 ? light >> 1 : 0;
        int others = i < 8 ? light >> 1 : i < 16 ? 0 : light >> 1;
        for (int k = 0; k < 3; k++) {
            unsigned offset = (vs_render_shadowDiscFaces[i] >> (k * 8)) & 255;
            unsigned v = offset < 72 && !(offset & 3) ? offset >> 2 : 0;
            unsigned word = vs_render_shadowDiscVertices[v];
            p->position[k][0] = (float)(short)(word & 0xffff);
            p->position[k][1] = 0;
            p->position[k][2] = (float)(short)(word >> 16);
            int c = k ? others : first;
            p->rgb[k][0] = p->rgb[k][1] = p->rgb[k][2] = (uint8_t)c;
        }
        p->code = 0x32; /* POLY_G3, semi-transparent */
        p->tpage = 2 << 5; /* B-F (draw mode 0xE1000640) */
        p->flags = RENDER_POLY_DOUBLE_SIDED;
    }
    shadow_meshes[light] = render_mesh_create(polygons, SHADOW_FACES);
    return shadow_meshes[light];
}
/* Each actor's shadow transform from the frame before (interpolation). */
#define SHADOW_RECORDS 64
static struct {
    const void* actor;
    uint32_t serial;
    render_transform transform;
} shadow_records[SHADOW_RECORDS];

extern int pc_vertex_snap;
extern int pc_actor_drawn_fraction(const void* object, float out[3]) __attribute__((weak)); /* actor_prepare.c */
extern void pc_room_native_shadow_candidate(render_mesh mesh, const render_transform* transform, int actor,
    const photo_bone_pose pose[2]);
extern int pc_dev_actor_of(const void* object) __attribute__((weak));

unsigned* pc_shadow_native(const void* actor, const void* matrix, int light, const unsigned char* faces,
    const unsigned short* buckets, int count, unsigned* start, unsigned* ot, const unsigned* disc,
    const unsigned* disc_faces, const photo_bone_pose pose[2])
{
    unsigned* end = start;
    vs_render_shadowDiscVertices = disc;
    vs_render_shadowDiscFaces = disc_faces;
    uint32_t list = 0;
    if (pc_hw_active && light >= 0 && light < 256) {
        render_camera camera;
        render_mesh mesh = pc_native_camera(&camera) ? shadow_mesh(light) : 0;
        render_transform now;
        if (mesh) {
            /* Composed in the world, as the bodies are, past the game's by the actor's fraction of a unit (actor_prepare.c); the floor is
             * whole. */
            float fraction[3] = { 0 };
            if (pc_actor_drawn_fraction)
                pc_actor_drawn_fraction(actor, fraction);
            fraction[1] = 0;
            if (pc_vertex_snap || !photo_world_pose(pose, 1, 1, &camera, fraction, &now))
                pc_native_world_transform(matrix, &now);
            pc_room_native_shadow_candidate(mesh, &now, pc_dev_actor_of ? pc_dev_actor_of(actor) : -1, pose);
        }
        if (mesh && count > 0) {
            render_rules rules;
            memset(&rules, 0, sizeof rules);
            rules.far_bucket = 0x800;
            rules.lod_bucket = 0x7fffffff;
            rules.effects = RENDER_EFFECTS_SHADOWS;
            list = render_list_begin(RENDER_LIST_EFFECT_SHADOW, &camera, &rules);
        }
        if (list) {
            uint32_t serial = render_frame_serial();
            render_transform previous;
            int slot = -1, has_previous = 0;
            for (int i = 0; i < SHADOW_RECORDS && slot < 0; i++)
                if (shadow_records[i].actor == actor)
                    slot = i;
            if (slot >= 0 && shadow_records[slot].serial == serial - 1) {
                previous = shadow_records[slot].transform;
                has_previous = 1;
            }
            if (slot < 0 || shadow_records[slot].serial != serial) {
                if (slot < 0) {
                    slot = 0;
                    for (int i = 1; i < SHADOW_RECORDS; i++)
                        if ((uint32_t)(serial - shadow_records[i].serial)
                            > (uint32_t)(serial - shadow_records[slot].serial))
                            slot = i;
                }
                shadow_records[slot].actor = actor;
                shadow_records[slot].serial = serial;
                shadow_records[slot].transform = now;
            }
            render_instance instance;
            memset(&instance, 0, sizeof instance);
            instance.mesh = mesh;
            instance.palette = &now;
            instance.previous = has_previous ? &previous : NULL;
            instance.bones = 1;
            render_list_add(list, &instance);
            /* The PS1's order: far buckets first, within a bucket the later
             * triangle first (each is linked at the bucket's head). */
            uint32_t keys[SHADOW_FACES], entries[SHADOW_FACES];
            uint8_t flags[SHADOW_FACES];
            for (int i = 0; i < count; i++)
                keys[i] = (uint32_t)buckets[i] << 8 | faces[i];
            qsort(keys, (size_t)count, sizeof *keys, compare_desc);
            for (int i = 0; i < count; i++) {
                entries[i] = keys[i] & 0xff;
                flags[i] = RENDER_TRANSLUCENT_DECIDED;
            }
            int first = render_list_translucent(list, entries, flags, count);
            if (first < 0)
                list = 0;
            else
                for (int k = 0; k < count;) {
                    int bucket = (int)(keys[k] >> 8), run = k;
                    while (run < count && (int)(keys[run] >> 8) == bucket)
                        ++run;
                    end = render_list_link_translucent(list, first + k, run - k, ot + bucket, end);
                    k = run;
                }
        }
    }
    if (!list)
        return NULL;
    return end;
}
/* A drop shadow's triangles that are draw items (the list did not take them): markers [start, end), drawn as they are. */
void pc_shadow_items(const void* start, const void* end)
{
    const void *lo, *hi;
    if (!pc_hw_effect_packets)
        return;
    pc_hw_effect_packets(start, end, 0);
    if (pc_frame_marker_span(start, end, &lo, &hi))
        pc_hw_effect_packets(lo, hi, 0);
}

/* ---- moving platforms' shadows (room_shadows.inc, vs_field_drawMovingPlatformShadows) ---- */

/* The square under a room's moving platform (MPD section 12: lifts, floating
 * blocks): POLY_F4, semi-transparent, flat grey, after a draw mode packet of
 * B-F, so it darkens what is under it by its colour. Its size and colour
 * follow `shade` (255 minus half the platform's height above the floor), so
 * one mesh per shade, in the XZ plane about the square's centre. */
static render_mesh platform_meshes[256];
static render_mesh platform_mesh(int shade)
{
    if (platform_meshes[shade] && render_mesh_polygons(platform_meshes[shade]) == 1)
        return platform_meshes[shade];
    render_polygon p;
    memset(&p, 0, sizeof p);
    float r = (float)(32 + shade / 8); /* the game's half size */
    static const signed char corners[4][2] = { { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 } }; /* its vertex order */
    for (int k = 0; k < 4; k++) {
        p.position[k][0] = corners[k][0] * r;
        p.position[k][2] = corners[k][1] * r;
        p.rgb[k][0] = p.rgb[k][1] = p.rgb[k][2] = (uint8_t)(shade / 2 + 16);
    }
    p.code = 0x2a; /* POLY_F4, semi-transparent */
    p.tpage = 2 << 5; /* B-F (draw mode 0xE1000240) */
    p.flags = RENDER_POLY_QUAD | RENDER_POLY_DOUBLE_SIDED; /* (the game culls nothing) */
    platform_meshes[shade] = render_mesh_create(&p, 1);
    return platform_meshes[shade];
}
/* By section 12 index: each square as last drawn (frame interpolation takes
 * the frame before; tests read where it is: platform_shadow_smoke.py). */
#define PLATFORM_RECORDS 16
struct pc_platform_shadow_record {
    uint32_t serial;
    int32_t shade;
    float centre[3];
} pc_platform_shadow_records[PLATFORM_RECORDS];
static uint32_t platform_list, platform_serial;

/* A list this file began in the frame `serial` is still the frame's: the same finished-frame count (renderer history, not saved) and an id
 * this game frame handed out (render_state.h: the game frame's number is saved, so a rewind or a restored state is another frame, and a
 * new list is begun). */
static int frame_list_current(uint32_t list, uint32_t serial)
{
    return list && serial == render_frame_serial() && pc_render_list_id_this_frame(list);
}

/* One platform's square, `index` its section 12 entry, centred at `centre`
 * (world), linked at `ot_entry` (its bucket) as the game links its packets:
 * a translucent marker written at `packet`; returns the word after it (the
 * packet itself when it stays a packet). */
unsigned* pc_platform_shadow_native(int index, const int centre[3], int shade, unsigned* ot_entry, unsigned* packet)
{
    if (!pc_hw_active || shade < 0 || shade > 255)
        return packet;
    uint32_t serial = render_frame_serial();
    if (!frame_list_current(platform_list, platform_serial)) {
        /* The first square of this frame: an effects list for them all. */
        platform_serial = serial;
        platform_list = 0;
        render_camera camera;
        if (!pc_native_camera(&camera))
            return packet;
        render_rules rules;
        memset(&rules, 0, sizeof rules);
        rules.far_bucket = 0x800;
        rules.lod_bucket = 0x7fffffff;
        rules.effects = RENDER_EFFECTS_SHADOWS;
        platform_list = render_list_begin(RENDER_LIST_EFFECT_PLATFORM, &camera, &rules);
        if (!platform_list)
            return packet;
    }
    render_mesh mesh = platform_mesh(shade);
    if (!mesh)
        return packet;
    render_transform now, previous;
    memset(&now, 0, sizeof now);
    for (int a = 0; a < 3; a++) {
        now.rotation[a][a] = 1;
        now.translation[a] = (float)centre[a];
    }
    previous = now;
    int has_previous = 0;
    if (index >= 0 && index < PLATFORM_RECORDS) {
        if (pc_platform_shadow_records[index].serial == serial - 1) {
            memcpy(previous.translation, pc_platform_shadow_records[index].centre, sizeof previous.translation);
            has_previous = 1;
        }
        pc_platform_shadow_records[index].serial = serial;
        pc_platform_shadow_records[index].shade = shade;
        memcpy(pc_platform_shadow_records[index].centre, now.translation, sizeof now.translation);
    }
    render_instance instance;
    memset(&instance, 0, sizeof instance);
    instance.mesh = mesh;
    instance.palette = &now;
    instance.previous = has_previous ? &previous : NULL;
    instance.bones = 1;
    int count = render_list_translucent_count(platform_list);
    if (count < 0)
        return packet;
    render_list_add(platform_list, &instance);
    /* The instance's index in the list is the number of squares so far
     * (one instance and one entry each). */
    uint32_t entry = (uint32_t)count << 16;
    uint8_t flag = RENDER_TRANSLUCENT_DECIDED; /* the game kept it (its depth range test) */
    int first = render_list_translucent(platform_list, &entry, &flag, 1);
    if (first < 0)
        return packet;
    return render_list_link_translucent(platform_list, first, 1, ot_entry, packet);
}
/* The walk is done: the squares' packets [start, end) are left to the list
 * once its first marker draws. */
void pc_platform_shadows_end(const void* start, const void* end)
{
    if (pc_hw_effect_packets) {
        const void *lo, *hi;
        uint32_t list = frame_list_current(platform_list, platform_serial) ? platform_list : 0;
        pc_hw_effect_packets(start, end, list);
        if (pc_frame_marker_span(start, end, &lo, &hi)) /* (the squares are draw items: their keys) */
            pc_hw_effect_packets(lo, hi, list);
    }
}

/* ---- particles ---- */

#define MAX_SPRITES 4096
#define MAX_NODES 1024
static render_polygon sprites[MAX_SPRITES];
static render_polygon previous_sprites[MAX_SPRITES];
static int sprite_count;
/* Nodes in chunks of RENDER_MAX_BONES: one transient mesh and instance per
 * chunk, a palette entry per node holding its centre (frame interpolation
 * moves each sprite from where its node was the frame before). */
#define CHUNK RENDER_MAX_BONES
static struct {
    int first, count, bucket, layered;
    int sprite_changed;
    float world[3], previous[3];
} nodes[MAX_NODES];
static int node_count;
/* Where each node was in the last frame drawn: node address -> centre and
 * age (a node reused for a new particle starts younger). Open addressing. */
#define NODE_TABLE 2048
typedef struct {
    const void* node;
    int age;
    int layer;
    float world[3];
    int rgb;
    unsigned light[5], centre_xy;
    int depth;
} node_place;
enum { PARTICLE_WORLD_LAYER = 0x800 };
static node_place places[2][NODE_TABLE];
static int places_now; /* the table being filled this frame */
static uint32_t places_serial = ~0u;
static unsigned node_hash(const void* node) { return (unsigned)(((uintptr_t)node >> 2) * 2654435761u) % NODE_TABLE; }
static const node_place* place_before(const void* node)
{
    const node_place* table = places[!places_now];
    for (unsigned h = node_hash(node), n = 0; n < NODE_TABLE; n++, h = (h + 1) % NODE_TABLE) {
        if (!table[h].node)
            return NULL;
        if (table[h].node == node)
            return &table[h];
    }
    return NULL;
}
static node_place* place_now(const void* node, int age, int layer, const float world[3], int rgb)
{
    node_place* table = places[places_now];
    for (unsigned h = node_hash(node), n = 0; n < NODE_TABLE; n++, h = (h + 1) % NODE_TABLE)
        if (!table[h].node || table[h].node == node) {
            table[h].node = node;
            table[h].age = age;
            table[h].layer = layer;
            table[h].rgb = rgb;
            memcpy(table[h].world, world, sizeof table[h].world);
            return &table[h];
        }
    return NULL;
}
/* studio.cpp (studio.h): the model studio shows no effect particles. */
extern int pc_studio_hide_bodies __attribute__((weak));
static int studio_hides_effects(void) { return &pc_studio_hide_bodies && (pc_studio_hide_bodies & 0x10000); }
extern int vs_battle_ft4Item(unsigned* ot, int raw, int semi, int tpage, int clut, int rgb, const int* xy, const int* uv);
extern void vs_battle_itemBracket(int item);
extern unsigned* vs_battle_itemCursor(void);
static int collecting;
static uint32_t camera_serial = ~0u;
static int camera_ok;

/* The markers in [start, end) and the keys of their items covered by `list` (0: drawn as they are). */
static void effect_items(const void* start, const void* end, uint32_t list)
{
    const void *lo, *hi;
    if (!pc_hw_effect_packets)
        return;
    pc_hw_effect_packets(start, end, list);
    if (pc_frame_marker_span(start, end, &lo, &hi))
        pc_hw_effect_packets(lo, hi, list);
}

/* vs_effects_drawAnimatedSpriteParticles starts its walk. */
void pc_particles_native_begin(void)
{
    sprite_count = node_count = 0;
    collecting = pc_hw_active;
    /* A new frame: this frame's places replace the last frame's (the walk
     * runs once per frame; a frame without it forgets them). */
    uint32_t serial = render_frame_serial();
    if (places_serial != serial) {
        int fresh = places_serial + 1 == serial;
        places_now = !places_now;
        if (!fresh)
            memset(places[!places_now], 0, sizeof places[0]);
        memset(places[places_now], 0, sizeof places[0]);
        places_serial = serial;
    }
}
static int particle_camera(void)
{
    /* Read at every use: it also sets the camera inverse pc_native_world_point reads, which the actors' shadows set for the
     * view they are posed on (the right stick's free view, camera_stick.c). */
    render_camera camera;
    camera_ok = pc_native_camera(&camera);
    camera_serial = render_frame_serial();
    return camera_ok;
}

static void particle_world(const int view[3], float world[3])
{
    const double centre[3] = { view[0] + 0.5, view[1] + 0.5, view[2] + 0.5 };
    pc_native_world_point(centre, world);
}

/* A node the native list did not take (pc_particles_native_takes: the frame's list is full, or no hardware renderer): its draw items in
 * [start, end), registered as an effect's. */
void pc_particles_native_items(unsigned* start, unsigned* end)
{
    if (end > start)
        effect_items(start, end, 0);
}

/* Tiles of one node the native list takes: no draw items are made for them (see pc_particles_native_node). */
#define MAX_NODE_TILES 32
typedef struct {
    int xy[4], uv[4], page_clut, rgb;
} deferred_tile;
static deferred_tile deferred[MAX_SPRITES]; /* (the tiles as the items would have been, for a list that cannot be built) */

unsigned long long pc_particle_nodes_native, pc_particle_nodes_layered, pc_particle_nodes_items; /* (RPC prims: nodes since it last read them) */
/* Whether the node's `tiles` tiles at ordering-table index `bucket` go to the native list (pc_particles_native_node), so that
 * the caller makes no draw items for them. `layered`: one of the fixed layers (the table's far end, 0x7FE, or in front of it, -15, -13
 * and -11: the slots before the table's first, battle_exec.zig), drawn from a list of their own that nothing of the room hides. */
int pc_particles_native_takes(int tiles, int bucket, int layered, int sz)
{
    if (studio_hides_effects())
        return 1; /* taken, and drawn by nothing */
    int native = collecting && bucket >= (layered ? -18 : 0) && bucket < 0x800 && sz > 0 && tiles > 0 && tiles <= MAX_NODE_TILES
              && node_count < MAX_NODES && sprite_count + tiles <= MAX_SPRITES && particle_camera();
    if (collecting && !native)
        ++pc_particle_nodes_items;
    return native;
}
/* One node's tiles (textured quads: `page_clut` the high half page word, the low half CLUT, the colour `rgb` 0xBBGGRR; `xy`,
 * `uv` four corners each, x/u low and y/v high) at view-space `view` (GTE units, depth `sz`), projected to screen position `xy_centre`
 * (packed); drawn at ordering-table index `bucket`, one of the fixed layers when `layered` (pc_particles_native_takes). */
void pc_particles_native_node(int tiles, const int* page_clut, const int* rgb, const int* xy, const int* uv, const int view[3],
    int sz, unsigned xy_centre, int bucket, int layered, const void* node, int age, unsigned source,
    const unsigned light[5], const short local_corners[][4][2])
{
    if (studio_hides_effects())
        return;
    unsigned centre_xy = xy_centre;
    float world[3];
    particle_world(view, world);
    short cx = (short)(centre_xy & 0xffff), cy = (short)(centre_xy >> 16);
    /* Where the node was the frame before: the same node, not younger (a
     * reused node is a new particle), not far away. */
    const node_place* before = node ? place_before(node) : NULL;
    float d = before ? fabsf(before->world[0] - world[0]) + fabsf(before->world[1] - world[1])
                           + fabsf(before->world[2] - world[2])
                     : 0;
    /* (a node on a fixed layer is followed on that layer: one that changes layers starts there) */
    int layer = layered ? bucket : PARTICLE_WORLD_LAYER;
    int moved = before && before->layer == layer && before->age <= age && d < 256.0f;
    /* 255 is the birth tick, followed by age zero on the same particle. */
    int continues = before && before->layer == layer && d < 256.0f
        && age != 255 && (before->age == 255 || before->age <= age);
    int old_rgb = continues ? before->rgb : rgb[0];
    float centre_delta[3];
    for (int k = 0; k < 3; k++)
        centre_delta[k] = (continues ? before->world[k] : world[k]) - (moved ? before->world[k] : world[k]);
    /* ROOD_PARTICLE_DEBUG=1: per 60 frames, nodes drawn, nodes found where
     * they were the frame before and their mean step (world units). */
    static int debug = -1, frames, total, found;
    static double steps;
    if (debug < 0)
        debug = getenv("ROOD_PARTICLE_DEBUG") != NULL;
    if (debug) {
        static uint32_t counted = ~0u;
        if (counted != render_frame_serial() && ++frames % 60 == 0) {
            fprintf(stderr, "[particles] %d nodes, %d followed from the frame before, mean step %.2f units\n", total,
                found, found ? steps / found : 0.0);
            total = found = 0;
            steps = 0;
        }
        counted = render_frame_serial();
        ++total;
        if (moved)
            ++found, steps += d;
    }
    memcpy(nodes[node_count].world, world, sizeof world);
    memcpy(nodes[node_count].previous, moved ? before->world : world, sizeof world);
    node_place* place = node ? place_now(node, age, layer, world, rgb[0]) : NULL;
    if (place) {
        memcpy(place->light, light, sizeof place->light);
        place->centre_xy = xy_centre;
        place->depth = sz;
    }
    ++pc_particle_nodes_native, pc_particle_nodes_layered += layered != 0;
    /* A tile 1,024 of the game's pixels wide or 512 tall or more is no part of the effect: the game's GPU never drew one (an effect
     * that grows a tile until it is gone relies on it: Blasphemous Howl's inner glow, then its ring). */
    int drawn[MAX_NODE_TILES], kept = 0;
    for (int t = 0; t < tiles; t++) {
        int x0 = (short)xy[t * 4], x1 = x0, y0 = (short)(xy[t * 4] >> 16), y1 = y0;
        for (int k = 1; k < 4; k++) {
            int x = (short)xy[t * 4 + k], y = (short)(xy[t * 4 + k] >> 16);
            x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, y0 = y < y0 ? y : y0, y1 = y > y1 ? y : y1;
        }
        kept += drawn[t] = x1 - x0 < 1024 && y1 - y0 < 512;
    }
    if (!kept)
        return;
    nodes[node_count].first = sprite_count;
    nodes[node_count].count = kept;
    nodes[node_count].sprite_changed = old_rgb != rgb[0] || centre_delta[0] || centre_delta[1] || centre_delta[2];
    nodes[node_count].layered = layered != 0;
    nodes[node_count++].bucket = bucket;
    for (int t = 0; t < tiles; t++) {
        if (!drawn[t])
            continue;
        render_polygon* p = &sprites[sprite_count];
        deferred_tile* d = &deferred[sprite_count++];
        memcpy(d->xy, xy + t * 4, sizeof d->xy);
        memcpy(d->uv, uv + t * 4, sizeof d->uv);
        d->page_clut = page_clut[t], d->rgb = rgb[t];
        memset(p, 0, sizeof *p);
        for (int k = 0; k < 4; k++) {
            p->offset[k][0] = (int16_t)((short)xy[t * 4 + k] - cx);
            p->offset[k][1] = (int16_t)((short)(xy[t * 4 + k] >> 16) - cy);
            p->uv[k][0] = (unsigned char)uv[t * 4 + k];
            p->uv[k][1] = (unsigned char)(uv[t * 4 + k] >> 8);
            p->rgb[k][0] = (unsigned char)rgb[t];
            p->rgb[k][1] = (unsigned char)(rgb[t] >> 8);
            p->rgb[k][2] = (unsigned char)(rgb[t] >> 16);
        }
        p->offset_depth = (uint16_t)(sz > 65535 ? 65535 : sz);
        p->code = (uint8_t)(0x2c | (page_clut[t] & 0x8000 ? 2 : 0));
        p->clut = (unsigned short)page_clut[t];
        p->tpage = (unsigned short)(page_clut[t] >> 16);
        p->flags = RENDER_POLY_QUAD | RENDER_POLY_SPRITE | RENDER_POLY_DOUBLE_SIDED;
        p->source = source; /* its particle system (glows.c) */
        render_polygon* previous = &previous_sprites[p - sprites];
        *previous = *p;
        memcpy(previous->position[0], centre_delta, sizeof centre_delta);
        if (continues) {
            /* Put the tick's tile through the previous pose too. Its texels
             * and topology come exclusively from the selected game frame. */
            int x = (short)before->centre_xy, y = (short)(before->centre_xy >> 16);
            const unsigned background[3] = { (unsigned)x, (unsigned)y, 0 };
            previous->offset_depth = (uint16_t)(before->depth > 65535 ? 65535 : before->depth);
            for (int k = 0; k < 4; k++) {
                const short local[3] = { local_corners[t][k][0], local_corners[t][k][1], 0 };
                short projected[3];
                vs_gte_light_transform(before->light, background, local, projected);
                previous->offset[k][0] = (short)(projected[0] - x);
                previous->offset[k][1] = (short)(projected[1] - y);
            }
            nodes[node_count - 1].sprite_changed |= previous->offset_depth != p->offset_depth
                || memcmp(previous->offset, p->offset, sizeof p->offset) != 0;
        }
        for (int k = 0; k < 4; k++)
            for (int channel = 0; channel < 3; channel++)
                previous->rgb[k][channel] = (unsigned char)(old_rgb >> (channel * 8));
    }
}
/* The walk is done: the sprites become transient meshes in two effects lists, the world's nodes in one (hidden behind the room's
 * surfaces before them) and the fixed layers' in the other (nothing of the room hides them: the game drew them at the table's far end
 * or in front of all of it), a marker per node at its bucket, linked in the walk's order. `packet` is the free packet space; returns it
 * past the markers. */
static render_polygon chunk_sprites[CHUNK * MAX_NODE_TILES], chunk_previous[CHUNK * MAX_NODE_TILES];
unsigned* pc_particles_native_end(unsigned* packet, unsigned* ot)
{
    static uint16_t node_chunk[MAX_NODES], node_base[MAX_NODES];
    uint32_t lists[2] = { 0, 0 };
    if (collecting && node_count) {
        render_camera camera;
        int have_camera = pc_native_camera(&camera);
        for (int layered = 0; have_camera && layered < 2; layered++) {
            render_rules rules;
            memset(&rules, 0, sizeof rules);
            rules.far_bucket = 0x800;
            rules.lod_bucket = 0x7fffffff;
            rules.effects = layered ? RENDER_EFFECTS_OVERLAY : RENDER_EFFECTS_SPRITES;
            uint32_t list = 0;
            /* One instance per chunk of the list's nodes: its own transient mesh (the chunk's sprites) and a palette entry per node at its
             * centre, with where it was the frame before. */
            int chunk = 0, n = 0, failed = 0;
            while (!failed) {
                int members[CHUNK], m = 0, polygons = 0, sprite_changed = 0;
                for (; n < node_count && m < CHUNK; n++)
                    if (nodes[n].layered == layered) {
                        node_chunk[n] = (uint16_t)chunk, node_base[n] = (uint16_t)polygons;
                        memcpy(chunk_sprites + polygons, sprites + nodes[n].first, (size_t)nodes[n].count * sizeof sprites[0]);
                        memcpy(chunk_previous + polygons, previous_sprites + nodes[n].first, (size_t)nodes[n].count * sizeof sprites[0]);
                        for (int t = 0; t < nodes[n].count; t++) /* (at the node's palette entry: its centre) */
                            for (int k = 0; k < 4; k++)
                                chunk_sprites[polygons + t].bone[k] = chunk_previous[polygons + t].bone[k] = (uint8_t)m;
                        polygons += nodes[n].count;
                        sprite_changed |= nodes[n].sprite_changed;
                        members[m++] = n;
                    }
                if (!m)
                    break;
                if (!list && !(list = render_list_begin(RENDER_LIST_EFFECT_SPRITES, &camera, &rules)))
                    break;
                render_mesh mesh = render_mesh_transient(chunk_sprites, polygons);
                if (!mesh) {
                    failed = 1;
                    break;
                }
                render_transform now[CHUNK], was[CHUNK];
                memset(now, 0, sizeof now);
                for (int k = 0; k < m; k++) {
                    render_transform* x = &now[k];
                    x->rotation[0][0] = x->rotation[1][1] = x->rotation[2][2] = 1;
                    memcpy(x->translation, nodes[members[k]].world, sizeof x->translation);
                    was[k] = *x;
                    memcpy(was[k].translation, nodes[members[k]].previous, sizeof x->translation);
                }
                render_instance instance;
                memset(&instance, 0, sizeof instance);
                instance.mesh = mesh;
                instance.palette = now;
                instance.previous = was;
                if (sprite_changed)
                    instance.previous_mesh = render_mesh_transient(chunk_previous, polygons);
                instance.bones = m;
                render_list_add(list, &instance);
                chunk++;
            }
            lists[layered] = failed ? 0 : list;
        }
        int drawn = 1;
        for (int n = 0; n < node_count; n++)
            drawn &= lists[nodes[n].layered] != 0;
        static uint32_t entries[MAX_SPRITES];
        for (int n = 0; drawn && n < node_count; n++) {
            /* The node's quads are linked at its bucket's head one by one: the last is drawn first (instance: the node's chunk, polygon:
             * within the chunk's mesh). */
            uint32_t list = lists[nodes[n].layered];
            for (int t = 0; t < nodes[n].count; t++)
                entries[t] = (uint32_t)node_chunk[n] << 16 | (uint32_t)(node_base[n] + nodes[n].count - 1 - t);
            int first = render_list_translucent(list, entries, NULL, nodes[n].count);
            if (first < 0)
                break;
            packet = render_list_link_translucent(list, first, nodes[n].count, ot + nodes[n].bucket, packet);
        }
        if (!drawn) {
            /* No list (no camera, no mesh): the nodes' tiles are drawn as the items they would have been, in the walk's order. */
            for (int n = 0; n < node_count; n++)
                for (int t = 0; t < nodes[n].count; t++) {
                    const deferred_tile* d = &deferred[nodes[n].first + t];
                    int item = vs_battle_ft4Item(ot + nodes[n].bucket, 0, d->page_clut & 0x8000 ? 1 : 0, d->page_clut >> 16,
                        d->page_clut & 0xFFFF, d->rgb, d->xy, d->uv);
                    vs_battle_itemBracket(item);
                }
            packet = vs_battle_itemCursor();
        }
    }
    collecting = 0;
    return packet;
}

/* ---- patches: rings, grids, trails and surfaces as world-space polygons (T24, pc/docs/plans/2026-12-05-t24-effects.md) ---- */

/* The effect plugins' shared renderers (pc/src/game/EFFECT/*.h) compute control points in the world (or an actor's space) and hand them over with the view
 * that projected them (vs_effect_patch). Each patch becomes the quads between neighbouring points, as polygons of an effects list: every corner is a bone of
 * the instance that sits at the point, so the pose between two game frames is a blend of the points' places (the list's frame interpolation: the same
 * patch of the frame before, found by its owner), and the camera that draws the list is the one the picture is drawn with (a free camera too). The slot
 * of each cell in the ordering table stays the game's (draw_items.c prim_native.inc: its depths, its order); the cell is drawn when the walk reaches it
 * (a translucent entry a cell). A patch of more than 64 points is cut into bands of rows, an instance each, which share their edge row. */
#define PATCH_KEYS 256
#define PATCH_POINTS 144 /* the most points of a patch (9 x 16) */
/* A ring patch's state of one game frame (pc_ring, in the world): `a` takes a direction of the space the ring is in to a world direction, `t` is the centre. */
typedef struct {
    double a[3][3];
    float t[3], radius[5], height[5], twist[5], angle[16];
} patch_ring;
static struct {
    const void* owner;
    int ordinal, rows, cols, has_was, ring, grid;
    uint32_t serial;
    float now[PATCH_POINTS][3], was[PATCH_POINTS][3];
    patch_ring ring_now, ring_was; /* a ring: its state, in place of the points */
    render_wave_state grid_now; /* a wave grid: its state, beside the points */
} patch_keys[PATCH_KEYS];
static uint32_t patch_list, patch_list_serial = ~0u, patch_camera_serial = ~0u;
static int patch_camera_ok;
static render_camera patch_cam; /* the frame's camera (patch_frame) */
int pc_effect_hidden_by_surfaces; /* settings key effect_hidden_by_surfaces: 1 hides the patches behind nearer surfaces of the room (the game's own never were) */
unsigned long long pc_effect_patches_made, pc_effect_patches_blended, pc_effect_patches_attached, pc_effect_patches_ringed, pc_effect_patches_gridded; /* (RPC prims) */

/* The key of this frame's patch of `owner` (its `ordinal`th of the frame), its shape from the frame before when it has one. */
static int patch_key(const void* owner, uint32_t serial, int rows, int cols)
{
    int ordinal = 0, slot = -1;
    for (;; ordinal++) {
        slot = -1;
        for (int i = 0; i < PATCH_KEYS && slot < 0; i++)
            if (patch_keys[i].owner == owner && patch_keys[i].ordinal == ordinal)
                slot = i;
        if (slot < 0 || patch_keys[slot].serial != serial)
            break;
    }
    if (slot < 0) { /* a free key, else the one not used the longest */
        slot = 0;
        for (int i = 0; i < PATCH_KEYS; i++) {
            if (!patch_keys[i].owner) {
                slot = i;
                break;
            }
            if ((uint32_t)(serial - patch_keys[i].serial) > (uint32_t)(serial - patch_keys[slot].serial))
                slot = i;
        }
        memset(&patch_keys[slot], 0, sizeof patch_keys[slot]);
        patch_keys[slot].owner = owner, patch_keys[slot].ordinal = ordinal, patch_keys[slot].serial = serial - 2;
    }
    return slot;
}

/* The frame's camera and the list the world-space effects are made in (made at the first use of a frame); 0 when there is none. */
static int patch_frame(uint32_t* serial_out)
{
    uint32_t serial = render_frame_serial();
    render_camera camera;
    /* At every use: it also sets the camera inverse pc_native_world_point reads (particle_camera). */
    patch_camera_ok = pc_native_camera(&camera);
    patch_cam = camera;
    patch_camera_serial = serial;
    if (!patch_camera_ok)
        return 0;
    if (!frame_list_current(patch_list, patch_list_serial) && (patch_list_serial != serial || patch_list)) {
        patch_list_serial = serial;
        patch_list = 0;
        if (pc_native_camera(&camera)) {
            render_rules rules;
            memset(&rules, 0, sizeof rules);
            rules.far_bucket = 0x800;
            rules.lod_bucket = 0x7fffffff;
            rules.effects = pc_effect_hidden_by_surfaces ? RENDER_EFFECTS_SPRITES : RENDER_EFFECTS_OVERLAY;
            patch_list = render_list_begin(RENDER_LIST_EFFECT_PATCHES, &camera, &rules);
        }
    }
    *serial_out = serial;
    return patch_list != 0;
}

extern void pc_native_world_basis(double out[3][3]);
/* A ring's state in the world: the view's rotation and the camera's inverse make `a`, the view's translation the centre's place. */
static void patch_ring_state(const pc_ring* ring, const vs_gte_view* view, patch_ring* out)
{
    double basis[3][3];
    pc_native_world_basis(basis);
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) {
            double sum = 0;
            for (int k = 0; k < 3; k++)
                sum += basis[r][k] * view->rot[k][c] / 4096.0;
            out->a[r][c] = sum;
        }
    double in[3];
    for (int a = 0; a < 3; a++)
        in[a] = (view->rot[a][0] * (double)ring->centre[0] + view->rot[a][1] * (double)ring->centre[1] + view->rot[a][2] * (double)ring->centre[2]) / 4096.0 + view->t[a];
    pc_native_world_point(in, out->t);
    for (int r = 0; r < 5; r++)
        out->radius[r] = (float)ring->radius[r], out->height[r] = (float)ring->height[r], out->twist[r] = (float)ring->twist[r];
    for (int c = 0; c < 16; c++)
        out->angle[c] = (float)ring->angle[c];
}

/* A wave grid's state in the world (pc_grid): its transform takes the grid's space to the world (the view's rotation and the camera's inverse, and where
 * the view puts the grid's origin), its columns, rows, amplitudes and phases are the game's. */
static void patch_grid_state(const pc_grid* grid, const vs_gte_view* view, render_wave_state* out)
{
    double basis[3][3], in[3];
    pc_native_world_basis(basis);
    memset(out, 0, sizeof *out);
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) {
            double sum = 0;
            for (int k = 0; k < 3; k++)
                sum += basis[r][k] * view->rot[k][c] / 4096.0;
            out->transform.rotation[r][c] = (float)sum;
        }
    for (int a = 0; a < 3; a++)
        in[a] = view->t[a];
    pc_native_world_point(in, out->transform.translation);
    for (int i = 0; i < 9; i++)
        out->x[i] = (float)grid->x[i], out->z[i] = (float)grid->z[i];
    out->y = (float)grid->y;
    for (int k = 0; k < 2; k++) {
        out->amplitude[k] = (float)grid->amplitude[k], out->phase[k] = (float)grid->phase[k];
        out->row_step[k] = (float)grid->row_step[k], out->column_step[k] = (float)grid->column_step[k];
    }
}

/* One point of a ring as a bone: the point is `rotation * (sx, sy, 0) + translation` for the signs (sx, sy) the mesh holds, so a bone's rotation is the
 * ring's turn to that column's angle and its column scales the radius and the height: the palette's blend (a slerp of the rotation, a lerp of the scales and
 * the centre) takes the point round its arc and grows the ring as the game's state does. A scale of the other sign than the mesh's is no scale (the ring
 * is at its centre or its plane there). */
static void patch_ring_bone(const patch_ring* q, int row, int col, float sx, float sy, render_transform* out)
{
    const float least = 1e-3f;
    double angle = ((double)q->angle[col] + (double)q->twist[row]) * (6.283185307179586 / 4096.0), c = cos(angle), s = sin(angle);
    float radius = q->radius[row] * sx, height = q->height[row] * sy;
    double det = q->a[0][0] * (q->a[1][1] * q->a[2][2] - q->a[1][2] * q->a[2][1]) - q->a[0][1] * (q->a[1][0] * q->a[2][2] - q->a[1][2] * q->a[2][0])
               + q->a[0][2] * (q->a[1][0] * q->a[2][1] - q->a[1][1] * q->a[2][0]);
    float side = det < 0 ? -1.0f : 1.0f; /* (the third column moves nothing: the mesh's z is 0; it keeps the matrix a rotation) */
    radius = radius < least ? least : radius, height = height < least ? least : height;
    memset(out, 0, sizeof *out);
    for (int a = 0; a < 3; a++) {
        out->rotation[a][0] = (float)(q->a[a][0] * c + q->a[a][2] * s) * radius;
        out->rotation[a][1] = (float)q->a[a][1] * height;
        out->rotation[a][2] = (float)(-q->a[a][0] * s + q->a[a][2] * c) * side;
        out->translation[a] = q->t[a];
    }
}

int pc_effect_patch_native(const pc_patch* p, const unsigned char* order, unsigned* list_out, int* first_out)
{
    if (!pc_hw_active || !p->vertices || !p->view || p->rows < 2 || p->cols < 2 || p->rows * p->cols > PATCH_POINTS || p->cols > RENDER_MAX_BONES / 2)
        return 0;
    if (studio_hides_effects()) { /* taken, and drawn by nothing */
        *list_out = 0, *first_out = 0;
        return 1;
    }
    uint32_t serial;
    if (!patch_frame(&serial))
        return 0;
    /* the points in the world: the GTE's transform into the view (rotation 4.12, translation whole), then the camera's inverse */
    const vs_gte_view* view = p->view;
    int rows = p->rows, cols = p->cols, ncols = cols - 1 + (p->wrap != 0), cells = (rows - 1) * ncols;
    int key = patch_key(p->owner, serial, rows, cols);
    pc_effect_patches_attached += !pc_native_view_is_camera(view);
    int ringed = p->ring && rows <= 5 && cols <= 16, gridded = p->grid && !ringed && rows == 9 && cols == 9;
    float world[PATCH_POINTS][3];
    patch_ring ring;
    render_wave wave;
    if (gridded)
        patch_grid_state(p->grid, view, &wave.now);
    if (ringed)
        patch_ring_state(p->ring, view, &ring);
    else
        for (int r = 0; r < rows; r++)
            for (int c = 0; c < cols; c++) {
                const short* v = p->vertices + (size_t)(r * p->stride + c) * 4;
                double in[3];
                for (int a = 0; a < 3; a++)
                    in[a] = (view->rot[a][0] * (double)v[0] + view->rot[a][1] * (double)v[1] + view->rot[a][2] * (double)v[2]) / 4096.0 + view->t[a];
                pc_native_world_point(in, world[r * cols + c]);
            }
    int has_was = patch_keys[key].serial + 1 == serial && patch_keys[key].rows == rows && patch_keys[key].cols == cols && patch_keys[key].ring == ringed
               && patch_keys[key].grid == gridded;
    if (gridded) { /* the frame before's state, and this frame's phases as its plus the game's step (the phases wrap at 16 bits) */
        if (has_was)
            wave.was = patch_keys[key].grid_now;
        patch_keys[key].grid_now = wave.now;
        if (has_was)
            for (int k = 0; k < 2; k++)
                wave.now.phase[k] = wave.was.phase[k] + (float)(int16_t)((int)wave.now.phase[k] - (int)wave.was.phase[k]);
        wave.cols = cols;
    }
    if (has_was) {
        if (ringed)
            patch_keys[key].ring_was = patch_keys[key].ring_now;
        else
            memcpy(patch_keys[key].was, patch_keys[key].now, (size_t)(rows * cols) * sizeof patch_keys[key].was[0]);
    }
    if (ringed)
        patch_keys[key].ring_now = ring;
    else
        memcpy(patch_keys[key].now, world, (size_t)(rows * cols) * sizeof world[0]);
    patch_keys[key].serial = serial, patch_keys[key].rows = rows, patch_keys[key].cols = cols, patch_keys[key].has_was = has_was, patch_keys[key].ring = ringed;
    patch_keys[key].grid = gridded;
    pc_effect_patches_ringed += ringed, pc_effect_patches_gridded += gridded;
    /* the polygons, band by band; an entry a cell, in the cell order */
    static const int normal[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 0 }, { 1, 1 } }, flipped[4][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } };
    static uint32_t cell_entry[PATCH_POINTS * 2], entries[PATCH_POINTS * 2];
    int band_rows = RENDER_MAX_BONES / cols - 1; /* the cell rows a band holds */
    for (int r0 = 0; r0 < rows - 1; r0 += band_rows) {
        int r1 = r0 + band_rows < rows - 1 ? r0 + band_rows : rows - 1; /* the band's point rows r0..r1 */
        render_polygon polygons[RENDER_MAX_BONES * 2];
        render_transform now[RENDER_MAX_BONES], was[RENDER_MAX_BONES];
        int instance = render_list_instances(patch_list), n = 0;
        if (instance < 0)
            return 0;
        memset(polygons, 0, (size_t)((r1 - r0) * ncols) * sizeof polygons[0]);
        memset(now, 0, sizeof now);
        for (int r = r0; r <= r1; r++)
            for (int c = 0; c < cols; c++) {
                int b = (r - r0) * cols + c;
                if (ringed) {
                    float sx = ring.radius[r] < 0 ? -1.0f : 1.0f, sy = ring.height[r] < 0 ? -1.0f : 1.0f;
                    patch_ring_bone(&ring, r, c, sx, sy, &now[b]);
                    patch_ring_bone(has_was ? &patch_keys[key].ring_was : &ring, r, c, sx, sy, &was[b]);
                    continue;
                }
                now[b].rotation[0][0] = now[b].rotation[1][1] = now[b].rotation[2][2] = 1;
                was[b] = now[b];
                memcpy(now[b].translation, world[r * cols + c], sizeof now[b].translation);
                memcpy(was[b].translation, has_was ? patch_keys[key].was[r * cols + c] : world[r * cols + c], sizeof was[b].translation);
            }
        for (int r = r0; r < r1; r++)
            for (int c = 0; c < ncols; c++, n++) {
                render_polygon* q = &polygons[n];
                for (int k = 0; k < 4; k++) {
                    int dr = (p->transposed ? flipped : normal)[k][0], dc = (p->transposed ? flipped : normal)[k][1];
                    int cc = c + dc == cols ? 0 : c + dc;
                    int u = dc ? p->ub[c] : p->ua[c], v = dr ? p->vb[r] : p->va[r];
                    int word = p->row_rgb[p->flat ? 0 : r + dr];
                    q->bone[k] = (uint8_t)((r + dr - r0) * cols + cc);
                    if (ringed) /* the point is the bone's own, by the signs of its radius and height */
                        q->position[k][0] = ring.radius[r + dr] < 0 ? -1.0f : 1.0f, q->position[k][1] = ring.height[r + dr] < 0 ? -1.0f : 1.0f;
                    q->uv[k][0] = (uint8_t)(p->transposed ? v : u), q->uv[k][1] = (uint8_t)(p->transposed ? u : v);
                    for (int a = 0; a < 3; a++) {
                        float shade = (float)((word >> (8 * a)) & 255) * pc_effect_brightness;
                        q->rgb[k][a] = (uint8_t)(shade < 0.0f ? 0.0f : shade > 255.0f ? 255.0f : shade);
                    }
                }
                q->code = (uint8_t)((p->plain ? (p->flat ? 0x28 : 0x38) : (p->flat ? 0x2c : 0x3c)) | 2); /* POLY_F4 / G4 / FT4 / GT4, semi-transparent */
                q->tpage = (unsigned short)p->tpage, q->clut = (unsigned short)p->clut;
                q->flags = RENDER_POLY_QUAD | RENDER_POLY_DOUBLE_SIDED;
                cell_entry[r * ncols + c] = (uint32_t)instance << 16 | (uint32_t)n;
            }
        render_mesh mesh = render_mesh_transient(polygons, n);
        if (!mesh)
            return 0;
        render_instance in;
        memset(&in, 0, sizeof in);
        in.mesh = mesh;
        in.palette = now;
        in.previous = has_was ? was : NULL;
        in.bones = (r1 - r0 + 1) * cols;
        wave.row0 = r0;
        in.wave = gridded && has_was ? &wave : NULL; /* a grid's points between two frames: its waves at the display's instant */
        render_list_add(patch_list, &in);
        pc_effect_patches_blended += has_was;
    }
    for (int k = 0; k < cells; k++)
        entries[k] = cell_entry[order[k]];
    int first = render_list_translucent(patch_list, entries, NULL, cells);
    if (first < 0)
        return 0;
    ++pc_effect_patches_made;
    *list_out = patch_list, *first_out = first;
    return 1;
}

/* ---- batches: ribbons and meshes of polygons the game staged, as world-space polygons ---- */

/* A point of a staged polygon (a short vector in the space `view` takes to the camera) in the world: the GTE's own arithmetic, in floats. */
int pc_effect_point_world(const void* view_in, const short* point, float out[3])
{
    const vs_gte_view* view = view_in;
    uint32_t serial;
    if (!pc_hw_active || !patch_frame(&serial))
        return 0;
    double in[3];
    for (int r = 0; r < 3; r++)
        in[r] = (view->rot[r][0] * (double)point[0] + view->rot[r][1] * (double)point[1] + view->rot[r][2] * (double)point[2]) / 4096.0 + view->t[r];
    pc_native_world_point(in, out);
    return 1;
}

/* Where the frame's camera draws a world point, as the native geometry stage does with vertex snapping (whole units of the view, whole pixels). */
static int patch_screen(const float world[3], double out[2], double* depth)
{
    double c[3], h = patch_cam.h, hx = h * pc_view_k(patch_cam.view_n);
    for (int a = 0; a < 3; a++) {
        c[a] = patch_cam.rotation[a][0] * (double)world[0] + patch_cam.rotation[a][1] * (double)world[1] + patch_cam.rotation[a][2] * (double)world[2]
             + patch_cam.translation[a];
        if (pc_vertex_snap)
            c[a] = floor(c[a]);
    }
    if (c[2] < 1.0 || h < 1.0)
        return 0;
    *depth = c[2];
    out[0] = patch_cam.ofx + hx * c[0] / c[2], out[1] = patch_cam.ofy + h * c[1] / c[2];
    if (pc_vertex_snap)
        out[0] = floor(out[0]), out[1] = floor(out[1]);
    return 1;
}

/* A ribbon's sample (RENDER_POLY_RIBBON): its point in the world, and where the game frame drew it (`sxy`, the GTE's screen word) as pixels of the game's
 * screen from the point's projection at the frame's camera (x in the game's pixels: the widescreen narrowing divided out), which the ribbon holds until the
 * next game frame: the tick's random jitter along a curve, and the GTE's own rounding, so at the game's camera the sample is where the game drew it.
 * Where the GTE could not say where the point is, the sample is its true projection: an axis it clamped to its screen range (-1024 to 1023, a point far
 * off the screen) has no jitter, and nor has a point nearer than half the projection distance (the GTE's divide saturates there and draws it short). */
int pc_effect_ribbon_sample(const void* view, const short* point, int sxy, float world[3], float jitter[2])
{
    jitter[0] = jitter[1] = 0;
    if (!pc_effect_point_world(view, point, world))
        return 0;
    double at[2], depth;
    const short sx = (short)sxy, sy = (short)(sxy >> 16);
    if (patch_screen(world, at, &depth) && depth * 2 > patch_cam.h) {
        double k = pc_view_k(patch_cam.view_n);
        if (sx > -1024 && sx < 1023)
            jitter[0] = (float)((sx - at[0]) / (k > 0 ? k : 1.0));
        if (sy > -1024 && sy < 1023)
            jitter[1] = (float)(sy - at[1]);
    }
    return 1;
}

#define BATCH_KEYS 64
static struct {
    const void* owner;
    int ordinal, count, has_was;
    uint32_t serial;
    float (*now)[3];
    float (*was)[3];
    int capacity;
} batch_keys[BATCH_KEYS];

/* The key of this frame's batch of `owner` (its `ordinal`th of the frame): as patch_key. */
static int batch_key(const void* owner, uint32_t serial)
{
    int ordinal = 0, slot = -1;
    for (;; ordinal++) {
        slot = -1;
        for (int i = 0; i < BATCH_KEYS && slot < 0; i++)
            if (batch_keys[i].owner == owner && batch_keys[i].ordinal == ordinal)
                slot = i;
        if (slot < 0 || batch_keys[slot].serial != serial)
            break;
    }
    if (slot < 0) {
        slot = 0;
        for (int i = 0; i < BATCH_KEYS; i++) {
            if (!batch_keys[i].owner) {
                slot = i;
                break;
            }
            if ((uint32_t)(serial - batch_keys[i].serial) > (uint32_t)(serial - batch_keys[slot].serial))
                slot = i;
        }
        float(*now)[3] = batch_keys[slot].now, (*was)[3] = batch_keys[slot].was;
        int capacity = batch_keys[slot].capacity;
        memset(&batch_keys[slot], 0, sizeof batch_keys[slot]);
        batch_keys[slot].now = now, batch_keys[slot].was = was, batch_keys[slot].capacity = capacity;
        batch_keys[slot].owner = owner, batch_keys[slot].ordinal = ordinal, batch_keys[slot].serial = serial - 2;
    }
    return slot;
}

#define BATCH_CELLS 16 /* the cells of an instance (four bones each) */
int pc_effect_batch_native(const void* owner, const pc_native_cell* cells, int count, const int* order, unsigned* list_out, int* first_out)
{
    uint32_t serial;
    if (!pc_hw_active || count < 1 || count > 4096)
        return 0;
    if (studio_hides_effects()) {
        *list_out = 0, *first_out = 0;
        return 1;
    }
    if (!patch_frame(&serial))
        return 0;
    int key = batch_key(owner, serial);
    int points = count * 4;
    if (batch_keys[key].capacity < points) {
        float(*now)[3] = realloc(batch_keys[key].now, (size_t)points * sizeof *now);
        float(*was)[3] = realloc(batch_keys[key].was, (size_t)points * sizeof *was);
        if (!now || !was)
            return 0;
        batch_keys[key].now = now, batch_keys[key].was = was, batch_keys[key].capacity = points;
        batch_keys[key].serial = serial - 2; /* (no shape to blend from) */
    }
    int has_was = batch_keys[key].serial + 1 == serial && batch_keys[key].count == count;
    if (has_was)
        memcpy(batch_keys[key].was, batch_keys[key].now, (size_t)points * sizeof batch_keys[key].was[0]);
    for (int k = 0; k < count; k++)
        memcpy(batch_keys[key].now[k * 4], cells[k].world, sizeof cells[k].world);
    batch_keys[key].serial = serial, batch_keys[key].count = count, batch_keys[key].has_was = has_was;
    static uint32_t cell_entry[4096], entries[4096];
    for (int c0 = 0; c0 < count; c0 += BATCH_CELLS) {
        int n = count - c0 < BATCH_CELLS ? count - c0 : BATCH_CELLS;
        render_polygon polygons[BATCH_CELLS];
        render_transform now[BATCH_CELLS * 4], was[BATCH_CELLS * 4];
        int instance = render_list_instances(patch_list);
        if (instance < 0)
            return 0;
        memset(polygons, 0, sizeof polygons);
        memset(now, 0, sizeof now);
        for (int k = 0; k < n; k++) {
            const pc_native_cell* c = &cells[c0 + k];
            render_polygon* q = &polygons[k];
            int textured = (c->flags & PC_ITEM_TEXTURED) != 0, shaded = (c->flags & PC_ITEM_SHADED) != 0, quad = c->verts == 4;
            for (int v = 0; v < 4; v++) {
                int b = k * 4 + v, src = c->ribbon || v < c->verts ? v : c->verts - 1;
                now[b].rotation[0][0] = now[b].rotation[1][1] = now[b].rotation[2][2] = 1;
                was[b] = now[b];
                memcpy(now[b].translation, c->world[src], sizeof now[b].translation);
                memcpy(was[b].translation, has_was ? batch_keys[key].was[(c0 + k) * 4 + v] : c->world[src], sizeof was[b].translation);
                q->bone[v] = (uint8_t)b;
                if (c->ribbon) /* (a sample's jitter and, at the segment's two, its width; the joins at the third) */
                    q->vnormal[v][0] = c->jitter[v][0], q->vnormal[v][1] = c->jitter[v][1], q->vnormal[v][2] = v < 2 ? c->width[v] : v == 2 ? (float)c->join : 0.0f;
                q->uv[v][0] = c->u[src], q->uv[v][1] = c->v[src];
                for (int a = 0; a < 3; a++) {
                    float shade = (float)c->rgb[shaded ? src : 0][a] * pc_effect_brightness;
                    q->rgb[v][a] = (uint8_t)(shade < 0.0f ? 0.0f : shade > 255.0f ? 255.0f : shade);
                }
            }
            q->code = (uint8_t)(0x20 | (quad ? 8 : 0) | (textured ? 4 : 0) | (shaded ? 0x10 : 0) | (c->flags & PC_ITEM_SEMI ? 2 : 0));
            q->tpage = c->mode, q->clut = c->clut;
            q->flags = (uint8_t)((quad ? RENDER_POLY_QUAD : 0) | RENDER_POLY_DOUBLE_SIDED | (c->ribbon ? RENDER_POLY_RIBBON : 0));
            cell_entry[c0 + k] = (uint32_t)instance << 16 | (uint32_t)k;
        }
        render_mesh mesh = render_mesh_transient(polygons, n);
        if (!mesh)
            return 0;
        render_instance in;
        memset(&in, 0, sizeof in);
        in.mesh = mesh;
        in.palette = now;
        in.previous = has_was ? was : NULL;
        in.bones = n * 4;
        in.blend_effect = cells[c0].blend_effect;
        for (int k = 0; k < n; k++)
            if (cells[c0 + k].carried) { /* (one carrier an instance: a trail's newest edge) */
                in.carried |= (uint64_t)cells[c0 + k].carried << (k * 4);
                in.carried_list = cells[c0 + k].carried_list;
                in.carried_instance = cells[c0 + k].carried_instance, in.carried_bone = cells[c0 + k].carried_bone;
            }
        render_list_add(patch_list, &in);
        pc_effect_patches_blended += has_was;
    }
    for (int k = 0; k < count; k++)
        entries[k] = cell_entry[order[k]];
    int first = render_list_translucent(patch_list, entries, NULL, count);
    if (first < 0)
        return 0;
    ++pc_effect_patches_made;
    *list_out = patch_list, *first_out = first;
    return 1;
}
