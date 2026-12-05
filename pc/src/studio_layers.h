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
#include "render.h"
#include "studio_brush.h"
#include "studio_locate.h"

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
    std::string palette; /* the palette's content key (emissive clut_key; empty when it has none) */
    std::vector<studio_brush::UvTri> tris; /* the model's triangles on the page (each once): Fill island */
};
/* What studio.cpp knows of the summoned model. */
struct ModelSource {
    std::string key, legacy; /* the content key (10 hex digits) and the legacy id (8, maybe empty) */
    std::vector<PageSource> pages;
    std::string palette_key;  /* a weapon shown alone: its one palette (content key), else empty: a stack is then for the model, whatever palette */
    std::string palette_name; /* what the picture calls that palette (a weapon's game material), else empty */
    std::vector<uint32_t> palette; /* layers.id_palette (0xrrggbb) */
    int undo_limit = 200;
    std::string label_shipped = "shipped", label_yours = "yours", label_revert = "Revert to shipped"; /* layers.labels: the panel's words for a stack that ships with the game's materials, one of the user's, and the button that drops a copy shadowing a shipped one */
    std::string tip_shipped = "A stack that ships with the game's materials. Editing it makes your own copy; the shipped one is never changed.";
    std::string tip_revert = "Removes your copy of this stack and opens the shipped one again.";
    float brush_size = 3, brush_hardness = 0.8f, brush_flow = 1; /* layers.brush in studio.json: a brush's start values */
    float brush_max_size = 64;                                   /* layers.brush.max_size: the size slider's end */
    float view_zoom_step = 1.2f, view_max_zoom = 48, view_grid_zoom = 8, view_split = 0.5f; /* layers.view: the texture view's wheel step, its zoom limit, the zoom from which texel lines show, the Split's share */
    bool view_split_below = true;                                /* layers.view.split_layout: Split puts the texture below the model ("below") or to its right ("right") */
    float view_split_min = 0.2f, view_split_max = 0.8f, view_fit = 0.92f;      /* layers.view.split_min / split_max / fit: the divider's range; the share of the picture area the used part of a page fills */
    float view_background[3] = { 0.12f, 0.12f, 0.14f };          /* layers.view.background */
    int view_backdrop = 0;                                       /* layers.view.backdrop: 0 dark, 1 light, 2 checker (what the area outside the model's textures shows); remembered per user */
    bool view_transparency = true;                               /* layers.view.transparency: transparent texels drawn as the checker (else as the backdrop); key T; remembered per user */
    float view_light[3] = { 0.8f, 0.8f, 0.82f };                 /* layers.view.background_light */
    float view_outside_shade = 0.8f;                             /* layers.view.outside_shade: the page's texels outside the model's textures are the backdrop times this */
    float view_checker_a[3] = { 0.47f, 0.47f, 0.49f }, view_checker_b[3] = { 0.33f, 0.33f, 0.35f }; /* layers.view.checker.a / b (0..255 in the file) */
    float view_checker_cell = 2, view_checker_min_px = 6;        /* layers.view.checker.cell_texels / min_cell_px: a cell's size in texels, never smaller than this on screen */
    float view_mask_alpha = 0.55f;                               /* layers.view.mask_alpha: the selected layer's mask over the texture */
    float screen_radius = 14, screen_max_radius = 120;           /* layers.brush.screen_radius / screen_max_radius: the Model view's brush, in pixels */
    int screen_samples = 2;                                      /* layers.brush.screen_samples: disc samples per pixel along an axis */
    float screen_spacing = 0.25f;                                /* layers.brush.screen_spacing: a model stroke's dabs, in radii apart */
    float view_id_grey[3] = { 110, 110, 110 };                   /* layers.view.id_grey (0..255): the ID colours view where no layer covers a texel */
    float view_mask_overlay = 0.5f;                              /* layers.view.mask_overlay_opacity: the Show mask tint's opacity over the model */
    float view_id_threshold = 0.5f;                              /* layers.view.id_threshold: the effective mask a layer needs to claim a texel in the ID colours view */
    std::string key_mask = "Q", key_brush = "B", key_eraser = "E", key_fill = "G", key_pointer = "V", key_smaller = "[", key_larger = "]", key_transparency = "X"; /* layers.keys: the tools' hotkeys */
    std::string key_rect = "U", key_line = "L", key_polygons = "W"; /* layers.keys: Rectangle, Line, the polygon overlay */
    int fill_tolerance = 0;                                      /* layers.fill.tolerance 0..255: how far a texel's value may be from the clicked one for Region fill */
    int fill_colour_tolerance = 0;                               /* layers.fill.colour_tolerance 0..255: how far a colour channel may be from the clicked texel's for Fill by Colour */
    bool fill_contiguous = false;                                /* layers.fill.contiguous: Fill by Colour starts with Contiguous on */
    float fill_preview_colour[3] = { 0, 0.9f, 1 };           /* layers.fill.preview: Fill by Colour's preview tint (colour 0..1), its alpha on the Texture view and on the model */
    float fill_preview_alpha = 0.6f, fill_preview_model_alpha = 0.6f;
    std::string fill_by = "region";                              /* layers.fill.by: the Fill tool's start choice (region, island or polygon) */
    bool shape_outline = false;                                  /* layers.shape.outline: Rectangle starts as an outline */
    bool polygons_on = false;                                    /* layers.view.polygons.on: the polygon overlay starts on */
    float polygons_colour[3] = { 1, 1, 1 };                      /* layers.view.polygons: the overlay's line colour (0..1), alpha, width in pixels, the pointer's polygon fill alpha */
    float polygons_alpha = 0.55f, polygons_width = 1, polygons_hover_alpha = 0.35f;
    float key_size_step = 1.25f;                                 /* layers.keys.size_step: the brush's size (or radius) times this per ] press, divided per [ */
    float sync_colour[3] = { 0.24f, 1, 0.47f };                  /* layers.sync: the synced hover marker (the texel on the other half, the brush's texels) */
    float sync_fill = 0.4f, sync_outline = 1;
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
/* rood-studio's model picture (window pixels x0, y0, x1, y1, the panels already left out; in Split the texture's half is left out here): with the brush
 * tool, left paints the mesh under the pointer (RPC paint_screen: the brush disc in pixels, occlusion-aware) and Alt+left orbits. Draws the brush
 * disc under the pointer and takes the stroke. Returns true while the left button is the brush's (the camera must not orbit on it); middle pan and
 * wheel stay the camera's. `pointer_free`: no panel is under the pointer. */
bool model_brush(float x0, float y0, float x1, float y1, bool pointer_free);
/* The part of the picture area x0,y0..x1,y1 the model is shown in (Model: all of it; Split: the top part, or the left with split_layout "right"; rect = x0, y0, x1, y1);
 * false in the Texture view. */
bool model_area(float x0, float y0, float x1, float y1, float rect[4]);
/* The part the texture view takes (Texture: all of it; Split: the bottom part, or the right); false in the Model view. */
bool texture_area(float x0, float y0, float x1, float y1, float rect[4]);
/* rood-studio, every frame after viewport and model_brush: the pointer's texel shown on the other half of Split (a model texel: outlined on the texture;
 * a texture texel: its places on the model, the locator's footprint marker), the brush's texels likewise, and the hover state of RPC `view`. Draws. */
void hover_sync(float x0, float y0, float x1, float y1, bool pointer_free);
/* rood-studio's tool hotkeys (layers.keys: brush, eraser, fill, pointer; smaller and larger change the brush); call when no text field has focus.
 * Ignored with Ctrl or Alt held. True when something changed. */
bool keys();
/* True once after an edit made through the panel or a stroke: the studio draws its picture again (the live maps changed). */
bool take_redraw();
/* rood-studio, every frame: the Model view's Show (ID colours, Channel) and Show mask as the renderer's display-only tint of the summoned model's
 * texels (emissive.h pc_tint_*): pushed when something it shows changed, taken away when the view is Lit with the mask off, the Texture view is up
 * or no stack is open. They are drawn by the renderer in the model's own frame (camera, pose, occlusion). */
void model_tint();

} // namespace studio_layers

