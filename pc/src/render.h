/* Native 3D submission (design notes in pc/docs/Native_Rendering.md).
 *
 * Game-side code registers immutable meshes once (PS1 polygons: positions,
 * normals, UVs, baked vertex colours, texture page/CLUT, GPU code and
 * per-polygon flags) and submits instances of them each frame into a draw
 * list with a world transform. A list carries the camera (the game's GTE view
 * matrix and projection) and the PS1 rules its polygons follow (ordering-table
 * near/far range, distance UV halving). The list is drawn where its marker
 * packet sits in the frame's ordering table, so it keeps its place among the
 * packets the game still builds (2D, effects, drop shadows): it goes
 * into the same scaled VRAM target, G-buffer and depth buffer as the rest of
 * the frame (gpu_hw.c), depth-tested with exact per-pixel depth, and packets
 * drawn after it are hidden where the native geometry is in front of them.
 *
 * Everything here runs on the game thread (the one that owns the GL context).
 * Without the hardware rasterizer (ROOD_SCALE=0, software presentation) the
 * API reports itself unavailable and callers keep their packet paths. */
#ifndef ROOD_RENDER_H
#define ROOD_RENDER_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- meshes ---- */

enum {
    RENDER_POLY_QUAD = 1, /* four vertices (the PS1's 0,1,2 + 1,3,2 triangles) */
    RENDER_POLY_DOUBLE_SIDED = 2, /* never back-face culled */
    /* Object rules only: a non-planar quad split along the diagonal the PS1
     * picks from its projected corners (weapon_packets.c split_quad), each
     * triangle culled and sorted on its own. */
    RENDER_POLY_SPLIT = 4,
    /* A screen-aligned sprite (effect particles: the PS1 projects a centre
     * and places the corners in screen space around it): position[0] is the
     * centre, `offset` the corners' screen offsets in pixels when the centre
     * was at depth `offset_depth` (they scale with offset_depth / depth, as
     * the game's sprites do). Drawn facing the camera at the centre's depth. */
    RENDER_POLY_SPRITE = 8,
    /* Smooth shading: `vnormal` holds a normal for each vertex (model space), interpolated across the polygon; without the flag the polygon has the one normal. A
     * polygon marked for render_polygons_smooth before the call has them made by it. */
    RENDER_POLY_SMOOTH = 16,
    /* A ribbon's quad (effect trails, the particles' ribbons, lines): vertices 0 and 1 are the segment's two samples, 2 and 3 the samples before and after
     * it (bone points in the world). `vnormal[v]` holds sample v's jitter (x, y: pixels of the game's screen from its projection) and, for 0 and 1, the pixels
     * each side of it (z); vnormal[2].z the PC_RIBBON_* join bits (draw_items.h). The quad's corners 0 and 2 are the first sample's projection, moved by the
     * jitter, plus and minus its width across the ribbon's direction on the screen there (the segment's, or with a neighbour sample the join of the two
     * segments' angles), 1 and 3 the second's, each at its sample's depth: the ribbon faces whichever camera looks and keeps its width in pixels. */
    RENDER_POLY_RIBBON = 32,
};
#define RENDER_MAX_BONES 64
typedef struct {
    float position[4][3]; /* model (bone) space; [3] unused for triangles */
    float normal[3]; /* model space; zero: computed from the positions */
    float vnormal[4][3]; /* RENDER_POLY_SMOOTH: a normal for each vertex (model space) */
    uint8_t uv[4][2];
    uint8_t rgb[4][3]; /* baked PS1 vertex colour (128 = texel as is) */
    uint16_t tpage, clut; /* GPU texture page (blend mode bits 5-6, depth 7-8) and CLUT */
    uint8_t code; /* GPU polygon command: bit 1 semi-transparent, bit 2 textured, bit 0 raw */
    uint8_t flags; /* RENDER_POLY_* */
    uint8_t bone[4]; /* palette entry per vertex (0 for single-transform meshes) */
    uint8_t bias; /* ordering-table bias in buckets (object rules; 0-15) */
    int16_t offset[4][2]; /* RENDER_POLY_SPRITE: corner offsets (pixels) */
    uint16_t offset_depth; /* RENDER_POLY_SPRITE: the depth (SZ) they were measured at */
    /* An animated material (render_list_uv_effects): 0 none, else the entry
     * of the list's UV effect table whose offset the vertices' UVs take
     * (uv = (uv + offset) & 255 per vertex, as the game writes them). */
    uint8_t uv_effect;
    int8_t actor_sort_offset; /* signed bucket adjustment from the actor model record */
    /* The image its key cells are read by (image_cells.h): a room page's (room_polygon.h room_texture_image, ROOM_IMAGE_FIRST on), 0
     * none (the space at its page). */
    uint16_t image;
    /* What emitted it, for glows (glows.c): a particle system's tag
     * (effect_native.c), 0 for none (the instance's mesh stands for it). */
    uint32_t source;
} render_polygon;
/* A mesh handle (0 = none). Handles carry a generation: a destroyed mesh's
 * handle stays invalid even after its slot is reused. */
