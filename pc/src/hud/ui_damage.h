#ifndef ROOD_HUD_UI_DAMAGE_H
#define ROOD_HUD_UI_DAMAGE_H

#include "../classic/typeset.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int value, age, sign, pool, stat;
    float x, y; /* Game UI coordinates before view narrowing. */
} pc_ui_damage;

typedef struct {
    float x, y, w, h;
    int u, v, tex_w, tex_h;
    unsigned tpage, clut, bgr;
    int raw, semi;
    int untextured;
    unsigned right_bgr;
    unsigned bottom_bgr; /* untextured: the colour of the bottom edge (a row's gradient runs top to bottom); 0 with vertical 0 */
    int vertical;
    int opacity, has_fade; /* the game's own: how opaque it draws (0: 256) and whether its opacity runs between two lines (draw pixels) */
    float fade_y[2], fade_a[2]; /* (opacities 0..1) */
    int glyph, advance, line; /* a font glyph of a text run (typography lays it out, not the cell: draw_menu_row): its advance and the run's number in the row */
    int align; /* a font glyph: what its printer said of its string's alignment (ui_text.h pc_ui_text_piece_info's; 0: nothing) */
    int list; /* a font glyph: which list its string is a row of (ui_text.h PC_TEXT_LIST_*; 0: not said) */
    unsigned string; /* a font glyph: its printer's string (draw_items.h pc_item_text) */
    /* quad: a polygon of four corners no rectangle holds (a slanted edge, a turned sprite, a shade that runs corner to corner): its corners
     * in the game's order (top left, top right, bottom left, bottom right of an upright one), their texels when textured and their colours;
     * x, y, w, h are its bounds */
    int quad;
    int stroke; /* a line item's (its pixels from end to end): a line is never stretched to the view's edge, as the game's drawing never does */
    float corner[4][2];
    unsigned char texel[4][2];
    unsigned corner_bgr[4];
} pc_ui_cell;

/* A cell's colours, all it draws with: a quad's four corners; else its colour, its right edge's and its bottom edge's. */
static inline void pc_ui_cell_colours(const pc_ui_cell* c, unsigned out[4])
{
    if (c->quad) {
        for (int k = 0; k < 4; ++k)
            out[k] = c->corner_bgr[k];
    } else
        out[0] = c->bgr, out[1] = c->right_bgr, out[2] = c->bottom_bgr, out[3] = 0;
}

typedef struct {
    int miss, label, lowered, age;
    float x, y;
} pc_ui_actor_word;

typedef struct {
    int hp, max_hp, mp, max_mp, risk, slide;
} pc_ui_gauges;

/* The battle HUD's figure drawn as Ashley's model (hud_figure.c): the five conditions, the stance and the sprites' box (game pixels). */
typedef struct {
    unsigned char status[5], stance;
    short x, y, w, h;
} pc_ui_figure;

enum { PC_UI_GAUGE_CELLS = 64, PC_UI_WORD_CELLS = 4, PC_UI_DAMAGE_CELLS = 12, PC_UI_RECORDS = 128 };

enum {
    PC_UI_DIALOGUE_TEXT = 1024, PC_UI_DIALOGUE_FACE, PC_UI_DIALOGUE_SHADOW,
    PC_UI_DIALOGUE_BAND, PC_UI_DIALOGUE_HEADER, PC_UI_SCREEN_FADE, PC_UI_MENU_HAND, PC_UI_TITLE_MENU, PC_UI_MENU_ROW, PC_UI_SCREEN_ART,
    PC_UI_WINDOW, /* a window of a game screen that slides (pc_ui_hud: draw_items.h pc_ui_window_moved) */
    PC_UI_TEXT,   /* the game's text no other presenter holds: its printers' glyphs (pc_ui_hud: draw_items.c sweep_text, hud_bridge.c pc_ui_text_run) */
    PC_UI_MENU_BACKGROUND, /* the menu's background fade (pc_ui_menu_background) */
    PC_UI_FOLLOW_LINES,  /* lines that follow a moving point (pc_ui_follow_lines: the Status screen's limb leaders) */
    PC_UI_SHAPES,        /* a drawing of flat shapes that turns or slides as a whole between game frames (pc_ui_shapes: the Map's rooms, the minimap) */
    PC_UI_LOADING        /* the loading screen's NOW LOADING (pc_ui_loading) */
};
enum { PC_UI_DIALOGUE_GLYPHS = 256, PC_UI_DIALOGUE_ART = 512 };

