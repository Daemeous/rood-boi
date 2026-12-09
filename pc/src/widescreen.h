#ifndef ROOD_WIDESCREEN_H
#define ROOD_WIDESCREEN_H
#ifdef ROOD_PC
#include "pc/src/draw_items.h"
#include "pc/src/view.h"
#include "pc/src/menu_edges.h"
extern int pc_gte_anchored; /* > 0 while the projection keeps its original horizontal scale */
extern int pc_menu_edges; /* project_settings.cpp */
/* Place a native menu run in the presentation view. */
#define PC_MENU_VIEW_LAYER(layer, ...) \
    do { \
        pc_view_layer pc_menu_layer = pc_menu_edges ? (layer) : PC_LAYER_DEFAULT; \
        int pc_layer_first = pc_frame_count(); \
        __VA_ARGS__; \
        if (pc_menu_layer != PC_LAYER_DEFAULT) \
            pc_frame_view_layer(pc_layer_first, pc_menu_layer); \
    } while (0)
/* Immediate file-menu draws have no item range. */
#define PC_MENU_VIEW_NOW(layer, ...) \
    do { \
        pc_view_layer pc_menu_layer = pc_menu_edges ? (layer) : PC_LAYER_DEFAULT; \
        if (pc_menu_layer != PC_LAYER_DEFAULT) { \
            pc_frame_hold_layer(pc_menu_layer); \
            __VA_ARGS__; \
            pc_frame_hold_layer(PC_LAYER_DEFAULT); \
        } else { \
            __VA_ARGS__; \
        } \
    } while (0)
#else
#define PC_MENU_VIEW_NOW(layer, ...) __VA_ARGS__
#define PC_MENU_VIEW_LAYER(layer, ...) __VA_ARGS__
#endif
#endif
