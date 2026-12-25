/* menu_row_draw.h: the scrollable row draw's note and the record that takes it. */
#include <assert.h>
#include <stdio.h>
#include "hud/menu_row_draw.h"

int main(void)
{
    pc_menu_row_draw d = { 0 };
    int theirs[2];
    /* the draw first in the row's range (its arrow, then the row): the arrow's items are the walk's */
    pc_menu_row_draw_note(&d, 7, 120, 121);
    assert(pc_menu_row_draw_take(&d, 7, 120, 140, theirs) && theirs[0] == 120 && theirs[1] == 121);
    /* taken once: the next record of the frame has none */
    assert(!pc_menu_row_draw_take(&d, 7, 120, 140, theirs));
    /* the draw after a count (the row's quantity drawn first, items 200 .. 203): the arrow inside the range still leaves */
    pc_menu_row_draw_note(&d, 7, 204, 205);
    assert(pc_menu_row_draw_take(&d, 7, 200, 230, theirs) && theirs[0] == 204 && theirs[1] == 205);
    /* a draw with no arrow (its own items from its first) leaves nothing */
    pc_menu_row_draw_note(&d, 7, 300, 300);
    assert(!pc_menu_row_draw_take(&d, 7, 300, 320, theirs) && theirs[0] == 0 && theirs[1] == 0);
    /* a note left by a frame whose record was never taken (the record returned early, or none was made): a later frame's record at the same item
     * indices takes nothing from it */
    pc_menu_row_draw_note(&d, 8, 120, 121);
    assert(!pc_menu_row_draw_take(&d, 9, 120, 140, theirs));
    /* a note outside the record's range (another site's row) is not this record's, and is used up all the same */
    pc_menu_row_draw_note(&d, 10, 50, 51);
    assert(!pc_menu_row_draw_take(&d, 10, 120, 140, theirs));
    assert(!pc_menu_row_draw_take(&d, 10, 40, 60, theirs));
    /* frame serial 0 (the first): a note is still told from none */
    pc_menu_row_draw d0 = { 0 };
    assert(!pc_menu_row_draw_take(&d0, 0, 0, 10, theirs));
    pc_menu_row_draw_note(&d0, 0, 0, 1);
    assert(pc_menu_row_draw_take(&d0, 0, 0, 10, theirs));
    puts("menu_row_draw: ok");
    return 0;
}
