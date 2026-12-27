#ifndef ROOD_RENDER_STATE_H
#define ROOD_RENDER_STATE_H
#include <stdint.h>

/* The renderer's list ids (render.c render_list_begin). They are not the game's state: how many lists a frame begins depends on the
 * renderer and on presentation settings (seeing Ashley through walls begins a list more), so nothing renderer-dependent is saved.
 * An id is the game frame's number (pc_render_ids_frame_begin, called by draw_items.c pc_frame_begin for every presenter: the same
 * whichever draws) and the list's place in that frame: frame << 7 | (1 .. 127). The frame's draw items (saved) carry the ids, and a
 * rewind replays them alike, since the frame number is saved and the place starts again each frame. Host storage, so an engine
 * reload leaves it alone. */
#define PC_RENDER_LIST_PLACES 128 /* (a frame's lists: 1 .. 127; ids are 24 bits) */
void pc_render_ids_frame_begin(void);
uint32_t pc_render_list_id_take(void); /* the next list id of this frame; 0 when the frame has begun every list it can (logged) */
int pc_render_list_id_this_frame(uint32_t id); /* whether `id` is one this game frame handed out */
unsigned pc_render_lists_begun(void); /* the lists begun since start (render_stats lists_begun) */
#endif
