// The material layer stack in the studio (pc/docs/plans/2026-11-29-material-layers-design.md): the RPC `studio {action: "layers"}`, the
// live preview and the autosave. The stack itself is material_stack.h; this file is the studio's side of it: it reads the summoned
// model's pages and textures from studio.cpp (ModelSource), keeps the open stack, and pushes each edit's evaluated maps into the
// materials' in-memory layer (materials::set_live), so the lit picture shows them at once. Nothing is written to the user's maps
// until a bake.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

#include "light_prefabs.h"
#include "studio_brush.h"

namespace studio_layers {

/* One texture of a page: its content key and the box it occupies in the 256 x 256 page (u0, v0, u1, v1, both ends inside). */
struct Slice {
    std::string key;
    int box[4];
    unsigned tpage = 0; /* the use's texture page word (what the game's texture readers take with the CLUT and the box) */
};
/* A page and palette the model samples, and the textures that lie on it. */
struct PageSource {
    int page, clut;
    std::vector<Slice> slices;
    std::vector<studio_brush::UvTri> tris; /* the model's triangles on the page (each once): Fill island */
};
/* What studio.cpp knows of the summoned model. */
struct ModelSource {
    std::string key, legacy; /* the content key (10 hex digits) and the legacy id (8, maybe empty) */
    std::vector<PageSource> pages;
    std::vector<uint32_t> palette; /* layers.id_palette (0xrrggbb) */
    int undo_limit = 200;
    float brush_size = 3, brush_hardness = 0.8f, brush_flow = 1; /* layers.brush in studio.json: a brush's start values */
    float brush_max_size = 64;                                   /* layers.brush.max_size: the size slider's end */
    float view_zoom_step = 1.2f, view_max_zoom = 48, view_grid_zoom = 8, view_split = 0.5f; /* layers.view: the texture view's wheel step, its zoom limit, the zoom from which texel lines show, the Split's share */
    float view_background[3] = { 0.12f, 0.12f, 0.14f };          /* layers.view.background */
    float view_mask_alpha = 0.55f;                               /* layers.view.mask_alpha: the selected layer's mask over the texture */
    int panel_rows = 6;                                          /* layers.panel.list_rows: the layer list's height in rows */
};

/* RPC `studio {action: "layers", op, ...}`: returns "" and a JSON fragment for the reply (`,"layers":{...}` and the like), or the
 * reason it failed. */
std::string rpc(const prefab::Json& params, std::string* result);
/* Undoes (redo: redoes) the latest edit of the open stack, autosaves, and names the edit in *label; "" or the reason there was nothing to do.
 * rood-studio's Ctrl+Z / Ctrl+Y and RPC op undo / redo. The editor shell's undo (editor_undo.h) is snapshots of a room's lights and settings
 * with no hook for another owner's commands, so the layers keep their own history (limit: layers.undo_limit in studio.json). */
std::string step(bool redo, std::string* label);


/* The layers panel (Dear ImGui), below the studio's controls: view and brush bar (`paint_tools`: rood-studio has a viewport to paint in), the
 * layers, the selected layer's properties. Both rood-studio's screen and the in-game studio's window call it. */
void panel(bool paint_tools);
/* rood-studio's picture area (window pixels x0, y0, x1, y1, the panels already left out): draws the texture view (Texture; Split on its right
 * half) and takes the pointer there: left paints when a paint tool is active, middle pans, the wheel zooms. Returns true when the pointer
 * is the texture view's (the model's camera must not move). `pointer_free`: no panel is under the pointer. */
bool viewport(float x0, float y0, float x1, float y1, bool pointer_free);
/* Split view: where the texture starts across the picture area x0..x1 (the model is shown in the part to its left); false in the other views. */
bool split_start(float x0, float x1, float* texture_x0);
/* True once after an edit made through the panel or a stroke: the studio draws its picture again (the live maps changed). */
bool take_redraw();

} // namespace studio_layers

/* studio.cpp: the summoned model as the newest picture drew it; false with the reason when there is none. */
bool studio_layers_source(studio_layers::ModelSource* out, std::string* why);
/* Whether some model of the disc has this content key (the key's stack is "placed"). */
bool studio_layers_key_known(const std::string& key);