/* studio.cpp: the summoned model as the newest picture drew it; false with the reason when there is none. */
std::vector<render_posed_triangle> studio_layers_bind_triangles(const std::string& key);
bool studio_layers_source(studio_layers::ModelSource* out, std::string* why);
/* studio.cpp: the texels of the summoned model under the screen disc (window pixel x, y; radius in pixels) in the newest picture, occlusion-aware
 * (studio_locate::texels_in_disc); false with the reason when there is no picture. `key`: the model's content key (only its meshes are painted). */
bool studio_layers_screen_texels(const std::string& key, float x, float y, float radius, float hardness, std::vector<studio_locate::DiscTexel>* out, std::string* why);
/* studio.cpp: the texel at each pixel of the newest picture's rectangle (studio_locate::raster_texels; made once per capture), `mesh_mask` the meshes of
 * the model with this content key; false when there is no picture. */
bool studio_layers_model_pixels(const std::string& key, int rect[4], unsigned* mesh_mask, const std::vector<studio_locate::PixelTexel>** out);
/* studio.cpp: the texel (page, palette, x, y) under window pixel (x, y) of the newest picture, when a mesh of the model with this content key is there. */
bool studio_layers_pick(const std::string& key, float x, float y, int* page, int* clut, int* tx, int* ty);
/* studio.cpp: marks texel (page, palette, x, y) on the model (the locator's footprints; `draw`: drawn over the picture) and returns the number of
 * places it lands on (*visible: the ones in view); page < 0 takes the mark away. */
int studio_layers_mark(int page, int clut, int x, int y, bool draw, int* visible);
/* studio.cpp: the newest capture's number (a cache made from it is stale when this moves). */
unsigned studio_layers_capture_serial();
/* studio.cpp: remembers one value of this user (the studio's overlay file, with the other values kept) and puts it in the running config. */
void studio_layers_user_set(const std::string& path, double value);
void studio_layers_user_set_text(const std::string& path, const std::string& value);
/* Whether some model of the disc has this content key (the key's stack is "placed"). */
bool studio_layers_key_known(const std::string& key);
/* studio.cpp: the summoned model's content key and the one palette its picture uses (its content key; empty when it has none or several), cheap
 * (made once per picture), and layers.autoload; false while there is no picture of a model. */
bool studio_layers_summoned_key(std::string* key, std::string* palette, bool* autoload);
