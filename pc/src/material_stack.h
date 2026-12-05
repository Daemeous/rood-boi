// The material layer stack (pc/docs/plans/2026-11-29-material-layers-design.md): a model's layers of masks that carry
// material values, and their evaluation over the game's own maps. Pure data and arithmetic: no renderer, no game, no
// dependencies on the game, so ctest covers it (pc/tests/material_stack_test.cpp).
//
// Values are 0..1 (the 8-bit map / 255). Evaluation per texel and attribute starts from the game layer's value and goes
// up the stack; a layer that sets the attribute moves the value by `coverage x (blend(below, value) - below)`, where
// coverage is the layer's effective mask times its opacity. Height's Add and Subtract act on the offset from flat
// (128); every other mode, and every other attribute, on the 0..1 value.
#ifndef ROOD_MATERIAL_STACK_H
#define ROOD_MATERIAL_STACK_H
#include <stdint.h>
#include <memory>

#include "light_prefabs.h"
#include <string>
#include <vector>

namespace mstack {

enum class Attr { roughness, metal, height, emissive };
constexpr int ATTRS = 4;
enum class Blend { normal, add, subtract, multiply, screen, max, min };
/* How a layer's mask relates to the mask of the layer directly below it. clip and intersect are the same arithmetic here
 * (own x below); the names are kept apart in the file for masks that carry no values. */
enum class MaskMode { own, clip, subtract, intersect };

/* 8-bit, row-major. Three bytes per texel for an RGB plane. */
struct Plane {
    int w = 0, h = 0;
    std::vector<uint8_t> v;
};

/* One attribute of a layer: unset (the layer leaves it alone), a flat value, or the flat value with painted texels
 * (`touched` 255 where `value` is painted; the other texels use `flat`). Per page. */
struct AttrState {
    bool set = false;
    float flat = 0;
    /* Variation by the page's texture: where `ranged`, the layer's `vary` and `noise` move a flat texel (a painted one stays as painted)
     * inside lo..hi. `dir` +1: a bright texel goes to hi, a dark one to lo; -1: the other way round. See Layer::vary. */
    bool ranged = false;
    float lo = 0, hi = 0, dir = 1;
    std::vector<Plane> value, touched;
};

enum class MaskHeight { none, height, inverse };
struct GeneratedSource {
    std::shared_ptr<const std::vector<Plane>> planes;
    Blend blend = Blend::multiply;
    float weight = 1;
    MaskHeight height = MaskHeight::none;