typedef uint32_t render_mesh;
render_mesh render_mesh_create(const render_polygon* polygons, int count);
/* The vertex normals of the polygons marked RENDER_POLY_SMOOTH: the average, weighted by area, of the face normals of the marked polygons that share the vertex
 * (its position) and lie within `crease_degrees` of this polygon's face; a crease sharper than that stays an edge. The polygons' positions stay as they are. */
void render_polygons_smooth(render_polygon* polygons, int count, float crease_degrees);
/* A mesh for this frame only (effects rebuilt every frame): destroyed by the
 * renderer once the frames that may replay it are gone. */
render_mesh render_mesh_transient(const render_polygon* polygons, int count);
/* Replace a live mesh's polygons (same count; the handle stays valid):
 * returns 0 when the handle is stale or the count differs. */
int render_mesh_update(render_mesh mesh, const render_polygon* polygons, int count);
void render_mesh_destroy(render_mesh mesh);
int render_mesh_polygons(render_mesh mesh); /* -1 when the handle is stale */
/* Emissive texels limited to some surfaces (emissive.cpp, pc/docs/Emissive.md
 * Scope): per polygon, the scope bits of the entries it may glow with
 * (bits[i] for polygon i; NULL: none). Kept across render_mesh_update. */
int render_mesh_emissive_scope(render_mesh mesh, const uint16_t* bits);
int render_mesh_dump(render_mesh mesh, const char* path);
int render_mesh_reference(render_mesh mesh, const char* path); /* the polygons and palette as drawn, binary (parity checks) */
/* One triangle of a drawn model, posed (render_mesh_posed): world positions, the texture coordinates of its corners, the page and CLUT it
 * samples, and the polygon it came from (a quad: its two triangles, quad 1 and 2; 0 for a triangle). */
typedef struct {
    float position[3][3];
    uint8_t uv[3][2];
    uint16_t tpage, clut;
    int polygon;
    uint8_t quad;
} render_posed_triangle;
int render_mesh_posed(render_mesh mesh, render_posed_triangle* out, int max);
/* Model-space triangles in the bind pose. Untextured faces are returned with tpage = UINT16_MAX. */
int render_mesh_bind_triangles(render_mesh mesh, render_posed_triangle* out, int max);
int render_mesh_variants(render_mesh mesh, const uint16_t* ids);
int render_mesh_rest(render_mesh mesh, const float (*offset)[3], int bones); /* a skinned model's bind pose: each bone's origin (material detail's one object frame) */
int render_mesh_polygon_texture(render_mesh mesh, int index, unsigned* tpage, unsigned* clut, unsigned char box[4]);

/* ---- cameras and lists ---- */

typedef struct {
    /* world -> GTE view space: view = rotation * world + translation. The
     * rows keep the GTE matrix's scales (X carries the pixel aspect). */
    float rotation[3][3], translation[3];
    float h, ofx, ofy; /* GTE H and screen offset (pixels) */
    int view_n; /* viewport narrowing captured with the lens and pose */
} render_camera;
/* The PS1 rules room polygons follow (BATTLE/2EA3C.s): a polygon is kept when
 * its sort bucket (largest vertex depth >> 2, plus the instance's bias) lies
 * in [near_bucket, far_bucket); beyond lod_bucket its UVs are halved and it
 * samples the page before its own (the game's half-size copies), unless the
 * PS1 would subdivide it (subdivision enabled, large on screen and within the
 * instance's subdivision range). */