typedef struct {
    int x, y, scale;
    unsigned brightness;
    short code, bank, style, advance;
    signed char arrow;
    signed char align; /* what the printer said of the glyph's line (ui_text.h PC_TEXT_ALIGN_*; 0: nothing) */
    signed char list; /* ... and which text box it is of (PC_TEXT_LIST_*; 0: nothing) */
} pc_ui_dialogue_glyph;

typedef struct {
    unsigned lifetime;
    unsigned game_frame; /* the game frame the record was made in (draw_items.c pc_frame_serial: the bubble geometry's frame, ui_bubbles.c) */
    int box, state;
    int x, y, center_x, center_y, scale;
    union {
        struct {
            int count, opacity, anchor, fixed;
            pc_ui_dialogue_glyph glyph[PC_UI_DIALOGUE_GLYPHS];
        } text;
        struct {
            int x, y, w, h, tail, flip, brightness, size;
            unsigned char art[PC_UI_DIALOGUE_ART];
        } frame;
        struct {
            int top, edge, lines, wh, uv, left;
            float feather_min, feather_max, alpha_near, alpha_far;
            float cover, inset, header_dy;
        } band;
        struct {
            int level, white;
            int flat; /* no 3D under the fade (the credits'): this layer is all of it, and the grade pass takes none */
            int last; /* drawn after everything else of the frame (the file menu's tile, drawn at once): it needs no place among the picture's draws */
            int step; /* `level` is a step the game subtracts each frame from a picture it keeps (the title's, Game Over's): the layer adds the fraction of it an image has passed */
        } fade;
    };
} pc_ui_dialogue;

typedef struct {
    pc_ui_cell sprite;
    int screen, layer, anchor;
    int linear; /* a sprite the game slides at a steady pace (the command title): its place is a straight line between the ticks', not the hand's ease-out */
} pc_ui_menu_hand;

/* A menu row's drawing (the cells its items made), slid as a whole: each cell a straight line between the ticks' places of the row with the same key,
 * and its band (the gradient behind its text: vs_battle_renderMenuItem's colour stops of the row's gradientState and colour index,
 * which the game steps a game frame at a time as the row is chosen and left) on the line between the two frames' stops (a tint ramp).
 * Every row is a record, at rest too: its text is the typography's, drawn by the present pass. */
enum { PC_UI_ROW_CELLS = 48 };
typedef struct {
    int key, anchor, count;
    int has_prev, prev_x, prev_y, prev_scroll; /* where the row was at the game frame before (the same as now when its place does not glide) */
    int scroll, first, slots, x, y, scrollable; /* a list that scrolls: the game keeps its top row (scroll) and rewrites each row's text a place on at once */
    int band;                                  /* the band's cell + 1 (0: none), whose stops were `band_before` (left, right) at the game frame before */
    unsigned band_before[2];
    unsigned char word[PC_UI_ROW_CELLS]; /* a glyph of a word of the raw printer's small capitals (its run: 1..), which the typography sets as one (gpu_hw.c ui_word) */
    pc_ui_cell cell[PC_UI_ROW_CELLS];
} pc_ui_menu_row;

/* The title menu's labels (TITLE 22C.c): each label's pose at the game frame before and at this one. The places (outline, text) are the glides;
 * the lights and the text's palette (its CLUT, which the game crossfades between two of its tables, _setMenuItemClut) are the
 * tint ramps. `elapsed`: vsyncs since this game frame's first field was drawn (each frame draws the menu twice, one a field);
 * `period`: vsyncs from the frame before's first field to this one's (2 in the menu, about 5 while the labels first come in). */
enum { PC_UI_TITLE_LABELS = 10 };
typedef struct {
    int enabled, submenu, outline, outline_light, text, text_light;
    unsigned short clut[16];
} pc_ui_title_pose;

typedef struct {
    int outline_xy, outline_wh;
    unsigned outline_page, outline_uv, text_page, text_uv;
    pc_ui_title_pose before, now;
} pc_ui_title_label;

