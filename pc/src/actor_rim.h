#pragma once
/* The game's rim light on a character, drawn natively (pc/docs/Native_Rendering.md "Rim light").
 *
 * The game lights a character's edge by drawing its body a second time (vs_battle_setActorEdgeHighlight:
 * companionSlot 1): the copy is moved a few world units (companionState x, y, z), sorted behind the body
 * (otDepth) and drawn flat in companionColor (texel x colour / 128), so a sliver of it shows past the body's
 * outline on the offset's side. The status screen's figure always has one (white, 2, -2, 2), and event
 * scripts give one to characters in cutscenes (opcode 0x3E). Drawn as a mesh at the window's resolution the
 * copy is a second, brighter body behind the first, a crisp band past the outline (a "ghost head" around a head).
 *
 * Here the copy is never drawn. The body's draw carries the rim's colour and offset (pc_actor_rim_begin /
 * pc_actor_rim_take, actor_prepare.c to actor_native.c); the native pass tags the body's pixels with the rim's slot
 * (pc_actor_rim_slot: the albedo target's alpha) and the present pass (scaled.frag actor_rim) lights a tagged pixel
 * where the copy, moved by the offset from that point, would have shown: where what the picture holds at the moved
 * point is not this body and is no nearer than it. That is the copy's sliver, drawn inside the body's outline
 * instead of past it (the outline stays the body's own), as wide as the offset looks from the camera (scaled with the
 * resolution), in texel x colour / 128 as the copy was. Its look is tunable: settings actor_rim_*, RPC actor_rim,
 * the dev overlay's Rim light panel. */
#ifdef __cplusplus
extern "C" {
#endif

/* Look (settings actor_rim_strength, _width, _softness): how much of the copy's colour the band takes (1 the
 * copy's own), its width as a share of the copy's (the offset as the camera sees it; under a game pixel, a pixel's
 * band at that share, as the PS1's whole-pixel sliver; scaled with the resolution), and how soft its inner edge is (a share of the width it
 * fades over; 0 hard). */
extern float pc_actor_rim_strength, pc_actor_rim_width, pc_actor_rim_softness;

/* The rims a picture may hold at once (the slots' tags: 1..PC_ACTOR_RIM_SLOTS). */
#define PC_ACTOR_RIM_SLOTS 8

/* actor_prepare.c: the body of `actor` is about to be drawn (NULL: the draw is over), with its rim (`rim`: companionSlot
 * 1) in companionColor `color` (r, g, b), moved by companionState `offset` (x, y, z world units, otDepth). */
void pc_actor_rim_begin(const void* actor, int rim, const unsigned char color[3], const signed char offset[4]);
/* actor_native.c: this body draw's rim for the native instance (render_instance.rim, rim_offset): 1 with one. */
int pc_actor_rim_take(float color[4], float offset[4]);
/* The renderer's: the slot (tag 1..PC_ACTOR_RIM_SLOTS, 0 none free) of an instance's rim (render_instance.rim,
 * rim_offset), with its offset in the camera's view space (`view`: the offset through the instance's camera), kept
 * for the present pass. One slot per colour and offset; a slot unused for a while is taken again. */
int pc_actor_rim_slot(const float color[4], const float offset[4], const float view[3]);
/* The present pass's: per slot, [0] the colour (texel x colour / 128: rgb), w 1 in use; [1] the view-space offset
 * (xyz); and the look (strength, softness, width). */
void pc_actor_rim_slots(float slots[PC_ACTOR_RIM_SLOTS][2][4], float look[4]);

/* Settings and RPC (project_settings.cpp, dev_rpc.c). */
int pc_actor_rim_setting(const char* key, const char* value);
const char* pc_actor_rim_key(int index);
void pc_actor_rim_settings_write(void* file);
/* {"actor_rim_strength": ..., ..., "bodies": [{"slot", "draws", "rim", "color", "offset"}], "slots": [{"tag", "color",
 * "offset", "view"}]}: the tunables, the last game frame's character body draws (draws: how many times the body was
 * drawn in the frame) and the renderer's rim slots (as last drawn). */
int pc_actor_rim_json(char* out, int size);
#ifdef __cplusplus
}
#endif