typedef struct {
    int near_bucket, far_bucket, lod_bucket;
    int subdivision; /* the room's subdivision switch (vs_render_drawRoomGeometry mode bit 0) */
    /* Object rules (characters, weapons, props: BATTLE/4B16C.s): 0 for the
     * room. A polygon is culled when its first triangle's NCLIP is <= 0 (no
     * quad fallback), sorted by its average depth (quads (SZ0..3) >> 4,
     * triangles AVSZ3 with `zsf3`) plus its own bias and kept below
     * far_bucket; no UV halving or subdivision. The list does not reset
     * depth: it is depth-tested against the native surfaces drawn before it
     * in the frame (the room, other objects) and becomes part of them, and
     * its G-buffer marks moving geometry. */
    int objects;
    int zsf3; /* GTE ZSF3 (AVSZ3 scale, 4.12) */
    /* Room rules drawn over the native surfaces so far (another room block,
     * the floor trigger marker's): no depth reset; depth-tested against the room and the
     * objects before it and added to them, as object lists are. */
    int layered;
    /* A layered list of cut walls drawn see-through (gameplay_walls_see_through, Native_Rendering.md "See-through
     * cut walls"; room_native.c pc_room_native_see_through): linked after everything else of the room's ordering
     * table, solid outside a soft region around the camera's line to Ashley (and enemies) and, inside it, one
     * layer (the nearest surface) blended over or dithered into what is there (vk_render.inc vk_draw_region).
     * Its polygons are the room's own (render_list_triangles gives none). OpenGL does not draw it. */
    int see_through;
    /* Seeing Ashley through walls (see_player.h, Native_Rendering.md "Seeing Ashley through walls"; Vulkan): 1 the
     * current room's list, whose surfaces inside the tube from the eye to his chest are left out (all of the cut in
     * the soft look, a dithered share in the dither look); 2 its region list (room_native.c: the same instances,
     * layered, linked after everything else of the room's ordering table like the see-through walls), which draws
     * only those surfaces, the nearest per pixel, blended back over what they hid at the cut's opacity. Its polygons
     * are the room's own (render_list_triangles gives none). OpenGL draws neither the cut nor the region list.
     * hole_strength: how much of the cut applies (0..1, the camera's weight), fixed when the list began. */
    int hole;
    float hole_strength;
    /* An effects list (RENDER_EFFECTS_*): translucent entries only (every
     * polygon of it, semi-transparent or not, is drawn at translucent
     * markers; the list itself has no marker). Its markers draw once the
     * room list of the ordering table drew, hidden behind the native
     * surfaces before them with the slack the packet path gives decals
     * (sprites: behind the nearest point of the sprite), opaque texels
     * unlit (G-buffer normal alpha 0) with their depth. */
    int effects;
} render_rules;

/* A flying view clips native surfaces geometrically. Marker placement
 * still uses the scene's own bucket range. */
static inline void render_rules_free_camera(render_rules* rules)
{
    rules->near_bucket = 0;
    rules->far_bucket = 1 << 20;
}

enum {
    RENDER_EFFECTS_SHADOWS = 1, /* drop shadows (actor_shadow.c), platforms' squares (room_shadows.inc) */
    RENDER_EFFECTS_SPRITES = 2, /* particles and effect sprites */
    RENDER_EFFECTS_OVERLAY = 4, /* effect surfaces the game's ordering table alone orders (rings, grids, trails: effect_native.c pc_effect_patch_native): never hidden behind a surface of the room, as the game's own never were */
};
typedef struct {
    float rotation[3][3], translation[3];
} render_transform;
/* A grid of points in waves (the effect grids, effect_native.c): bone b of an instance that has one is the point of row `row0 + b / cols`,
 * column `b % cols`, at `transform` (grid space to world) of (x[c] + amplitude[0] sin(a), y, z[r] + amplitude[1] cos(b)) for
 * a = phase[0] + r row_step[0] + c column_step[0] and b likewise with [1] (angles in 4096ths of a turn). */
typedef struct {
    render_transform transform;
    float x[9], z[9], y;
    float amplitude[2], phase[2], row_step[2], column_step[2];
} render_wave_state;
typedef struct {
    render_wave_state was, now; /* the two game frames' states (phases unwrapped: now's are was's plus the step) */
    int row0, cols;
} render_wave;
enum {
    RENDER_OVERRIDE_COLOR = 1, /* every vertex takes `color` (flat-shaded models, the floor trigger marker) */
    /* texture page `tpage` | the polygon's tpage bits, CLUT `clut` + the
     * polygon's clut (16-bit: a material group's alternate CLUT offset) */
    RENDER_OVERRIDE_TEXTURE = 2,
    /* every vertex keeps its own colour, times `color` / 128; its untextured polygons are cloth: a grain in the texels of their own UVs
     * (v below 128 felt, above it fur; santa_hat.c) */
    RENDER_OVERRIDE_TINT = 4,
};
/* render_instance.blend: the whole instance semi-transparent (the blended
 * model builders): every polygon becomes textured, modulated and
 * semi-transparent, the PS1 blend mode bits (0 B/2+F/2, 1 B+F, 2 B-F,
 * 3 B+F/4) replacing the polygon's own (the override page is still ORed
 * in). 0: polygons keep their own code. */
