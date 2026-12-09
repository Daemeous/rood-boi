/* What the hardware path knows about a packet beyond its words (T4 slice S1): which registered ranges of packet memory it
 * lies in. Resolved once per packet, when a table is adopted (boot_runtime.c) or a single packet is drawn, then read by the
 * draw as attributes: the packet's address is no longer looked up while drawing. The indices point into the active
 * tables of gpu_hw.c for the table being drawn (what a range records while it draws, such as a native list having drawn,
 * stays there). */
#ifndef ROOD_GPU_ATTR_H
#define ROOD_GPU_ATTR_H
#include "present_path.h"
#include "view.h"
#define PC_DIALOGUE_BOXES 8
enum {
    PC_UI_MOTION_STAT_PAGE = PC_DIALOGUE_BOXES,
    PC_UI_MOTION_EQUIP_STATS,
    PC_UI_MOTION_ITEMS_STATUS,
    PC_UI_MOTION_STATUS_GAUGES,
    PC_UI_MOTION_RENAME_COMMANDS,
    PC_UI_MOTION_RENAME_GRID,
    PC_UI_MOTION_RENAME_CHARACTER,
    PC_UI_MOTION_RENAME_NAME,
    PC_UI_MOTION_STATUS_ICONS,
    PC_UI_MOTION_MAP_CONTROLS,
    PC_UI_MOTION_MAP_COMPASS,
    PC_UI_MOTION_STORAGE_BUTTONS,
    PC_UI_MOTION_STORAGE_COUNTS,
    PC_UI_MOTION_LOOT_CAPACITIES,
    PC_UI_MOTION_WORKSHOP_OK,
    PC_UI_MOTION_GAME_OVER_CHOICES,
    PC_UI_MOTION_GAME_OVER_CONTINUE,
    PC_UI_MOTION_GAME_OVER_QUIT,
    PC_UI_MOTION_PUBLISHER_LOGO,
    PC_UI_MOTION_DEVELOPER_LOGO,
    PC_UI_MOTION_CREDITS_BACKGROUND,
    PC_UI_MOTION_LIMB_LABELS,
    PC_UI_MOTION_LIMB_LEADERS = PC_UI_MOTION_LIMB_LABELS + 6,
    PC_UI_MOTION_TARGET_ROWS = PC_UI_MOTION_LIMB_LEADERS + 12,
    PC_UI_MOTION_TEXT_FADE = PC_UI_MOTION_TARGET_ROWS + 24,
    PC_UI_MOTION_COUNT = PC_UI_MOTION_TEXT_FADE + PC_DIALOGUE_BOXES
};
typedef struct {
    int id, style, opening, interpolate;
    float x, y, scale, center_x, center_y;
    float draw_x, draw_y;
    float brightness, old_brightness;
    int has_brightness;
    unsigned plate_bgr[2];
    int plate_bank; /* 0 without a plate, otherwise the palette bank plus one */
    float opacity; /* -1 for geometry motion, 0..1 for an opacity track */
} pc_ui_motion;
typedef struct {
    short x, y;
    short from_x, from_y;
    unsigned char index; /* UI motion record index + 1, or 0 */
    unsigned char interpolate;
    unsigned char opening;
    int opacity;
    int style;
    short brightness, old_brightness;
    unsigned char has_brightness;
    unsigned plate_bgr[2];
    int plate_bank;
} pc_ui_slide_sample;
enum { PC_UI_MOTION_GROW = 1, PC_UI_MOTION_SLIDE = 2, PC_UI_MOTION_LEADER = 3 };
/* A segment of the battle targeting sphere (draw_items.h), as the game frame that drew it had its shape: what the renderer draws it from in an image
 * between two game frames (gpu_hw.c sphere_wire). pts[0] is the point the segment ends at, pts[1] the one before it. */
typedef struct {
    unsigned short tag; /* shape * 512 + the point it ends at */
    unsigned char type, intensity; /* the shape's kind; the game's brightness (0..63) of this line */
    unsigned short count; /* the shape's points */
    unsigned colour; /* 0xBBGGRR, scaled by the intensity */
    int divisor, bias; /* the intensity's depth rule: 32 - ((sz0 + sz1) / 4 - bias) / divisor */
    float m[9], origin[3]; /* the matrix that turns the model points (row-major) and where it puts them */
    short pts[2][3];
} pc_hw_sphere_seg;
/* The world centres of a fixed-layer particle on two consecutive ticks. */
typedef struct {
    float previous[3], current[3];
} pc_particle_motion;
typedef struct {
    short effect;  /* the drop shadow or effect range holding it (gpu_hw.c active_effects), -1 none */
    short span;    /* its scanline fill shape (pc_hw_span_shape), -1 none */
    short opacity; /* 0..256 */
    short bubble;  /* the vector talk bubble whose packets hold it (ui_bubbles.c), -1 none */
    unsigned char screen;   /* a draw item that is a screen quad (draw_items.h PC_ITEM_SCREEN): a tint, fade or flash over the whole view */
    unsigned char has_fade; /* a draw item's edge fade (draw_items.h pc_frame_fade) */
    unsigned char fade_a[2];
    float fade_y[2];
    short precise; /* the recorded sub-pixel corners of its first command (ui_upscale.c), -1 none */
    pc_view_placement placement;
    unsigned char has_span; /* a draw item's scanline fill shape (draw_items.h pc_frame_span): span_shape = length, top left and right, bottom left and right */
    float span_shape[5];
    unsigned char has_wire; /* a draw item's line ends, unrounded (draw_items.h PC_ITEM_WIRE): wire = x0, y0, x1, y1 before the drawing offset */
    float wire[4];
    int sphere; /* a draw item that is a segment of the targeting sphere (draw_items.h pc_frame_drawing_sphere): 1 + (shape * 512 + point) | intensity << 16, 0 none */
    unsigned char has_present; /* a draw item a presenter places (draw_items.h pc_frame_present) */
    pc_present_path present;
    unsigned char has_particle_motion;
    pc_particle_motion particle_motion;
    unsigned char has_sub; /* a phase list's item placed finer than whole pixels (draw_items.h pc_item sub): the offsets */
    float sub[3];
    unsigned char ui_motion; /* the shared per-present transform, index + 1 */
    unsigned char ui_plate; /* this item uses the target row's two tint endpoints */
    unsigned char phase, phases; /* a draw item of an element with phase lists (draw_items.h pc_frame_variants_begin): its list's phase (the tick's own: phases) of phases, 0 none */

} pc_hw_attr;
#endif
