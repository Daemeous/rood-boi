#pragma once
/* L1 / R1 page through a list whose menu gives them no other use: the cursor moves list_page_step rows a press
 * (project_settings.cpp; 0 off), stopping at the list's first and last rows. The menus move it by their own
 * one-row steps (so the rows scroll, the sound plays and the description follows as a D-pad move does); a
 * menu where L1 / R1 already switch something (the Items and Storage categories, Status' character, the
 * modern menus' tabs) never asks. */

#ifdef __cplusplus
extern "C" {
#endif

extern int pc_list_page_step;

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
