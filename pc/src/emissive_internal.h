// Emissive texels: what emissive.cpp shares with its editor and RPC
// (emissive_editor.cpp). Design: pc/docs/Emissive.md.
#ifndef ROOD_EMISSIVE_INTERNAL_H
#define ROOD_EMISSIVE_INTERNAL_H
#include <stdint.h>
#include <array>
#include <string>
#include <vector>
#include "light_prefabs.h" /* prefab::Json */
#include "emissive.h" /* PC_MATERIAL_PLANES */

namespace emissive {

enum { ORIGIN_CURATED = 0, ORIGIN_OVERRIDE = 1, ORIGIN_USER = 2 };
enum { MAX_SLOTS = 256 };
/* The last slot is the Material review's highlight (set_highlight): the
 * catalog keeps MAX_ENTRIES. */
enum { HIGHLIGHT_SLOT = MAX_SLOTS - 1, MAX_ENTRIES = MAX_SLOTS - 2 };

/* A texture the entry applies to: the content key of a polygon's UV box
 * (fixture_lib.py ikey), its size in texels, optionally its CLUT's colours
 * (clut key), and where that box sits in the entry's texture space. */
struct Match {
    prefab::Json extra = prefab::Json::object();
    std::string key, clut;
    int w = 0, h = 0;
    int ox = 0, oy = 0;
};
/* Which texels glow, in texture space (texels; x right, y down from the
 * first match's box origin). No rects and no polygons: the whole texture.
 * The filters apply per drawn texel. */
struct Mask {
    prefab::Json extra = prefab::Json::object();
    std::vector<std::array<int, 4>> rects; /* x0, y0, x1, y1 (x1, y1 excluded) */
    std::vector<std::vector<std::array<float, 2>>> polygons;
    bool has_indices = false;
    uint8_t indices[32] = {}; /* CLUT index set (bits) */
    bool has_color = false;
    int cmin[3] = { 0, 0, 0 }, cmax[3] = { 31, 31, 31 }; /* 5-bit */
    float lmin = 0, lmax = 1; /* luminance 0..1 */
    /* A painted map (materials.h): the channel ("emissive") of each matched
     * texture, by its key, gives every texel's amount (0: it does not glow;
     * 255: fully). Empty: every texel the shapes cover, fully. */
    std::string map;
};
/* Where an entry applies (pc/docs/Emissive.md, Scope). A mask is in
 * texture space, so every surface sampling its texels would glow; a scope
 * limits that. Empty: everywhere (the default). `rooms` limits the entry to
 * those rooms; `surfaces` and `models` (either) to those room polygons and
 * those characters' or props' models. All identifiers are the game data's
 * own, the same every visit: a room is (zone, room) as the state RPC names
 * it; a surface is a room polygon by its byte offset in the room's geometry
 * data (scene_capture.h scene_triangle.polygon); a model is the content
 * hash of its data (actor_native.c: kind, groups, vertices, records). */
struct Surface {
    int zone = -1, room = -1;
    uint32_t polygon = 0;
    prefab::Json extra = prefab::Json::object();
    bool operator==(const Surface& o) const { return zone == o.zone && room == o.room && polygon == o.polygon; }
};
struct Scope {
    prefab::Json extra = prefab::Json::object();
    std::vector<std::array<int, 2>> rooms;
    std::vector<Surface> surfaces;
    /* Original valid groups retain opaque metadata, duplicate memberships and
     * empty groups. Serialization reconciles their polygons with surfaces so
     * edits to the runtime set never resurrect removed polygons. */
    std::vector<prefab::Json> surface_groups;
    std::vector<uint32_t> models;
    bool empty() const { return rooms.empty() && surfaces.empty() && models.empty(); }
    /* Limited to some surfaces or models: drawn with a scope bit (emissive.glsl). */
    bool per_surface() const { return !surfaces.empty() || !models.empty(); }
};
/* What a drawn polygon is, for scopes: a polygon of the current room's
 * geometry (its byte offset), a polygon of a model (its hash), or anything
 * else (other room blocks, effects: only unscoped and room-scoped entries). */
enum { SURFACE_ROOM = 0, SURFACE_MODEL = 1, SURFACE_OTHER = 2 };
struct Entry {
    prefab::Json extra = prefab::Json::object(); /* fields owned by generators / future versions */
    std::string id, name, where, note, review;
    std::vector<Match> match;
    Mask mask;
    Scope scope;
    float color[3] = { 1, 1, 1 }; /* tint */
    float strength = 1; /* x the texel's colour (display light) */
    float light = 0; /* > 0: its room triangles are game glows, this much */
    float light_reach = 0; /* its glows' reach (world units; 0: the room's glow_reach) */
    float light_lift = 0; /* its glows this far in front of the surface (0: room surfaces on it, objects glow_emissive_lift) */
    bool enabled = true;
    int origin = ORIGIN_CURATED;
};
struct Catalog {
    std::vector<Entry> entries;
};
struct UseInfo {
    unsigned page, clut;
    uint8_t box[4];
    std::string key, entry;
    int refs;
};

/* Catalog */
std::string catalog_path();
std::string user_path();
const Catalog& catalog(); /* merged: curated, then the user's (same id replaces) */
const Catalog& curated_catalog();
uint32_t generation();
void reload();
const std::string& status();
const Entry* find(const std::string& id);
int index_of(const std::string& id);
void put(const Entry& e); /* into the user layer */
bool remove(const std::string& id); /* from the user layer */
std::string new_id();
bool user_dirty();
bool save_user(std::string* error);
bool entry_from_json(const prefab::Json& j, Entry& e, std::string* error);
prefab::Json entry_to_json(const Entry& e);
std::string catalog_text(const Catalog& c, const char* comment);
/* The user layer as text (the editor's undo snapshots: editor_undo.cpp),
 * and back (the layer replaced and unsaved; nothing when it is the same). */
std::string user_text();
/* Painted channels participating in the editor's ordinary transactions. */
std::string paint_state();
void restore_paint_state(const std::string& text);
void set_user_text(const std::string& text);

/* Textures and the map */
std::vector<uint16_t> clut_colours(unsigned tpage, unsigned clut); /* a CLUT's colours now (16 or 256; none at 16 bits) */
uint16_t texel(unsigned u, unsigned v, unsigned tpage, unsigned clut, unsigned* index);
std::string content_key(unsigned tpage, unsigned clut, int u0, int v0, int u1, int v1);
std::string clut_key(unsigned tpage, unsigned clut);
int palette_extent(unsigned tpage, unsigned clut, const uint8_t box[4]); /* the palette entries a texture's texels index (256 colours; else 0) */
std::string object_palette_key(unsigned tpage, unsigned clut, int extent); /* a model's palette key: its first `extent` colours (clut_key without one) */
const std::vector<UseInfo> use_list(bool compute_keys);
int marked_use_count();
int marked_cell_count();
int scope_overflow_count(); /* entries limited to surfaces left unmarked (over 16 at once) */
int light_triangle_count();
/* The room triangles that are lights now: their glow colour (light_rgb), the
 * triangle's texels and the glowing texels' amount (RPC emissive lights). */
struct LightInfo {
    int index = 0; /* scene triangle */
    uint32_t polygon = 0;
    float rgb[3] = { 0, 0, 0 };
    int texels = 0;
    float amount = 0;
};
std::vector<LightInfo> light_list();
int slot_at(unsigned u, unsigned v, unsigned tpage);
bool mask_covers(const Mask& m, int x, int y);
bool filters_pass(const Mask& m, unsigned index, uint16_t t, unsigned depth);
uint32_t map_serial();
/* The amount (0..255) of a marked texel: its painted map's value, else 255. */
int amount_at(unsigned u, unsigned v, unsigned tpage);
int colour_at(unsigned u, unsigned v, unsigned tpage, float rgb[3]); /* a painted glow colour (emissive_rgb), 0..1; 0: none painted */
/* A matched use of an entry with a painted map whose channel is missing or
 * of another size (the editor lists them). */
struct MapProblem {
    std::string entry, key, problem;
};
std::vector<MapProblem> map_problems();

/* A texture picked in the view (emissive_editor.cpp's picker, shared with
 * the material editor, material_editor.cpp): its content key and palette
 * key, where it is in VRAM (page, CLUT, UV box), the texel under the point
 * and the room it was picked in. */
struct TexturePick {
    bool valid = false;
    std::string key, clut_key;
    unsigned tpage = 0, clut = 0;
    uint8_t box[4] = { 0, 0, 0, 0 };
    int u = 0, v = 0, zone = -1, room = -1;
    float world[3] = { 0, 0, 0 };
    /* The surface (click-to-inspect, editor_inspect.cpp): SURFACE_ROOM with
     * the polygon's byte offset in the room data, SURFACE_MODEL with the
     * model's hash, or SURFACE_OTHER; the mesh handle and the polygon's
     * index in it; whether an object list (characters, weapons, props) drew
     * it; the picked triangle (world space). */
    int kind = 2;
    uint32_t polygon = 0, model = 0, mesh = 0;
    int polygon_index = -1, object_list = 0;
    float triangle[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    int w() const { return box[2] - box[0] + 1; }
    int h() const { return box[3] - box[1] + 1; }
};
bool pick_texture(float x, float y, TexturePick& out); /* window pixel */
bool pick_texture_world(const float p[3], TexturePick& out);
/* The texels of a box as RGBA (nearest, transparent texels transparent). */
std::vector<uint8_t> texture_rgba_box(unsigned tpage, unsigned clut, const uint8_t box[4]);
/* Where a texture (by key) is drawn now: a live use's page, CLUT and box. */
bool texture_where(const std::string& key, TexturePick& out);

/* Material response (emissive.cpp write_materials): the textures drawn now
 * that a material entry names, and the planes' values at a texel (0..255;
 * false where it has no material). */
struct MaterialUse {
    std::string key, entry;
    unsigned page = 0, clut = 0;
    uint8_t box[4] = { 0, 0, 0, 0 };
    bool painted = false; /* its roughness from its roughness.png */
    bool painted_metal = false; /* its metal from its metal.png */
    int relief = 0; /* 0 none, 1 its height.png, 2 estimated from its colours */
};
std::vector<MaterialUse> material_use_list();
/* Animated palettes (pc/docs/Materials.md "Animated palettes"): a CLUT slot
 * (tpage's colour depth, clut) is one palette while the player stays in a
 * room, whatever its colours do. Its variants: the keys (clut_key) it has
 * shown this room, the colours now first; its identity: the variant drawn
 * in the most frames (what surveys and new entries name); palette_is:
 * whether `key` is one of its variants (what matching tests). "" / none at
 * 16 bits. */
std::string palette_identity(unsigned tpage, unsigned clut);
std::vector<std::string> palette_variants(unsigned tpage, unsigned clut);
bool palette_is(unsigned tpage, unsigned clut, const std::string& key);
/* The palette keys a pick (or a texture's key and palette) matches by: its
 * palette key, then its slot's variants (none without a palette). */
std::vector<std::string> pick_palettes(const std::string& clut_key, unsigned tpage, unsigned clut);
/* The palettes the hashed uses draw with now, by CLUT slot (colour depth and
 * CLUT): its colours' key, its identity and variants, the uses, the entry
 * one of them has (RPC material palettes). */
struct PaletteInfo {
    int depth = 0;
    unsigned clut = 0;
    std::string key, identity, entry;
    int variants = 0, uses = 0;
};
std::vector<PaletteInfo> palette_list();
int material_cell_count();
/* Materials by object (emissive.cpp variants): how many (entry, texture) variants the polygons carry now, the rows of
 * their map and how many did not fit (their polygons use the texture's own entry). */
void variant_stats(int* count, int* rows, int* overflow);
/* The room's native groups now (materials by object: an entry's `groups` are these `offset`s): the group's block offset in
 * the room data, its triangles and its polygons (triangles, then quads: polygon i's byte offset is offset + 8 + i * 32,
 * a quad's offset + 8 + tris * 32 + (i - tris) * 40). */
struct RoomGroup {
    unsigned offset, tris, total;
};
std::vector<RoomGroup> room_groups();
uint32_t model_mesh(uint32_t model); /* a model's (legacy id) mesh handle, 0 none */
uint32_t model_mesh_by_id(const std::string& id); /* the same by its 8 digit legacy id or its 10 digit content key */
bool model_ids(uint32_t mesh, std::string* legacy, std::string* content);
std::vector<std::array<std::string, 3>> all_model_ids(); /* {mesh, legacy, content} of every model mesh known */
/* The planes at a texel (emissive.h PC_MATERIAL_*: roughness, specular, metal, slopes u and v, cavity). */
bool material_at(unsigned u, unsigned v, unsigned tpage, int out[PC_MATERIAL_PLANES]);

/* The Material review's highlight: every drawn texture with palette `clut`
 * (or, with no palette, the texture `key` of w x h) glows with its own colour
 * times `rgb` x `strength` (flat: `rgb` x `strength` itself, the texel's
 * colour left out; 0..4; not a light, no glows) in the reserved slot, over
 * any emissive mask there; clut and key both empty: none. Marked whatever
 * the setting emissive (strength 0: marked, nothing glows: for Isolate).
 * Changing only the strength rewrites the slot's parameters (a pulse is
 * cheap). */
void set_highlight(const std::string& clut, const std::string& key, int w, int h, const float rgb[3], float strength,
    bool flat);
/* Isolate: every texel drawn outside the highlight loses `dim` of its
 * brightness and `grey` of its colour (0..1 each; 0, 0: off). */
void set_isolate(float dim, float grey);
int highlight_cells(); /* cells marked by the highlight at the last write (0: none) */
/* The captured room's triangles (world space, 3 x xyz) drawn with the
 * palette `clut`, or with no palette the texture `key` of w x h. */
std::vector<std::array<float, 9>> texture_triangles(const std::string& clut, const std::string& key, int w, int h);

/* Scopes */
bool current_room(int* zone, int* room); /* the room the player is in (dev_state.c) */
bool in_room(const Scope& s, int zone, int room); /* no rooms: every room */
/* Whether the entry applies to a polygon of that kind (SURFACE_*: room
 * polygon byte offset, model hash) in room (zone, room). */
bool scope_allows(const Entry& e, int zone, int room, int kind, uint32_t polygon, uint32_t model);
/* A native mesh's kind (SURFACE_*) and, for room meshes, the byte offset of
 * its polygon `index` in the room data; for models, the model hash. */
int mesh_surface(uint32_t mesh, int index, uint32_t* polygon, uint32_t* model);
/* What the scopes know of a native mesh (false: unknown): its kind, a room
 * mesh's byte offset, triangle count and total polygons, a model's hash. */
bool mesh_detail(uint32_t mesh, int* kind, unsigned* offset, unsigned* tris, unsigned* total, uint32_t* model);
/* A model hash as the catalog writes it (8 hex digits). */
std::string model_key(uint32_t model);
bool parse_model_key(const std::string& s, uint32_t* model);

/* Surfaces drawn now that sample an entry's marked texels (the editor's
 * "Show other uses", RPC emissive surfaces): one per room polygon (by its
 * offset) or per mesh (models, other room blocks), with its triangles (world
 * space) to draw. */
struct SurfaceUse {
    int kind = SURFACE_OTHER; /* SURFACE_* */
    uint32_t polygon = 0, model = 0, mesh = 0;
    std::vector<std::array<float, 9>> triangles; /* world space (at most 64) */
    float centre[3] = { 0, 0, 0 }; /* of its first triangle */
    int texels = 0, covered = 0, glowing = 0; /* its texels, under the entry's shapes, glowing now (filters) */
    bool allowed = false; /* the entry's scope lets it glow */
    bool listed = false; /* named by the scope (surfaces, models) */
    bool affected() const { return allowed && glowing > 0; }
};
std::vector<SurfaceUse> surface_uses(const std::string& id);
/* The emission of texel (u, v) under slot s, as emissive.glsl computes it
 * (the entry's filters; the scope not tested): 1 when it glows. */
int emission_at(unsigned u, unsigned v, unsigned tpage, unsigned clut, int s, float rgb[3]);

/* Light texels integrated over a triangle's texture area (UV space, texel
 * centres): the summed emission (display light x the light weight) of the
 * texels that glow, the glowing share (the painted / mask amount counted),
 * and the triangle's texel count. `scope_ok(entry)` says whether an entry
 * applies to this polygon. Returns whether any texel of a light entry lies
 * under it (its shapes, before the per-texel filters). */
struct TriangleLight {
    float sum[3] = { 0, 0, 0 }; /* sum of emission x light weight */
    float amount = 0; /* sum of the glowing texels' amounts (0..1 each) */
    int texels = 0;
    bool candidate = false;
    float reach = 0, lift = 0; /* the largest of its light entries' light_reach, light_lift */
};
/* Of a light triangle's emission, what reaches its glow: the glowing
 * texels' mean emission x light weight x max(their share, LIGHT_MIN_SHARE). */
#define LIGHT_MIN_SHARE 0.25f
void light_rgb(const TriangleLight& t, float rgb[3]);

} // namespace emissive
#endif
