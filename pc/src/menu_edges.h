/* Classic menu pieces hold the edge they hold in 4:3 (always, at any aspect).
 *
 * In 4:3 every piece of a classic menu is pinned to a screen edge: a row of the right-hand column ends at the screen's right
 * edge, the pointing hand sits beside it, the HP strip and the information box start at the left. In 16:9 the game's 2D is
 * compressed about the screen's centre and the bars that touch an edge are stretched out to the new one, so the text and the
 * counts of a row end up stranded in the middle of the stretched bar. Each piece is scaled about the edge
 * it holds instead (PC_LAYER_MENU_LEFT / PC_LAYER_MENU_RIGHT), so it keeps its distance to that edge and a
 * panel and the rows that belong to it move together.
 *
 * Which edge a piece holds is placement DATA, read by the game's own drawing (view layers) and by the classic
 * look in Lua (rood.classic: `edge` of a row's record) alike, so the two draw the same place. For a row it
 * is the rule below on the row's resting extent in 4:3 pixels; a presenter (T2) reads the same function.
 *
 * Pure: no game headers, so the Lua binding (C++) includes it too. */
#ifndef ROOD_MENU_EDGES_H
#define ROOD_MENU_EDGES_H
#include "view.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Classic file and option records retain their original edge codes. */
static inline int pc_classic_edge_code(pc_view_layer layer)
{
    if (layer == PC_LAYER_MENU_LEFT)
        return 1;
    if (layer == PC_LAYER_MENU_RIGHT)
        return 2;
    return 0;
}

/* The rule's numbers (4:3 pixels of the 320 wide screen): a piece within `hold` of an edge holds it; one within `hold` of both
 * spans the screen and stays the game's (a bar stretched to the view's edges); a piece in between holds the nearer edge unless
 * the two distances differ by no more than `centre` (a centred piece stays the game's: centre-compressed). */
typedef struct {
    int screen; /* the 4:3 screen's width */
    int hold;
    int centre;
} pc_menu_edge_rule;
static const pc_menu_edge_rule pc_menu_edge_rule_data = { PC_VIEW_BASE_W, 20, 24 };

/* The edge a piece spanning x0 .. x1 (4:3 pixels, at its resting place) holds. */
static inline pc_view_layer pc_menu_edge_of(int x0, int x1)
{
    const pc_menu_edge_rule* r = &pc_menu_edge_rule_data;
    int left = x0, right = r->screen - x1, gap = left > right ? left - right : right - left;
    if (left <= r->hold && right <= r->hold)
        return PC_LAYER_DEFAULT;
    if (right <= r->hold)
        return PC_LAYER_MENU_RIGHT;
    if (left <= r->hold)
        return PC_LAYER_MENU_LEFT;
    if (gap <= r->centre)
        return PC_LAYER_DEFAULT;
    return left < right ? PC_LAYER_MENU_LEFT : PC_LAYER_MENU_RIGHT;
}

/* The edge a menu row (vs_battle_menuItem_t: state, x, w, targetPosition0) holds. `rested` is the edge the row held when it last
 * rested (0 when it never has): a row sliding out keeps the place it left, a row sliding in is placed by where it is going. */
static inline pc_view_layer pc_menu_row_edge_of(int state, int x, int w, int target, pc_view_layer rested)
{
    if (state == 5 && rested)
        return rested;
    if (state == 2 || state == 4)
        x = target;
    return pc_menu_edge_of(x, x + w);
}

/* The edge a panel of MENU7's file menu holds (260.c; the title's copy of it, 22C.c: the same rule), from its place and size at the moment:
 * a file's panel (slot 0 .. 4) carries its picture 64 pixels before it, so the panel and its picture span the screen (the game's
 * own, stretched); the card and command bars (slot 255) slide in from the right edge and end at it (right), the Yes / No bars from
 * the left (left). Their x runs from off the screen to rest, which does not change the edge. */
static inline pc_view_layer pc_menu_file_element_edge(int slot, int x, int w)
{
    return pc_menu_edge_of(slot < 200 ? x - 64 : x, x + w); /* (a file row: below the list's length; the bars are 255) */
}

/* The edge of the row with this id (a copy of its record: pc/src/classic/classic_hook.h); remembers where it rests
 * (58EC.c). */
pc_view_layer pc_menu_row_edge(int id, const void* item);
/* What is drawn on a list's end row besides the row (items `first` to `end`: the Option pages' values) fades as the row does
 * (menu_end_fade; 58EC.c). */
void pc_menu_row_end_fade(const void* item, int first, int end);
/* The edge the hand at (x, y) holds: that of the row it points at, else the extent rule. */
pc_view_layer pc_menu_cursor_edge(int x, int y);
/* The edge the hands drawn from now on hold (PC_LAYER_MENU_*), until 0: for a hand that points at no row (58EC.c). */
void pc_menu_cursor_hold(pc_view_layer layer);

#ifdef __cplusplus
}
#endif
#endif