typedef struct {
    int elapsed, period, draw_x, draw_y;
    pc_ui_cell background[2];
    pc_ui_title_label labels[PC_UI_TITLE_LABELS];
} pc_ui_title_menu;

/* Screen art that fades by its colour (a tint ramp, T2 slice 4): the publisher's and developer's logos, the credits' backdrop, Game Over's choices
 * (MENU7 _drawGameOverChoices: the two words at the screen's level, each word's glow, semi-transparent, at its own, up to 192 while it lights) and the
 * pulsing OK of the Workshop (MENUC _drawOk) and of Storage's top menu (MENUD: a word of the raw printer, vs_battle_renderTextRawColor). The game's sprites (draw pixels) and
 * their grey level this game frame (0..255, the sprites' colour: 128 the texture's own); `from` is the level the art had the frame before, for the first
 * frame it is drawn in (0: the logos come in from the black screen before them). `anchor` (hud.h PC_HUD_ANCHOR_CENTRE, _LEFT, _RIGHT) is the edge the
 * sprites hold in a view wider than 4:3, as their items were placed (the OK holds the menu's right edge; the rest compress about the middle). `word`: the
 * sprites are one string of the raw printer's small capitals, last letter first, which the typography sets as a word (ui_text.h pc_ui_text_word_cells).
 * The renderer draws them at the level of each image's moment, at their place among the frame's draws (Game Over's as against its closing fade's tile). */
enum {
    PC_UI_ART_PUBLISHER_LOGO = 1, PC_UI_ART_DEVELOPER_LOGO, PC_UI_ART_CREDITS_BACKGROUND,
    PC_UI_ART_GAME_OVER_CHOICES, PC_UI_ART_GAME_OVER_CONTINUE, PC_UI_ART_GAME_OVER_QUIT, PC_UI_ART_WORKSHOP_OK,
    PC_UI_ART_CONTAINER_OK, PC_UI_ART_MENUF_PULSE
};
/* A palette pulse (`ramp.on`: MENUF 3B8.c _pulseTimeAttackEnd, _pulseCubePuzzleEnd, the end screens' NEW RECORD, its time and the rank): the
 * game cross-fades two 32-colour runs of its palette row (`a` at `weight` / 16, `b` at the rest, each channel apart, the top bit `a`'s) into a
 * third a game frame at a time and uploads it; its sprites read the run's first 16 colours or (`second`, a bit a cell) the 16 after. `weight` is
 * this frame's (0..16), `from` the frame before's; `adds`, a bit a cell: the cell is blended additively. Art with a pulse keeps its cells' own
 * colours (no level): the present pass draws them with a palette it makes on the weight's line at the image's moment (gpu_hw.c
 * draw_screen_art). */
enum { PC_UI_ART_CELLS = 12, PC_UI_ART_RAMP_COLOURS = 32 };
typedef struct {
    int on, weight, from;
    unsigned second, adds;
    unsigned short a[PC_UI_ART_RAMP_COLOURS], b[PC_UI_ART_RAMP_COLOURS];
} pc_ui_art_ramp;
typedef struct {
    int id, level, from, count, anchor, word;
    pc_ui_cell cell[PC_UI_ART_CELLS];
    pc_ui_art_ramp ramp;
} pc_ui_screen_art;

/* The menu's background (MAINMENU 58EC.c _renderBackground: the emblem over the field) as a published level (T2): the fade's step this game
 * frame and the frame before (0..16, 2 a game frame), the picture's brightness when whole (_backgroundBrightness) then and now, and how the
 * fade is drawn: menu_fade plain (`plain`: a black tile over the field at an opacity, then the picture at one from black; `cut`, where the field
 * is black, of the fade: project_settings.cpp pc_menu_fade_levels) or the game's own (the picture added at step * 8 over the frame behind it
 * at 128 less that, a half blend; whole at 16). The cells are the background's as drawn, by role (the picture's two sprites, the frame
 * behind's two, the tile), each role's last seen kept for a step that draws none of them. The renderer draws it at the step of each image's
 * moment (gpu_hw.c draw_menu_background): the tile and the frame behind cover the view, the picture sits in the 4:3 screen (_anchorPicture). */