#define RENDER_BLEND(mode) (1 + ((mode) & 3))
typedef struct {
    render_mesh mesh;
    render_mesh previous_mesh; /* same model and topology before a SEQ vertex edit */
    float rotation[3][3], translation[3]; /* model -> world (no palette) */
    int bias; /* ordering-table bias (buckets) */
    int subdivision_level; /* 0-3 */
    /* Bone palette (model -> world per bone, copied by render_list_add):
     * when `bones` > 0 it replaces rotation/translation. `previous` is the
     * same model's palette in the frame before (same count), or NULL: frame
     * interpolation blends between them. */
    const render_transform* palette;
    const render_transform* previous;
    int bones;
    int override; /* RENDER_OVERRIDE_* */
    uint8_t color[3];
    uint16_t tpage, clut;
    int blend; /* RENDER_BLEND(mode) or 0 */
    /* An actor's twin image (S2, pc/docs/plans/2026-12-29-actors-by-image-handle.md): the renderer's image id (0: none, the page is read) and
     * the image in its page, in texels (u, v of its first texel; its width and height): the texel fetch reads the twin at the polygon's
     * (u, v) less the offset, every key (material, emissive, atlas motion) stays the page's. Temporary: S3 and S4 move the keys to the
     * image's coordinates, and S6 lands only when no instance carries an offset. */
    uint16_t twin;
    int16_t twin_place[4];
    uint16_t twin_page; /* the page word its place is in (0xffff: no place, an unplaced image); S3's key cells (image_cells.h) */
    /* Diagnostics only (RPC anim_trace): the game object the instance
     * belongs to (e.g. the actor's address), 0 when none. */
    uint32_t owner;
    /* Frame interpolation over several game frames (a pose the game holds
     * for some frames between changes): the palette is drawn at blend
     * (blend_offset + t) * blend_scale between `previous` and `palette`
     * instead of t (0 scale: 1, the plain frame-to-frame blend). The live
     * frame (t = 1) is then drawn partway too. */
    float blend_offset, blend_scale;
    /* Bones (bit b) that stand on a bone of an instance of an object list drawn this frame: at every instant they keep the place in its frame that
     * `palette` gives them (a weapon's trail on its blade). 0: none. */
    uint64_t carried;
    uint32_t carried_list;
    int carried_instance, carried_bone;
    /* A share of the instance's pixels left out by an ordered dither (room
     * groups of a wall piece fading, gameplay_walls.c): 0 solid.
     * `cut_previous` is the share in the frame before (frame interpolation
     * blends the two). In a see-through walls list (render_rules.see_through)
     * the pair is instead how far the see-through region applies (1 fully). */
    float cut, cut_previous;
    /* See-through walls lists: which faces draw (RENDER_SEE_BOTH: a wall the game cuts, both sides; RENDER_SEE_BACK:
     * a wall the cutaway angle keeps, only its back faces, the outside the game never shows). In the room list
     * RENDER_SEE_SOLID: a wall the game's mask cuts drawn because it is out of the way (gameplay_walls.c), both
     * faces. In all three bits 8-15 are the outside's shade: polygons not raw-textured whose every vertex colour is
     * at most it are the wall's outside and are never drawn (gameplay_walls_outside_shade). */
    int see_faces;
    int blend_effect; /* pc_blend_effect for native translucent draws (0: global settings) */
    /* A room group the room's data moves (a platform, a door, a scripted object: pc_room_group_moves): the path tracer
     * takes it as a rigid moving instance of a room list (vk_rt.inc's movers), not as part of the static room. */
    int rigid_mover;
    /* Such a group while it moves (its place changed in the last game frames) or stands away from where the scene capture
     * has it: its pixels are marked moving (room_native.c group_moving_now); at its captured place it is lit as the room. */
    int rigid_moving;
    /* With `previous`: the bones are a wave grid's points, which an in-between image evaluates from the two frames' states blended at t (the
     * waves keep their height) in place of blending the palettes. The palettes stay the frames' own points (copied by render_list_add). */
    const render_wave* wave;
    /* A character's rim light (actor_rim.h; Vulkan): rim[0..2] the colour its edge's texels take (texel x rim / 1, the
     * game's flat copy: companionColor / 128), rim[3] > 0 on; rim_offset the game's copy's offset (world units, xyz),
     * the side the edge lights. */
    float rim[4], rim_offset[4];
} render_instance;
enum { RENDER_SEE_BOTH = 1, RENDER_SEE_BACK = 2, RENDER_SEE_SOLID = 3 };
/* What a list draws: its arrays are kept and sized by kind (render.c "the lists' arrays, by kind"), so lists that draw alike share
 * them. Every list names one; a list begun without one stops the game with a message (a caller to fix). */