    bool operator==(const GeneratedSource& other) const
    {
        return planes == other.planes && blend == other.blend && weight == other.weight && height == other.height;
    }
};

struct Layer {
    std::string name;
    uint32_t id_colour = 0; /* 0xrrggbb */
    bool visible = true;
    float opacity = 1;
    Blend blend = Blend::normal;
    MaskMode mask_mode = MaskMode::own;
    std::vector<Plane> mask; /* per page, 0..255 coverage; a missing page plane is no coverage */
    prefab::Json mask_source; /* Null, one recipe, or an ordered array of recipes. */
    std::vector<GeneratedSource> generated_sources; /* Populated when all sources are ready. Planes are shared with undo snapshots. */
    AttrState attr[ATTRS];
    float emissive_rgb[3] = { 1, 1, 1 }; /* the glow colour, one per layer */
    /* "Vary by texture", for the attributes with a range: `vary` 0..1 is how far the flat texels follow the texture's brightness
     * (value = flat + (lerp(lo, hi, brightness) - flat) x vary; 0 is the flat value, as layers always were); `noise` 0..1 adds a
     * per-texel hash of +-noise x (hi - lo) / 2, the same every time (the page's texture key and the texel's place seed it). */
    float vary = 0, noise = 0;
    /* Material detail (pc/docs/plans/2026-12-04-material-detail.md): the name of the detail binding this layer carries (from its preset;
     * "" none) and its id, which the studio looks up in the bindings' data before evaluating (0: none; not in the stack file). A layer
     * with a binding gives its coverage to Result::detail where it is the strongest detail layer. */
    std::string detail;
    int detail_id = 0;
};

/* A texture page of the model and the game layer's maps on it, snapshotted when the stack was made. */
struct Page {
    std::string label, texture_key; /* label: m<model key>_p<page>_c<clut>, as the export names it */
    int w = 0, h = 0;
    Plane base[ATTRS];
    Plane base_emissive_rgb; /* 3 bytes per texel */
    /* The texture's brightness for Vary by texture, 0..255 stretched so the page's darkest twentieth of texels is about 0 and its brightest about
     * 255 (made by the studio from the game's texture, not part of the stack file); empty: every texel is a middle one. */
    Plane luma;
};

struct Stack {
    std::string model_key, model_legacy;
    std::string palette_key; /* empty: the stack is for every palette of the model (the files made before palettes); else the content key of the one palette it is for */
    std::vector<Page> pages;
    std::vector<Layer> layers; /* bottom to top, above the game layer */
};

struct Rect {
    int x, y, w, h;
};

struct Result {
    Plane attr[ATTRS];
    Plane emissive_rgb;
    /* Material detail: per texel the binding id of the strongest visible layer that has one (0 none) and that layer's coverage x 255.
     * Where a visible layer above sets roughness or metal without a binding, it takes its coverage off this one's (a plain oxide over a
     * polished blade removes the detail under it). Two detail layers are never blended: the one with the larger coverage wins, a tie
     * goes to the higher layer. Neither plane is touched by the attribute arithmetic. */
    Plane detail, detail_cover;
};

/* The stack's maps for a page. */
Result evaluate(const Stack& s, int page);
/* Re-evaluate only `r` (clipped to the page) into `inout`, which holds a result of the same page (a plane of the
 * wrong size is first filled from the game layer). */
void evaluate_rect(const Stack& s, int page, Rect r, Result& inout);
/* A layer's mask at a texel after the mask modes, 0..1, not including opacity or visibility of this layer: a layer
 * below a visible Subtract layer is cut by it; a Subtract layer itself is 0. */
float effective_mask(const Stack& s, int layer, int page, int x, int y);
/* Generated coverage before painted mask coverage, using the layer's own height. */
uint8_t generated_coverage(const Layer& layer, const Page& pg, int page, int x, int y);
float blend_mask_source(Blend mode, float below, float value, float weight);
/* One blend, result clamped to 0..1. */
float blend(Blend b, Attr a, float below, float value);

/* ---- the stack file (material_stack_io.cpp) ---- */

/* <stacks root>/<stack id>/ ; the root is ROOD_PAINT_STACKS, else pc/user/paint/stacks. The stack id is the model key, and for a stack for
 * one palette "<model key>-c<palette key>" (stack_id). */
std::string stack_dir(const std::string& id);
std::string stack_id(const std::string& model_key, const std::string& palette_key);
/* Shipped stacks: <ROOD_SHIPPED_STACKS, else $ROOD_MATERIALS_SHIPPED or pc/assets/materials, then /stacks>/<stack id>/, the same files as a user stack (pc/tools/weapon_materials.py ship writes them).
 * load() reads the user's stack when there is one, else the shipped one; save() only ever writes the user's (stack_dir): editing a shipped stack makes a user copy. */
std::string shipped_stack_dir(const std::string& id);
enum class Origin { None, Shipped, Yours, YoursOverShipped };
Origin stack_origin(const std::string& id);
/* Removes the user's copy of a stack that has a shipped one (the shipped stack opens again); false (and `error`) when there is none to go back to. */
bool revert_to_shipped(const std::string& id, std::string* error);
/* stack.json (format 2; format 1, the stacks made before Vary by texture, loads with no variation) and one PNG per plane. Every file is written under a .tmp name first and renamed into place
 * after all of them were written, stack.json last: a failed save leaves the previous stack as it was. */
bool save(const Stack& s, std::string* error);
bool load(const std::string& id, Stack* out, std::string* error);
/* The stack ids that have a stack.json, the user's and (with_shipped) the shipped ones, sorted. */
std::vector<std::string> list_stacks(bool with_shipped = true);

/* Names in the file. */
const char* blend_name(Blend b);
const char* mask_mode_name(MaskMode m);
bool blend_from_name(const std::string& name, Blend* out);
bool mask_mode_from_name(const std::string& name, MaskMode* out);
const char* attr_name(Attr a);

} // namespace mstack
#endif