enum { PC_UI_BACKGROUND_PICTURE, PC_UI_BACKGROUND_BEHIND, PC_UI_BACKGROUND_TILE, PC_UI_BACKGROUND_ROLES, PC_UI_BACKGROUND_CELLS = 2 };
typedef struct {
    int step, before, brightness, brightness_before, plain;
    float cut;
    int count[PC_UI_BACKGROUND_ROLES];
    pc_ui_cell cell[PC_UI_BACKGROUND_ROLES][PC_UI_BACKGROUND_CELLS];
} pc_ui_menu_background;

/* Picture pieces of words set as one line of text (gpu_hw.c ui_label_line, ui_text.h pc_ui_text_label_line): a combat label over an actor,
 * the equipment stat-change label, the battle-mode word. Its text, each measured piece's place from the line's left (game pixels) and its
 * texels (x, u, v, w), their rows `h`, the line's left and its pieces' top in the view (x, y: the slide, the view's compression `k` about
 * its anchor and the shift applied), and the cells the line replaces (the first `cells`: a combat label's lowered-stat arrow comes after
 * them). `span` (x0 < x1, from the line's left): the whole line's width when pieces past the measured ones are part of it (the stat
 * change's sign and digits); else the measured pieces'. `first`: the cell of its first piece, whose page, CLUT and colour the text takes
 * (a HUD record's is found by its texels when drawn). count 0: none. */
typedef struct {
    char text[32];
    int count, cells, h, first;
    int piece[4][4];
    float span[2];
    float x, y, k, origin; /* (origin: the view's anchor, view pixels) */
} pc_ui_word_line;

/* A battle HUD element or targeting marker as the cells its tick's draw made (T2 slices 2 and 5: the ability icons, the status carousel and
 * its count, an actor's emote, the area target's marker, a target row's plate), with what moves between two game frames as published state:
 * each cell's place at the game frame before, less its place now (`lift`, game pixels: the ability icons' slide, the carousel's offset, the
 * HUD's slide, the projected point an emote or marker hangs from), and the colours it had then (`before`: the marker's pulse, the plate's
 * gradient as it fades). A cell with a `clip` (x0 < x1) is cut to those columns (the carousel's two windows), its whole sprite `whole` (x, w,
 * u) moving under the cut; whole texel columns are shown, as the game's own clip shows them. `item`: the cell's item in the tick's range,
 * which the draw walk puts in the order the game draws them (draw_items.c). Drawn at each image at its submission position; at a game frame
 * it is the tick's own cells. Records keyed by kind and `key` (the element: an ability group, an actor, a row). */
enum { PC_UI_HUD_CELLS = 40, PC_UI_HUD_STATUS_STYLE = 4 /* ui_text.h PC_UI_TEXT_STATUS */ };
typedef struct {
    int key, anchor, count, ramp;
    int exact; /* its items are placed by data (the view's placement exact): none is stretched to the view's edge */
    int pin; /* its textured cells read the CLUTs as they were when the record came (a draw at once: the game uploads a CLUT around it) */
    int window, part; /* a menu window too big for one record (publish_window): its id (0: none) and this record's place in it; the draw walk
                       * deals the window's cells out again across its records in the order it drew them, all at the window's first place */
    float lift[PC_UI_HUD_CELLS][2];
    short clip[PC_UI_HUD_CELLS][2];
    short whole[PC_UI_HUD_CELLS][3];
    unsigned before[PC_UI_HUD_CELLS][4]; /* the cell's colours at the game frame before (pc_ui_cell_colours), drawn on the line to now's with `ramp` */
    unsigned char item[PC_UI_HUD_CELLS];
    unsigned char word[PC_UI_HUD_CELLS]; /* a glyph of a word of the raw printer's small capitals (its run: 1..), which the typography sets as one (gpu_hw.c ui_word) */
    int style;            /* PC_UI_HUD_STATUS_STYLE: its words are set in the status style (the battle's timing words, the chain count); 0: the info style */
    int rest_dx;          /* a status word's place at rest less its place now (its slide in or out): it is laid out at rest, kept on the screen there */
    pc_text_typeset typeset; /* a status word's typography as a classic draw decided it (pc/src/classic/typeset.h; set 0: ui_text's defaults) */
    pc_ui_word_line line; /* picture pieces set as text (the equipment stat change, the battle-mode word); count 0: none */
    pc_ui_cell cell[PC_UI_HUD_CELLS];
} pc_ui_hud;