typedef enum {
    RENDER_LIST_NONE,
    RENDER_LIST_ROOM, /* the room's geometry (room_native.c) */
    RENDER_LIST_ROOM_HOLE, /* the room's cut-away holes */
    RENDER_LIST_ROOM_SEE, /* the room's see-through walls */
    RENDER_LIST_ACTOR, /* a character or object model (actor_native.c) */
    RENDER_LIST_EFFECT_SHADOW, /* effect_native.c: the shadow blobs */
    RENDER_LIST_EFFECT_PLATFORM, /* the platforms */
    RENDER_LIST_EFFECT_SPRITES, /* the particle sprites */
    RENDER_LIST_EFFECT_PATCHES, /* the effect plugins' patches */
    RENDER_LIST_STUDIO_STAGE, /* rood_studio.c: the stage */
    RENDER_LIST_STUDIO_MODEL, /* a model or part */
    RENDER_LIST_REJECTED_ACTORS, /* the photo mode's candidate-only actors (render.c) */
    RENDER_LIST_KINDS
} render_list_kind;
/* Start a list for this frame; returns its id (nonzero), 0 when native
 * drawing is unavailable. The camera and rules are copied. */
uint32_t render_list_begin(render_list_kind kind, const render_camera* camera, const render_rules* rules);
/* Studio owns one room and up to three model lists while the game is held. */
uint32_t render_list_studio_begin(int slot, render_list_kind kind, const render_camera* camera, const render_rules* rules);
void render_list_studio_clear(void);
/* The camera list `id` was begun with (the camera its frame is drawn with);
 * 0 when the list is gone. */
int render_list_camera(uint32_t list, render_camera* out);
/* Candidates for a held room, in room group order. The live draw list
 * still carries the game-camera selection and its per-group fades. */
struct photo_room_pose;
void render_list_room_candidate(uint32_t list, unsigned group, unsigned flags, unsigned traits,
    const render_instance* instance, const struct photo_room_pose* pose);
struct photo_bone_pose;
void render_list_shadow_candidate(uint32_t list, render_mesh mesh,
    const render_transform* transform, int actor, const struct photo_bone_pose* pose);

void render_list_add(uint32_t list, const render_instance* instance);
/* Keep the ordering table displacement relative to this actor list's first draw.
 * `in_world`: the instance's palette is `pose` composed in the world (photo_world_pose), not `matrices` taken out of the view. */
struct photo_projection;
struct photo_matrix;
struct photo_model_vertex;
void render_list_add_actor(uint32_t list, const render_instance* instance, int bucket_shift,
    const struct photo_projection* projection, const struct photo_matrix* matrices,
    const struct photo_model_vertex* vertices, int vertex_count,
    const struct photo_bone_pose* pose, int inherited, int in_world, int actor_slot, int attachment);
/* An actor's pose (photo_actor_pose.h) in the world: the last `bones` of the chain, or 0 with `palette` left as it is.
 * The game composes every bone with the view it draws with, each product a whole 4096th and each link floored to a whole unit: taken back
 * out of that view, a hand lies up to some nine units from where the animation has it, another way for each view, and during an action the
 * game's camera is not even the one drawn. The operands its chain is made of say the same pose with no camera in it, so it is composed
 * from them in floating point, `past` (NULL: 0) beyond the whole-unit root. Only a bone made to face the camera needs one: `view`. */
int photo_world_pose(const struct photo_bone_pose* pose, int inherited, int bones, const render_camera* view, const float past[3],
    render_transform* palette);
/* Vertex colour adjustment for the whole list (vs_render_tintRoomGeometryPrimitives on the room
 * packets): fade toward each colour's luminance by fade/4096, then add the
 * signed offsets, clamped to 0..255. */
void render_list_tint(uint32_t list, int dr, int dg, int db, int fade);
/* A gain on the lists' vertex colours (the Vulkan native shader; a replay between two game frames whose texture palettes were scaled, the field's dim and the light coming back:
 * the picture's gain at this image; NULL or 1, 1, 1: none). The next draws take it, until it is set again. */
void render_gain(const float* rgb);
/* Object lists: the polygons of the list's instances in the order the PS1
 * draws them this frame (its ordering-table order; entries are instance
 * index << 16 | polygon index; copied, replacing an earlier order). The list
 * then paints in that order, as the PS1 does, and is depth-tested only
 * against the surfaces drawn before it (room, other models): models built
 * from intersecting shells (hair over a scalp, a coat over a body), and
 * layered copies of one model, look as they do on the PS1 and stay exact
 * against the world. Without an order the instances depth-test themselves. */
