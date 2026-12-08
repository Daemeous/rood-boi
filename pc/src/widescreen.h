/* Widescreen (16:9 Hor+) hooks for the game code, under ROOD_PC only.
 *
 * The GTE narrows projected X by 3/4 about the screen centre (the view record, view.h) and the
 * hardware rasterizer compresses 2D the same way about the screen's centre
 * (pc/src/gpu_hw.c). 2D the game places at a projected point (damage
 * numbers, labels and icons over characters, the map screen's icons) would
 * be narrowed twice; those projections are taken un-narrowed instead
 * (PC_GTE_UNNARROWED), or converted back (pc_gte_unnarrow_x) where the same
 * projection also draws 3D. Screen furniture that hugs a screen edge is
 * anchored to that edge of the 16:9 view (pc_hw_anchor_packets: the packets
 * allocated between start and end; PC_ANCHOR_*). */
#ifndef ROOD_WIDESCREEN_H
#define ROOD_WIDESCREEN_H
/* PC_ANCHOR_FILL: a full-screen picture magnified to fill the 16:9 view.
 * (0x10: part of the layout fixes, off with ROOD_WIDESCREEN_LAYOUT=0.) */
/* PC_ANCHOR_SCENE: 2D that is part of the 3D view (the sky panorama, weather
 * particles at projected points, the background sphere that is the field's
 * clear, pc/src/boot_sdk.c): compressed like the rest of the 2D but
 * clipped to the whole 16:9 view, so what the game draws past the 4:3
 * screen's sides shows there. PC_ANCHOR_COVER: screen-space 2D spread over
 * the whole screen (dust motes), drawn over the whole view. */
/* PC_ANCHOR_PROJECTED: 2D the game computes from (narrowed) GTE projections
 * (the area-targeting floor fill's scanline spans, pc/src/map_view.c): drawn
 * where it is, like 3D, never compressed. Without it only the projection log
 * tells (boot_runtime.c narrowed_2d), which matches a span's ends only where
 * they happen to land on a projected point: the rest were compressed. */
enum { PC_ANCHOR_CENTRE = 0x10, PC_ANCHOR_LEFT_EDGE = 0x11, PC_ANCHOR_RIGHT_EDGE = 0x12, PC_ANCHOR_FILL = 0x13,
    PC_ANCHOR_SCENE = 0x14, PC_ANCHOR_COVER = 0x15, PC_ANCHOR_PROJECTED = 0x16, PC_ANCHOR_SLIDE = 0x17 };
/* PC_ANCHOR_EXACT, or'ed with one of the above: a range placed by data (the
 * classic look drawn in Lua, pc/src/classic): scaled about its anchor and
 * nothing more: no edge extension, no cover or backdrop guesses, no side
 * paint (gpu_hw.c's heuristics are for the game's own 2D). */
#define PC_ANCHOR_EXACT 0x20
#ifdef ROOD_PC
#include "pc/src/draw_items.h"
#include "pc/src/view.h"
#include "pc/src/menu_edges.h"
extern int pc_gte_anchored; /* > 0: projections are not narrowed */
int pc_gte_unnarrow_x(int sx); /* a narrowed screen X as the 4:3 projection gives it */
void pc_hw_anchor_packets(const void* start, const void* end, int anchor) __attribute__((weak));
#include "pc/src/upload_mode.h"
/* PC_ANCHOR_SLIDE: 2D a menu slides in from, or out to, a screen edge (its rows, its labels, its picture): compressed about the
 * screen's centre like the rest of the 2D, but clipped to the whole view, so it travels from the view's own edge (setting
 * menu_slide; off, the original's clip at the 4:3 screen's edge). Set only for the pieces that move: gpu_hw.c keeps its edge
 * extension and the other guesses for them. */
#define PC_GTE_UNNARROWED(statement) \
    do { \
        ++pc_gte_anchored; \
        statement; \
        --pc_gte_anchored; \
    } while (0)
/* Anchor the packets the statement allocates from the scratchpad's packet
 * pointer (0x1F800000), and the draw items it adds. */
#define PC_ANCHOR_PACKETS(anchor, statement) \
    do { \
        void* pc_anchor_start = vs_scratch.unk0; \
        int pc_anchor_items = pc_frame_count(); \
        statement; \
        if (pc_hw_anchor_packets) { \
            pc_hw_anchor_packets(pc_anchor_start, vs_scratch.unk0, anchor); \
            pc_frame_anchor(pc_anchor_items, pc_frame_count(), anchor); \
        } \
    } while (0)
/* PC_MENU_EDGE (menu_edges.h): a classic menu piece holds the edge it holds in 4:3 (PC_MENU_EDGE_LEFT / _RIGHT; _GAME: as the game
 * places it). The packets and draw items the statements allocate are anchored to that edge of the view, when the setting
 * menu_edges is on (default); off, nothing is recorded: the layout of before. */
extern int pc_menu_edges; /* project_settings.cpp */
/* Place a native menu run in the presentation view. */
#define PC_MENU_VIEW_EDGE(edge, ...) \
    do { \
        int pc_edge_side = pc_menu_edges ? (edge) : 0; \
        int pc_edge_first = pc_frame_count(); \
        __VA_ARGS__; \
        if (pc_edge_side) \
            pc_frame_view_menu_edge(pc_edge_first, pc_edge_side); \
    } while (0)
#define PC_MENU_EDGE(edge, ...) \
    do { \
        int pc_edge_side = pc_menu_edges ? (edge) : 0; \
        if (pc_edge_side) { \
            PC_ANCHOR_PACKETS(pc_edge_side == 1 ? PC_ANCHOR_LEFT_EDGE : pc_edge_side == 2 ? PC_ANCHOR_RIGHT_EDGE : PC_ANCHOR_CENTRE, __VA_ARGS__); \
        } else { \
            __VA_ARGS__; \
        } \
    } while (0)
/* PC_MENU_EDGE for what is drawn at once (DrawPrim: MENU7's file menu, the title's copy of it): no packet or draw item stays to
 * anchor, so what the statements draw is held to the edge as it is drawn (draw_items.c pc_frame_immediate_hold). */
#define PC_MENU_EDGE_NOW(edge, ...) \
    do { \
        int pc_edge_side = pc_menu_edges ? (edge) : 0; \
        if (pc_edge_side) { \
            pc_frame_immediate_hold(pc_edge_side == 1 ? PC_ANCHOR_LEFT_EDGE : pc_edge_side == 2 ? PC_ANCHOR_RIGHT_EDGE : PC_ANCHOR_CENTRE); \
            __VA_ARGS__; \
            pc_frame_immediate_hold(-1); \
        } else { \
            __VA_ARGS__; \
        } \
    } while (0)
/* PC_MENU_EDGE for code that is not C (the battle's Zig): `fn(arg)` anchored to the edge (5BF94.c). */
void pc_menu_edge_call(int edge, void (*fn)(void*), void* arg);
#else
#define PC_MENU_EDGE(edge, ...) __VA_ARGS__ /* (the PS1 build: no widescreen) */
#define PC_MENU_EDGE_NOW(edge, ...) __VA_ARGS__
#define PC_MENU_VIEW_EDGE(edge, ...) __VA_ARGS__
#endif
#endif
