/* A scrollable menu row's draw (58EC.c _renderScrollableRow) and the record that holds the row (hud_bridge.c publish_menu_row). Before the row's own
 * items the draw puts the end row's scroll arrow, which is the list's: linked at its own ordering table slot, two before the row's (over the
 * heading), not with the row. The draw notes where it began and where the row's own items begin; the next record taken (whatever it then does)
 * leaves the items between to the walk when they lie inside its range, wherever (a count or a page number may be drawn before them), and only in
 * the frame they were drawn in. */
#ifndef PC_MENU_ROW_DRAW_H
#define PC_MENU_ROW_DRAW_H

typedef struct {
    unsigned serial; /* the frame's serial + 1; 0: none */
    int first, own;
} pc_menu_row_draw;

static inline void pc_menu_row_draw_note(pc_menu_row_draw* d, unsigned serial, int first, int own)
{
    d->serial = serial + 1, d->first = first, d->own = own;
}
/* The note, taken by a record of items [first, end) in frame `serial`: 1 and `theirs` (first, end) the items it leaves to the walk; 0 with none. */
static inline int pc_menu_row_draw_take(pc_menu_row_draw* d, unsigned serial, int first, int end, int theirs[2])
{
    const int inside = d->serial == serial + 1 && d->first >= first && d->own > d->first && d->own < end;
    theirs[0] = inside ? d->first : 0, theirs[1] = inside ? d->own : 0;
    d->serial = 0;
    return inside;
}
#endif