void render_list_order(uint32_t list, const uint32_t* order, int count);
/* Animated materials (room texture effects, room_effects.c): the UV
 * offsets the game's effects apply this frame, entry i for polygons with
 * uv_effect i + 1. Each polygon's vertex UVs become (uv + offset) & 255 (the
 * bytes the game writes, so the frame matches the packet path exactly).
 * Frame interpolation draws the offset at t as offset - (1 - t) * shift
 * (`shift`: the unwrapped motion since the previous game frame; 0 snaps),
 * texels past the effect's window (`base` + `size` texels on each axis,
 * size 0: none) wrapping back by `period` texels, as the game's scroll
 * wraps; every game frame is exact. Copied; replaces an earlier table. */
#define RENDER_MAX_UV_EFFECTS 64
typedef struct {
    int16_t offset[2];
    float shift[2];
    uint8_t base[2];
    uint16_t size[2], period[2];
} render_uv_effect;
void render_list_uv_effects(uint32_t list, const render_uv_effect* effects, int count);
/* The recording (its seq) the presenter is drawing again for the picture on screen, 0 when none: the draws traced for RPC uv_effects "drawn"
 * carry it (others carry the recording in progress). */
void render_uv_trace_redraw(unsigned seq);
/* An animated texture copy. X and widths count packed VRAM words. */
#define RENDER_ACTOR_TEXTURE_PARTS 4
typedef struct {
    int16_t destination[4]; /* x, y, width, height */
    int16_t source[4]; /* previous x, y and current x, y; circular: origin x, y and old/new row */
    int16_t period_y; /* circular strips wrap at this height; 0 for a moving window */
} render_texture_motion;
void render_list_texture_motion(uint32_t list, const render_texture_motion* parts, int count);
/* Whether list `id` uses the object rules (1), the room's (0), is a layered
 * room block (2), an effects list (3), or is gone (-1). */
int render_list_objects(uint32_t list);
/* An effects list's kind (RENDER_EFFECTS_*), 0 for other lists, -1 when gone. */
int render_list_effects(uint32_t list);
/* Every polygon of the list's instances (both faces, no culling) as world
 * space triangles with their surface: shadow casters for the path tracer.
 * Returns the number of triangles passed to `emit`. */
typedef void (*render_triangle_sink)(void* context, const float world[9], const uint8_t rgb[9], const uint8_t uv[6],
    unsigned code, unsigned tpage, unsigned clut);
int render_list_triangles(uint32_t list, render_triangle_sink emit, void* context);
/* The census of the actors' textures drawn without an actor's list (draw_items.c): the textured polygons of the lists begun in game frames
 * after `*last` (moved on to the latest), of every kind but the actors' and the room's, with their list's kind and the place (x, y, w, h) each
 * reads in the space, and its texel depth (0: 4-bit, 1: 8-bit, 2: 15-bit). */
void render_lists_census(uint32_t* last, void (*visit)(void* context, int kind, int x, int y, int w, int h, int depth), void* context);
/* ... only the instances whose mesh `keep` accepts (it gets the same context;
 * the others cost nothing: not transformed). */
int render_list_triangles_where(uint32_t list, int (*keep)(void* context, uint32_t mesh), render_triangle_sink emit,
    void* context);
/* The texture pages and CLUTs a list's polygons sample (each instance's polygons with the instance's overrides): `visit` is called for each distinct pair as met
 * (a run of equal pairs once), and returns nonzero to stop. Returns 1 when stopped, 0 when the walk finished, -1 when the list is gone. Costs a walk of the
 * polygons, no transform: for the texture resources (gpu_hw.c tex_list_pure). */
int render_list_pages(uint32_t list, int (*visit)(void* context, unsigned tpage, unsigned clut), void* context);
/* ... and the twin images its instances read (render_instance.twin: the renderer's image ids), in the same way (nonzero from `visit` stops the walk). */
int render_list_images(uint32_t list, int (*visit)(void* context, unsigned image), void* context);
/* The frames the game drew so far (game-side code keys "this frame" and "the previous frame" on it). */
uint32_t render_frame_serial(void);
/* The game drew a frame (an ordering table), and a field's present follows (boot_runtime.c pc_field_present): with a frame drawn the serial
 * advances by one and the meshes no list names go. Game thread only; nothing on the renderer thread. */
void render_frame_drawn(void);
void render_frame_sync(void);
/* Link the list into a PS1 ordering table: writes a three-word marker
 * packet (a GPU no-op on any other path) at `packet` and links it at the
 * head of `*ot_entry`. Returns the word after the packet. */
uint32_t* render_list_link(uint32_t list, uint32_t* ot_entry, uint32_t* packet);