/* A selected target row's leader lines (58578.c vs_battle_drawSphereTargetLabel's vs_battle_drawRightTargetLabelLink / ..Left..): from
 * the part's projected point (x, y) to the row's end (row_x, row_y), sixteen segments lit behind the head of a sweep that runs from the
 * row to the model, a step a game frame (`count`: the routine's argument for the first sweep, and for the second, from age 18;
 * PC_UI_LEADER_NONE: not drawn). Published as the claim drew them, with the game frame before's; the renderer runs the routine at the
 * image's moment (gpu_hw.c draw_leader), the ends and steps on the line between the two frames'. */
enum { PC_UI_LEADER_NONE = -1000 };
typedef struct {
    int x, y, row_x, row_y, count[2], left;
    int has_before, x_before, y_before, row_x_before, row_y_before, count_before[2];
    int anchor;
} pc_ui_leader;

/* Lines whose ends follow something that moves between game frames (the Status screen's limb leaders, MENU4 120.c _drawLimbLeaderLine: from
 * the menu's Ashley model's limb to the knee and on to the limb's name): each line's ends this game frame and the frame before, its colour
 * (0xBBGGRR bytes), semi-transparency and its blending, placed as the menus' centred layer is (compressed about the middle). The present
 * pass draws each at its ends at the image's moment, on the line between the two frames', so the lines stay on the model as it is drawn
 * (gpu_hw.c draw_lines). `has_before` 0: the frame before had none (or they jumped): this frame's ends. */
enum { PC_UI_FOLLOW_MAX = 2 };
typedef struct {
    int count, has_before;
    struct {
        short x[2], y[2], x_before[2], y_before[2];
        unsigned char rgb[3], semi, blend; /* blend: the semi-transparent lines' blending (0 half and half, 1 add, 2 subtract, 3 a quarter added) */
    } line[PC_UI_FOLLOW_MAX];
} pc_ui_follow_lines;

/* Shapes the game drew flat (ui_shapes.c: the classic Map's rooms, the field's minimap), drawn by the present pass at the display's rate: each
 * shape's corners and colours as the game drew them this game frame (game draw pixels) and, when the frame before drew the same shape (by its key:
 * the room and the item's place in it), its corners and colours then. A shape the game projected from a room's vertex (`world`, the vertex as
 * the game's projection took it) is projected again at each image from the camera between the two frames' (pc_ui_shapes `camera`: the game's
 * own yaw, pitch, distance, offset and lens), so it turns, zooms and pans as the game's camera does; the others move on the line between the two
 * frames' corners. The present pass draws them in the order the walk drew the items (gpu_hw.c draw_shapes); the shapes themselves are in the
 * recording's list (`first`, `count`), which the frame's records are sent with (draw_items.c pc_frame_ui_submit). `place`: the 2D's placement
 * about an edge (hud.h PC_HUD_ANCHOR_* + 1), PC_UI_SHAPE_AS_DRAWN (its projection placed it in the view: the Map's rooms), or 0: as the renderer
 * places unplaced 2D (gpu_hw.c shape_place). Only untextured shapes: a drawing's textured items stay the game's (the markers' icons). */
enum { PC_UI_SHAPE_TILE = 1, PC_UI_SHAPE_LINE, PC_UI_SHAPE_TRIANGLE, PC_UI_SHAPE_QUAD, PC_UI_SHAPES_MAX = 6144, PC_UI_SHAPE_AS_DRAWN = 255 };
typedef struct {
    short x[4], y[4];             /* corners (a tile's: its top left, then w, h in x[1], y[1]); a quad's in the game's order */
    short bx[4], by[4];           /* the game frame before's (`moved`) */
    short world[4][3];            /* the room vertex each corner was projected from (`projected` corners: a tile's first alone) */
    unsigned char rgb[4][3];      /* colour per corner (0xBB GG RR bytes as r, g, b) */
    unsigned char brgb[4][3];     /* the game frame before's */
    unsigned char kind, semi, blend, moved, place, projected;
} pc_ui_shape;
/* A game camera the shapes were projected from (MENU5 _buildCamera: yaw and pitch in game angles, 4096 a turn; the distance; the geometry
 * offset, 16.16, and the lens H). */
