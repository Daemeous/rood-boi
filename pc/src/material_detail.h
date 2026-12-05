// Material detail (pc/docs/plans/2026-12-04-material-detail.md): TextureCan normal and roughness detail on top of the game's own
// material. The bindings (which set, how strong, how big, which way) are data (pc/assets/materials/material-detail.json, the user's
// material-detail.json over it); the tiles are derived into an external cache by pc/tools/texturecan_import.py derive and are never in
// the repository. This module reads both, answers the stack and studio (binding ids by name) and gives the Vulkan native draw its
// table and tile atlas. Off, or no tile in the cache: the draw reads nothing new and the frame is the one without it.
#ifndef ROOD_MATERIAL_DETAIL_H
#define ROOD_MATERIAL_DETAIL_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
/* Settings (lighting quality keys material_detail, material_detail_strength, ..._roughness, ..._fade_start, ..._fade_end,
 * ..._distance_near, ..._distance_far; the dev tools' Lighting panel and RPC lighting). A negative value is "the data's": the first
 * frame replaces it with the file's default, so the key then reads as a real value. material_detail: 1 on (default from the data),
 * 0 off. */
extern int pc_material_detail;
extern float pc_material_detail_strength, pc_material_detail_roughness, pc_material_detail_fade_start, pc_material_detail_fade_end,
    pc_material_detail_distance_near, pc_material_detail_distance_far;
/* Nonzero when the draw has detail to show: the switch is on and at least one binding has its tile. Refreshes the data (the file,
 * the cache, the settings) when any of them changed. */
int pc_material_detail_active(void);
/* The draw's uniforms: [0] 1, [1] fade_start, [2] fade_end (tile texels per pixel), [3] 0, [4] distance_near, [5] distance_far (view
 * units; far 0: no envelope), [6], [7] 0. */
void pc_material_detail_uniforms(float out[8]);
/* The bindings' table, `count` entries (the highest binding id + 1) of 8 floats: [0] slope gain, [1] roughness gain (the tile's
 * decoded -1..1 to a slope and a roughness change, the strength targets and the global multipliers in), [2] roughness min, [3] max,
 * [4] the tile's first row in the atlas, [5] tile repeats per object unit, [6] the axis the tile's V follows (0..2), [7] 1. An entry of
 * all 0 is no detail (id 0, a binding without its tile). */
const float* pc_material_detail_table(int* count);
/* The atlas (RGBA8, 256 wide, 256 rows per set); nonzero when it changed since the last call. */
int pc_material_detail_tiles(const uint8_t** rgba, int* rows);
/* The state for the status line and tests: JSON text in a static buffer. */
const char* pc_material_detail_status(void);
#ifdef __cplusplus
}

#include <string>
#include <vector>
namespace detail {
struct Binding {
    int id = 0; /* 1..255, never renumbered: what a baked `detail` map stores */
    std::string name;
    int set = 0; /* the TextureCan asset id */
    float slope_rms = 0, roughness_std = 0, max_gain = 100, roughness_min = 0, roughness_max = 1, tile_units = 128;
    int along = 1; /* 0 x, 1 y, 2 z */
    bool has_tile = false; /* the cache has the set's tile */
};
/* The bindings in id order (reloads when the data changed). */
const std::vector<Binding>& bindings();
/* A binding's id by name; 0 when there is none. */
int binding_id(const std::string& name);
const Binding* binding_by_id(int id);
/* Forget what was read: the file, the cache's tiles. */
void reload();
/* The cache root (ROOD_TEXTURECAN_CACHE, else $XDG_CACHE_HOME/rood-boi/texturecan, else ~/.cache/...), and the derived tile of a set
 * (empty when it has none). */
std::string cache_root();
} // namespace detail
#endif
#endif