/* ---- translucent polygons ----
 * Semi-transparent polygons (the polygon's code bit 1, or an instance's
 * blend) are never drawn with the list. Each one is drawn where the PS1
 * would draw it: the list keeps a sequence of polygon entries (instance
 * index << 16 | polygon index) and translucent markers in the ordering table
 * draw ranges of it, in sequence order, with the PS1's semi-transparency:
 * texels with the STP bit (all pixels when untextured) blend with the blend
 * mode of their texture page and write neither depth nor the G-buffer;
 * the polygon's opaque texels draw as opaque ones do. Translucent pixels
 * are hidden behind the native surfaces drawn before them (room, objects),
 * not behind each other. A list's translucent markers draw only when the
 * list itself drew earlier in the same ordering table, so a list's own
 * marker must come first (link it at a bucket no nearer than any of its
 * translucent markers'). */
enum {
    /* The game decided this polygon is drawn (the room's back-face and
     * ordering-table tests): no culling here. */
    RENDER_TRANSLUCENT_DECIDED = 1,
    /* With DECIDED: the room's distance UV halving applies. */
    RENDER_TRANSLUCENT_HALVE = 2,
};
/* Append entries (with RENDER_TRANSLUCENT_* flags each, or NULL for none)
 * to the list's translucent sequence; returns the index of the first, -1
 * when the list is gone or out of memory. */
int render_list_translucent(uint32_t list, const uint32_t* entries, const uint8_t* flags, int count);
/* Entries in the translucent sequence so far (-1 when the list is gone). */
int render_list_translucent_count(uint32_t list);
/* Instances in the list so far (-1 when the list is gone). */
int render_list_instances(uint32_t list);
/* Drop the sequence (markers already linked then draw nothing). */
void render_list_translucent_clear(uint32_t list);
/* Link a translucent marker (five words) that draws entries
 * [first, first + count) of the sequence; returns the word after it. */
uint32_t* render_list_link_translucent(uint32_t list, int first, int count, uint32_t* ot_entry, uint32_t* packet);
/* The list's semi-transparent polygons (as render_list_triangles, with the
 * semi-transparency bit in `code` and the blend mode in `tpage`): glowing
 * surfaces for the path tracer. */
int render_list_translucent_triangles(uint32_t list, render_triangle_sink emit, void* context);
/* Inside a render_triangle_sink: the polygon's source tag (render_polygon
 * .source) and its instance's mesh handle (glow identity, glows.c). */
void render_emit_tag(uint32_t* source, uint32_t* mesh);
/* Inside a render_triangle_sink: the polygon the triangle belongs to (its
 * four UVs: the texture's UV box, emissive_editor.cpp). */
const render_polygon* render_emit_polygon(void);
/* ... and its index in its mesh. */
int render_emit_polygon_index(void);

/* Blend two palettes of one model (bones each) at t as frame interpolation
 * does (rotations through the skeleton found in them). */
void render_blend_palette(const render_transform* was, const render_transform* now, int bones, float t,
    render_transform* out);

/* ---- animation trace (RPC anim_trace) ----
 * For the next `count` presented images, every object instance of the lists
 * shown (pc_hw_present_lists) with its game frame, blend t, whether it had a
 * previous palette, whether the jump test refused to blend, and its palettes
 * (as drawn, the game frame's, the previous game frame's) go to `path`
 * (binary; pc/tools/anim_trace.py reads and classifies it). Returns 0 on
 * success. count 0 stops a trace. */
int render_anim_trace(const char* path, int count);
/* Presented images still to trace (0: idle). */
int render_anim_trace_remaining(void);
/* The newest frame's effects lists (the world-space effects), for the trace. */
int render_effect_lists(uint32_t* ids, int max);
extern int render_anim_trace_effects; /* the trace takes the effects' lists too (RPC anim_trace `effects`) */
/* Called once per presented image by the hardware path. */
void render_anim_trace_present(unsigned vsync, int replayed, float t, const uint32_t* lists, int count);

/* ---- vertex trace (RPC vertex_trace) ----
 * For the next `count` presented images, a few vertices of every instance of
 * the lists shown, as the shaders place them: the view-space position through
 * the presented camera and the instance's palette as drawn, unsnapped and as
 * the classic path floors it, and the screen position of each (text, one line
 * per vertex; pc/tools/vertex_jitter.py reads it). */
int render_vertex_trace(const char* path, int count);
int render_vertex_trace_remaining(void);
void render_vertex_trace_present(unsigned vsync, float t, const uint32_t* lists, int count);

/* ---- statistics (the last finished frame) ---- */