typedef struct {
    int yaw, pitch, distance, ofx, ofy, h;
} pc_ui_shape_camera;
/* The loading screen (main.c _drawLoadingPicture: NOW LOADING, centred in the 320 x 224 screen), a record the present pass draws, not pixels in the
 * frame buffers: the game draws no frame while it loads, so the record is published again at every vsync until the game draws one
 * (draw_items.c pc_loading_screen_*). The picture: its texels (15-bit colours, row by row; 0 black, the cleared screen's) at x, y, w x h (w 0:
 * none). With the modern fonts and the NOWLOADING pack (gim_text.cpp), its lines instead: each a glyph image of ui_text's (its words, or a
 * line's glow under them) at its top left. */
enum { PC_UI_LOADING_TEXELS = 2560, PC_UI_LOADING_LINES = 8 };
typedef struct {
    int x, y, w, h;
    unsigned short texel[PC_UI_LOADING_TEXELS];
    int lines;
    struct {
        int image, x, y, w, h;
    } line[PC_UI_LOADING_LINES];
} pc_ui_loading;

typedef struct {
    int site; /* classic_hook.h PC_CLASSIC_SITE_* the shapes were drawn at */
    int first, count;
    int clip[4]; /* the drawing area they are drawn in (game pixels, x, y, w, h; w 0: the screen) */
    int cameras; /* 0: no camera (the shapes move on lines); 1: this frame's alone; 2: the frame before's too (`camera` [0], then this frame's) */
    pc_ui_shape_camera camera[2];
} pc_ui_shapes;

/* The HUD's kinds published as pc_ui_hud records (hud.h PC_HUD_*: the status carousel, the ability icons, an emote, the area marker, a target row's plate; the Items
 * screen's category icons and its STATUS button, the classic menus' windows). */
static inline int pc_ui_record_hud(int kind)
{
    return kind == 1 /* PC_HUD_STATUS */ || kind == 2 /* PC_HUD_CHAIN */ || kind == 3 /* PC_HUD_BUFF */ || kind == 11 /* PC_HUD_BATTLE_MODE */
        || kind == 10 /* PC_HUD_STATUS_ICONS */ || kind == 12 /* PC_HUD_ABILITY_ICONS */ || kind == 15 /* PC_HUD_EMOTE */
        || kind == 20 /* PC_HUD_TARGET_ROW */ || kind == 22 /* PC_HUD_TARGET_MARKER */
        || kind == 29 /* PC_HUD_ITEMS_CATEGORY */ || kind == 30 /* PC_HUD_ITEMS_STATUS_BUTTON */
        || kind == 31 /* PC_HUD_EQUIP_STATS */ || kind == 32 /* PC_HUD_DP_PP_BARS */ || kind == 34 /* PC_HUD_STAT_PAGE */
        || kind == PC_UI_WINDOW || kind == PC_UI_TEXT;
}
enum { PC_UI_LEADER_KIND = 21 /* hud.h PC_HUD_TARGET_LINE */ };

typedef struct {
    int kind;
    unsigned long long order; /* sequence of the game draw this record replaces */
    union {
        pc_ui_damage damage;
        pc_ui_actor_word word;
        pc_ui_gauges gauges;
        pc_ui_figure figure;
        pc_ui_dialogue dialogue;
        pc_ui_menu_hand hand;
        pc_ui_menu_row row;
        pc_ui_title_menu title;
        pc_ui_screen_art art;
        pc_ui_hud hud;
        pc_ui_leader leader;
        pc_ui_menu_background background;
        pc_ui_follow_lines follow;
        pc_ui_shapes shapes;
        pc_ui_loading loading;
    };
    int actor;
    short world[3], spread[3];
    int has_world;
} pc_ui_record;

