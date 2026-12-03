/* Classic menu pieces hold the edge they hold in 4:3 (setting menu_edges, default on).
 *
 * In 4:3 every piece of a classic menu is pinned to a screen edge: a row of the right-hand column ends at the screen's right
 * edge, the pointing hand sits beside it, the HP strip and the information box start at the left. In 16:9 the game's 2D is
 * compressed about the screen's centre and the bars that touch an edge are stretched out to the new one, so the text and the
 * counts of a row end up stranded in the middle of the stretched bar. With menu_edges each piece is scaled about the edge
 * it holds instead (widescreen.h PC_ANCHOR_LEFT_EDGE / PC_ANCHOR_RIGHT_EDGE), so it keeps its distance to that edge and a
 * panel and the rows that belong to it move together.
 *
 * Which edge a piece holds is placement DATA, read by the game's own drawing (PC_MENU_EDGE, widescreen.h) and by the classic
 * look in Lua (rood.classic: look.menu_edges, `edge` of a row's record) alike, so the two draw the same place. For a row it
 * is the rule below on the row's resting extent in 4:3 pixels; a presenter (T2) reads the same function.
 *
 * Pure: no game headers, so the Lua binding (C++) includes it too. */
#ifndef ROOD_MENU_EDGES_H
#define ROOD_MENU_EDGES_H
#ifdef __cplusplus
extern "C" {
#endif

/* (PC_MENU_EDGE_CENTRE: inside a piece's range, a part that stays centre-compressed, widescreen.h PC_ANCHOR_CENTRE) */
enum { PC_MENU_EDGE_GAME = 0, PC_MENU_EDGE_LEFT = 1, PC_MENU_EDGE_RIGHT = 2, PC_MENU_EDGE_CENTRE = 3 };

/* The rule's numbers (4:3 pixels of the 320 wide screen): a piece within `hold` of an edge holds it; one within `hold` of both
 * spans the screen and stays the game's (a bar stretched to the view's edges); a piece in between holds the nearer edge unless
 * the two distances differ by no more than `centre` (a centred piece stays the game's: centre-compressed). */
typedef struct {
    int screen; /* the 4:3 screen's width */
    int hold;
    int centre;
} pc_menu_edge_rule;
static const pc_menu_edge_rule pc_menu_edge_rule_data = { 320, 20, 24 };

/* The edge a piece spanning x0 .. x1 (4:3 pixels, at its resting place) holds. */
static inline int pc_menu_edge_of(int x0, int x1)
{
    const pc_menu_edge_rule* r = &pc_menu_edge_rule_data;
    int left = x0, right = r->screen - x1, gap = left > right ? left - right : right - left;
    if (left <= r->hold && right <= r->hold)
        return PC_MENU_EDGE_GAME;
    if (right <= r->hold)
        return PC_MENU_EDGE_RIGHT;
    if (left <= r->hold)
        return PC_MENU_EDGE_LEFT;
    if (gap <= r->centre)
        return PC_MENU_EDGE_GAME;
    return left < right ? PC_MENU_EDGE_LEFT : PC_MENU_EDGE_RIGHT;
}

/* The edge a menu row (vs_battle_menuItem_t: state, x, w, targetPosition0) holds. `rested` is the edge the row held when it last
 * rested (0 when it never has): a row sliding out keeps the place it left, a row sliding in is placed by where it is going. */
static inline int pc_menu_row_edge_of(int state, int x, int w, int target, int rested)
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
static inline int pc_menu_file_element_edge(int slot, int x, int w)
{
    return pc_menu_edge_of(slot < 5 ? x - 64 : x, x + w);
}

/* The edge of the row with this id (a copy of its record: pc/src/classic/classic_hook.h); remembers where it rests
 * (58EC.c). menu_edges off: PC_MENU_EDGE_GAME. */
int pc_menu_row_edge(int id, const void* item);
/* menu_edges on and the screen drawn by ordering-table packets (not the Data screens: 58EC.c). */
int pc_menu_edges_held(void);
/* The edge the hand at (x, y) holds: that of the row it points at, else the extent rule. */
int pc_menu_cursor_edge(int x, int y);
/* The edge the hands drawn from now on hold (PC_MENU_EDGE_*), until 0: for a hand that points at no row (58EC.c). */
void pc_menu_cursor_hold(int edge);

#ifdef __cplusplus
}
#endif
#endif
