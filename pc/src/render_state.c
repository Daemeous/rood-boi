#include "render_state.h"
#include "snapshot.h"
#include <stdio.h>

/* Explicit host unit (render_state.h). The game frame's number is saved state, and the same whichever renderer draws: it counts the
 * frames draw_items.c begins. The place in the frame and the count are the renderer's, in host memory. */
static uint32_t list_frame PC_SAVED_STATE = 0;
static uint32_t list_place, lists_begun, refused_frame = UINT32_MAX;

void pc_render_ids_frame_begin(void)
{
    list_frame = (list_frame + 1) & ((1u << 17) - 1);
    list_place = 0;
}
uint32_t pc_render_list_id_take(void)
{
    if (list_place + 1 >= PC_RENDER_LIST_PLACES) {
        if (refused_frame != list_frame)
            fprintf(stderr, "[render] a game frame began %d lists: no more ids this frame (render_state.h)\n", PC_RENDER_LIST_PLACES - 1);
        refused_frame = list_frame;
        return 0;
    }
    ++lists_begun;
    return list_frame << 7 | ++list_place;
}
int pc_render_list_id_this_frame(uint32_t id) { return id && id >> 7 == list_frame && (id & (PC_RENDER_LIST_PLACES - 1)) <= list_place; }
unsigned pc_render_lists_begun(void) { return lists_begun; }