/* A record drawn at its place among the frame's draws: the walk sends that place with it (draw_items.c pc_hwc_ui_position) and the present
 * pass draws it there (gpu_hw.c compose_frame). One list for both: a record that arrives with no place stops the pass at it, and none of
 * the records after it are drawn. */
static inline int pc_ui_record_placed(const pc_ui_record* ui)
{
    return ui->kind == 8 /* PC_HUD_GAUGES */ || ui->kind == 9 /* PC_HUD_FIGURE */ || ui->kind == 4 /* PC_HUD_DAMAGE */
        || ui->kind == 13 /* PC_HUD_ACTOR_WORD */ || ui->kind == PC_UI_MENU_HAND || ui->kind == PC_UI_MENU_ROW
        || (ui->kind == PC_UI_SCREEN_FADE && !ui->dialogue.fade.step && !ui->dialogue.fade.last) /* (a fade over a drawn picture has its place in it: what the game draws after it is not under it) */
        || ui->kind == PC_UI_SCREEN_ART || pc_ui_record_hud(ui->kind) || ui->kind == PC_UI_LEADER_KIND || ui->kind == PC_UI_MENU_BACKGROUND
        || ui->kind == PC_UI_FOLLOW_LINES || ui->kind == PC_UI_SHAPES
        || (ui->kind >= PC_UI_DIALOGUE_TEXT && ui->kind <= PC_UI_DIALOGUE_HEADER); /* (the speech, the information band and its header) */
}


/* Immediate screens publish the UI with the frame they just drew. */
void pc_frame_ui_add_immediate(const pc_ui_record* ui);
void pc_frame_ui_now(const pc_ui_record* ui);
void pc_frame_ui_submit(void);
void pc_screen_fade_step(int level, int white); /* (draw_items.c) */
void pc_screen_fade_immediate(int first, int level, int white); /* (draw_items.c) */
void pc_frame_screen_art(int first, int end, int id, int level, int from, int immediate); /* (draw_items.c) */
/* A palette pulse noted for the frame (a game frame's pulse function: the weight, the palette word of the run it pulses and its two source runs of
 * PC_UI_ART_RAMP_COLOURS), and the items first .. end that read it as screen art (pc_frame_screen_art_ramp, once a game frame, pulse or none: the weight before is the host's). */
void pc_frame_art_ramp_note(int weight, unsigned pulsed, const unsigned short* a, const unsigned short* b); /* (draw_items.c) */
void pc_frame_screen_art_ramp(int first, int end, int id); /* (draw_items.c) */
/* The loading screen (pc_ui_loading): shown (published at every vsync, pc_loading_screen_vsync) until the game draws its next frame
 * (pc_loading_screen_end). `refresh` (may be NULL) renews the record before each publication (the lines' images: gim_text.cpp). */
void pc_loading_screen_show(const pc_ui_loading* loading, void (*refresh)(pc_ui_loading*)); /* (draw_items.c) */
void pc_loading_screen_end(void);
void pc_loading_screen_vsync(void);

int pc_ui_gauges_ready(void);
/* RISK ZERO's glyphs among the gauges' cells (cells first .. first + count), a word of the raw printer's small capitals the present pass sets as
 * the typography sets the tick's (gpu_hw.c ui_word): the view's compression about `origin` by `k` is in the cells. */
typedef struct {
    int first, count;
    float origin, k;
} pc_ui_gauge_word;
int pc_ui_gauge_cells(const pc_ui_gauges* before, const pc_ui_gauges* now, float time, int narrowing,
    pc_ui_cell cells[PC_UI_GAUGE_CELLS], pc_ui_gauge_word* word);

int pc_ui_actor_word_ready(void);
/* line: NULL, or the combat label's words (pc_ui_word_line). */
int pc_ui_actor_word_cells(const pc_ui_actor_word* word, float age, int narrowing,
    const float shift[2], pc_ui_cell cells[PC_UI_WORD_CELLS], pc_ui_word_line* line);

int pc_ui_damage_ready(void);
/* age is the image's age; shift is in already projected view pixels. */
int pc_ui_damage_cells(const pc_ui_damage* damage, float age, int narrowing,
    const float shift[2], pc_ui_cell cells[PC_UI_DAMAGE_CELLS]);

#ifdef __cplusplus
}
#endif
#endif
