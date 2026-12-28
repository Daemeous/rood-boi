#pragma once
/* L1 / R1 page through a list: the cursor moves list_page_step rows a press (project_settings.cpp; 0 off),
 * stopping at the list's first and last rows. The menus move it by their own one-row steps (so the rows scroll,
 * the sound plays and the description follows as a D-pad move does). An item list whose menu switches its
 * category with L1 / R1 (the classic Items and Storage lists, the bag in the loot's Organize, the modern Container)
 * switches it with L2 / R2 instead while paging is on (PC_LIST_SWITCH_*), and L1 / R1 page it; with paging off it
 * is the original's. A menu whose L1 / R1 switch something that is not an item list's category (Status' character,
 * an item's details, the modern menus' tabs) never pages. */

#ifdef __cplusplus
extern "C" {
#endif

extern int pc_list_page_step;

/* The buttons (pad_input.h PAD_*) that switch an item list's category: L2 / R2 while paging is on, else L1 / R1. */
#define PC_LIST_SWITCH_PREV (pc_list_page_step > 0 ? PAD_L2 : PAD_L1)
#define PC_LIST_SWITCH_NEXT (pc_list_page_step > 0 ? PAD_R2 : PAD_R1)

/* The row the cursor goes to from `row` of `count` rows for `dir` (-1 L1, +1 R1, 0 neither or both). */
static inline int pc_list_page_target(int row, int count, int dir)
{
    int step = pc_list_page_step > 0 ? pc_list_page_step : 0;
    int to = row + dir * step;
    if (step == 0 || dir == 0 || count <= 0)
        return row;
    if (to > count - 1)
        to = count - 1;
    if (to < 0)
        to = 0;
    return to;
}

#ifdef __cplusplus
}
#endif
