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

namespace studio_layers {

/* One texture of a page: its content key and the box it occupies in the 256 x 256 page (u0, v0, u1, v1, both ends inside). */
struct Slice {
    std::string key;
    int box[4];
};
/* A page and palette the model samples, and the textures that lie on it. */
struct PageSource {
    int page, clut;
    std::vector<Slice> slices;
};
/* What studio.cpp knows of the summoned model. */
struct ModelSource {
    std::string key, legacy; /* the content key (10 hex digits) and the legacy id (8, maybe empty) */
    std::vector<PageSource> pages;
    std::vector<uint32_t> palette; /* layers.id_palette (0xrrggbb) */
    int undo_limit = 200;
};

/* RPC `studio {action: "layers", op, ...}`: returns "" and a JSON fragment for the reply (`,"layers":{...}` and the like), or the
 * reason it failed. */
std::string rpc(const prefab::Json& params, std::string* result);
/* Undoes (redo: redoes) the latest edit of the open stack, autosaves, and names the edit in *label; "" or the reason there was nothing to do.
 * rood-studio's Ctrl+Z / Ctrl+Y and RPC op undo / redo. The editor shell's undo (editor_undo.h) is snapshots of a room's lights and settings
 * with no hook for another owner's commands, so the layers keep their own history (limit: layers.undo_limit in studio.json). */
std::string step(bool redo, std::string* label);

} // namespace studio_layers

/* studio.cpp: the summoned model as the newest picture drew it; false with the reason when there is none. */
bool studio_layers_source(studio_layers::ModelSource* out, std::string* why);
/* Whether some model of the disc has this content key (the key's stack is "placed"). */
bool studio_layers_key_known(const std::string& key);