typedef struct {
    int lists, instances; /* native lists drawn, instances submitted */
    int native_triangles; /* triangles of submitted instances (before culling) */
    int meshes, mesh_polygons; /* live meshes and their polygons */
    int mesh_updates; /* render_mesh_update calls since startup (room geometry the game rewrote, room_native.c mesh_follow) */
    int uv_effects; /* animated materials submitted with the frame's lists (render_list_uv_effects) */
    /* Objects (characters, weapons, props; actor_native.c): */
    int object_lists, object_instances, object_triangles; /* drawn natively */
    int object_meshes_built; /* object meshes built in the frame (cache misses) */
    int interpolated_instances; /* instances drawn with a blended palette (replays) */
    /* Translucent polygons (render_list_translucent): */
    int translucent_markers, translucent_polygons; /* drawn natively (room and objects) */
    /* Other room blocks (render_rules.layered: the floor trigger marker's): */
    int layered_lists, layered_instances;
    /* 3D triangles of packets that are neither room nor object packets
     * (effects, drop shadows, particles: what is still reconstructed). */
    int legacy_other_triangles;
    /* Widescreen: 2D packet triangles drawn where they are (not compressed)
     * because every vertex was a GTE projection of the frame (gpu_hw.c
     * pc_hw_set_narrowed: the targeting sphere's lines, effects drawn as
     * packets); screen furniture never is (boot_runtime.c ot_front). */
    int narrowed_triangles;
    /* Drop shadows and effects (render_rules.effects): markers and polygons
     * drawn natively, packet triangles left to them, and effect packet
     * triangles the hardware path drew (native off, or its marker could
     * not draw: no room list before it). */
    int shadow_markers, shadow_polygons;
    int effect_markers, effect_polygons;
    int skipped_effect_triangles, legacy_effect_triangles;
    /* Without reference packets: native VRAM rectangles copied back from
     * the hardware target for readers (StoreImage, textures, copies) since
     * startup, and areas stale at the end of the frame. */
    int vram_syncs, stale_rects;
    long long list_bytes; /* the bytes the lists' arrays hold, theirs and their kinds' pools' (render.c: sized by what each kind uses) */
    long long list_bytes_unneeded; /* of those, arrays a list's kind does not use now (0: a slot holds only its own kind's) */
    long long list_bytes_pooled; /* of those, the sets in the kinds' pools (no list holds them; those no list took for a round of the ring are freed) */
    unsigned long long list_array_events; /* allocations, reallocations and frees of the lists' arrays since start (0 a frame in steady play) */
    unsigned lists_begun; /* the lists begun since start (render_state.h pc_render_lists_begun) */
} render_stats;
void render_stats_get(render_stats* stats);

/* ---- switches ---- */

/* Native characters paint their own polygons in the PS1's order (1,
 * default: as the PS1 shows models built from intersecting shells) or
 * depth-test them against each other (0). Against the room and other
 * models their depth is exact either way (but see pc_native_actor_window). */
extern int pc_native_actor_order;
/* Characters in PS1 order (pc_native_actor_order) against the room in PS1
 * order (pc_native_room_order): where a character's polygon is behind the
 * room surface in front of it by at most this many GTE units, and the PS1
 * painted it after that surface (its ordering-table bucket nearer than the
 * room polygon's), the character wins, as on the PS1 (a leg just behind a
 * door's plane as the character stands in the doorway). Further behind,
 * depth decides: characters never show through walls they are behind.
 * 0: depth alone. Default 96. Settings key native_actor_window, RPC
 * graphics actor_window_units. */
extern float pc_native_actor_window;
/* Packets drawn after a native list are hidden where they are behind it
 * (with a small tolerance, so decals and drop shadows on the floor stay). */
extern int pc_native_occlusion;
/* Room lists (1, default): room polygons on or within a small slack of the
 * nearest room surface paint in the PS1's ordering-table order (documents
 * on a table, notices on walls, rugs) instead of z-fighting; real
 * occlusion stays per pixel. 0: plain depth test. Settings key
 * native_room_order, ROOD_NATIVE_ROOM_ORDER at startup, RPC graphics
 * room_order (room_slack, room_slack_units
 * tune pc_native_room_slack: relative, GTE units). */
extern int pc_native_room_order;
/* Vertex positions (settings key vertex_snap, RPC graphics vertex_snap, ROOD_VERTEX_SNAP): 1 as the PS1 has them (view-space positions floored to
 * whole units, the game's whole-unit camera and group translations), 0 smooth: positions stay sub-unit end to end. */
extern int pc_vertex_snap;
extern float pc_native_room_slack[2];
#ifdef __cplusplus
}
#endif
#endif
