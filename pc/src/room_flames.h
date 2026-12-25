/* Candle and torch flames on their wicks (room_flames.c).
 *
 * The game draws each flame as a camera-facing room group (flag 0x400): one textured quad in the view's plane around the
 * group's position. The data places that position up to a few units beside the wick and the quad off its position, and
 * the flame picture is a small spot inside the quad; at the PS1's resolution that was a pixel or two, at a native one it is
 * a flame floating beside its candle. When a room loads, each flame group's wick is found in the room's own geometry (the
 * top of the small candle object under it, attached as the fixture scan attaches a fixture's body) and the bright centre of
 * its picture is found in the texture; room_native.c then draws the quad facing the render camera with that centre over
 * the wick. A flame with no candle under it keeps its place.
 *
 * Corrections per room and group (pc/assets/fixtures/flame_anchors.txt; ROOD_FLAME_ANCHORS names another file), for a
 * flame the search gets wrong:
 *     <zone> <room> <group> wick <x> <y> <z>     the wick's top, world units
 *     <zone> <room> <group> keep                 the game's place (no wick)
 * RPC flames lists the room's flames and edits these (dev_rpc.c). */
#ifndef ROOD_ROOM_FLAMES_H
#define ROOD_ROOM_FLAMES_H
#ifdef __cplusplus
extern "C" {
#endif

/* The current room's data, each frame its native list begins (room_native.c): finds the wicks when the room is new, and
 * the pictures' bright centres once the textures hold them. `camera`: the render camera's rotation (world -> view, GTE
 * scales kept) and translation. */
void pc_room_flames_frame(const void* data, const float camera[3][3], const float translation[3]);
/* Group `index` of the current room (flag 0x400), its game view matrix `view` (libgte MATRIX layout): its model -> world
 * transform with the flame over its wick, facing the render camera. 0 when the room's flames are not known (the caller
 * keeps its own). */
int pc_room_flame_transform(const void* data, unsigned index, const void* view, float rotation[3][3], float translation[3]);
/* RPC flames: the room's flames as JSON (index, pivot, wick, source, bright centre, drawn centre, both in the render
 * camera's view); length written or -1. */
int pc_room_flames_json(char* out, int size);
/* The wick search at a position (world) in the current room, as for a flame there: 1 with `wick` set, 0 none, -1 no
 * room (RPC flames search). */
int pc_room_flames_search(const float at[3], float wick[3]);
/* RPC flames edits: group `index` of the current room gets wick `wick` (keep 0), or keeps its place (keep 1), or its
 * correction is removed (keep -1). 0 when there is no room. */
int pc_room_flames_set(int index, const float* wick, int keep);
/* Write the corrections file; 0 on failure (`message` says why). */
int pc_room_flames_save(char* message, int size);

#ifdef __cplusplus
}
#endif
#endif
