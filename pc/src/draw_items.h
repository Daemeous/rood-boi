/* Typed draw items: a frame as data (pc/docs/plans/2026-11-08-frames-as-data.md).
 *
 * Game code that used to build GPU packets and link them into an ordering table
 * adds items to the frame instead: a tile, a sprite or a polygon with its place,
 * texels, colour, draw mode and a depth to sort by. Nothing is written to guest
 * memory. The items live in one host list that is saved with the game's state
 * (draw_items.c), so a save state taken between building a frame and drawing it
 * keeps it.
 *
 * Draw order: a larger depth draws first (an ordering-table slot's number); items
 * of one depth draw in the opposite order to their submission, as packets linked
 * at the head of a slot did. pc_frame_draw draws the whole frame. A frame that
 * still has packets (a screen not converted yet) places a run of its items in the
 * ordering table with pc_frame_place: the walk draws them where the marker is.
 *
 * The host draws each item from its fields (draw_one): no GP0 word is made for
 * it. */
#ifndef ROOD_DRAW_ITEMS_H
#define ROOD_DRAW_ITEMS_H
/* (plain C types: the game's own headers, which do not have stdint.h, include it) */

#include "view.h"
#include "tex_window.h"
#include "classic/classic_parity.h" /* the kinds pc_photo_layer_of sorts */
#ifdef __cplusplus
extern "C" {
#endif

enum {
    PC_ITEM_NONE,   /* (a slot that draws nothing) */
    PC_ITEM_TILE,   /* a flat rectangle */
    PC_ITEM_SPRITE, /* a textured rectangle, texels copied 1:1 */
    PC_ITEM_POLY,   /* a triangle or quad: flat or shaded, textured or not */
    PC_ITEM_LINE,   /* a line from (x[0], y[0]) to (x[1], y[1]): flat, or shaded from rgb[0] to rgb[1] */
    PC_ITEM_AREA,   /* the drawing area for the items drawn after it: (x[0], y[0]) and w, h */
    PC_ITEM_MODE_SET, /* the draw mode (GP0 E1: `mode`) for the items drawn after it that carry none (PC_ITEM_INHERIT) */
    PC_ITEM_MASK,   /* the mask bit set when drawing (x[0] 1) or not (0): GP0 E6 */
    PC_ITEM_COPY,   /* a copy within VRAM (DR_MOVE: GP0 80h): the rectangle (x[0], y[0], w, h) to (x[1], y[1]); T5 retires it */
    PC_ITEM_NATIVE, /* a native list's draw (render.c: a model, the room, an effects list): the list, and for a translucent run (verts 1) its entries first, count */
    PC_ITEM_SCREEN, /* a screen quad: a flat polygon over the whole view (a fade, a tint, a flash), which the renderer composes after lighting, in display values */
    PC_ITEM_SKY,    /* the room's sky (pc_sky_*): the state the game submitted, whose polygons the renderer makes at the draw (last: the frame list is saved state, and the kinds before it keep their numbers) */
    PC_ITEM_WEATHER, /* the room's weather particles (pc_weather_*): the state the game submitted, whose tiles the renderer makes at the draw */
    PC_ITEM_BUBBLE, /* a talk bubble's faces or shadows (pc_bubble_*): the cells the game handed over, whose polygons and lines the renderer makes at the draw */
    PC_ITEM_PRIM,   /* an effect's patch or batch of polygons (pc_prim_*): one item, one marker; each cell takes a slot of its own at the draw */
    PC_ITEM_BACKGROUND, /* viewport background policy carried in verts */
};

enum {
    PC_ITEM_SEMI = 1,     /* blends with what is behind it, by the mode's blend (a textured one: its STP texels) */
    PC_ITEM_RAW = 2,      /* textured: the texels as they are, not scaled by the colour */
    PC_ITEM_TEXTURED = 4, /* polygon: samples a texture (a sprite always does) */
    PC_ITEM_SHADED = 8,   /* polygon: a colour at each corner (else rgb[0] for all) */
    PC_ITEM_BRACKET = 16, /* polygon or line, as the effect plugins drew: with dither off, the draw mode (a line's is
                           * `mode`) set for it alone, and page 0, no blend, dither on left after it */
    PC_ITEM_PLACED = 32,  /* a marker in an ordering table draws it (set by pc_frame_place) */
    PC_ITEM_WINDOW = 64,  /* `tw` is the texture window it draws with (GP0 E2 in the classic layer's words); without the flag the window is left as it is */
    PC_ITEM_AFTER = 128,  /* `after` is the draw mode (GP0 E1) left set after it; without the flag the mode it drew with stays */
    PC_ITEM_HW_HIDDEN = 1024, /* drawn into the game's own picture (VRAM) but left out of the hardware one (a rain drop solid room geometry hides) */
    PC_ITEM_OFFSET = 512, /* drawing area: x[1], y[1] is also the draw offset (GP0 E5) it sets */
    PC_ITEM_SPAN = 8192,     /* `span` is the shape of the scanline fill this line is a row of (pc_frame_span) */
    PC_ITEM_WIRE = 32768,    /* line: `wire` is its ends unrounded (screen pixels before the drawing offset: x0, y0, x1, y1), drawn from them as a thin line (ui_wire_width) */
    PC_ITEM_ANCHORED = 2048, /* `anchor` holds the viewport layer it draws with (one per combination of the settings) */
    PC_ITEM_OPACITY = 4096,  /* `opacity` (0..256) is how opaque it draws (pc_frame_opacity) */
    PC_ITEM_FADE = 16384,    /* `fade_y`, `fade_a`: its opacity runs from fade_a[0] at screen line fade_y[0] to fade_a[1] at fade_y[1] (pc_frame_fade) */
    PC_ITEM_BEFORE = 256  /* textured polygon: `before` is the draw mode (GP0 E1) set before it, whose dither and display bits it
                           * draws with (its own page word sets the rest) */
};

void pc_frame_view_layer(int first, pc_view_layer layer);
void pc_frame_view_layer_range(int first, int end, pc_view_layer layer);
int pc_frame_layer_recorded(pc_view_layer layer);
int pc_frame_wipe_span(int edges[2]);

/* The draw mode a tile, a sprite or an untextured polygon draws with, from a
 * libgpu texture page word (getTPage: page, blend, colour depth): what
 * SetDrawTPage(.., 0, 1, page) set, dither on. A textured polygon carries its
 * own page in `mode` (as its packet did): give it the page word as it was. */
/* A flat item with this mode draws in whatever draw mode the GPU is in (the packet had no draw mode before it). */
#define PC_ITEM_INHERIT 0xffff
#define PC_ITEM_MODE(page) (((page) & 0x9ff) | 0x200)
/* A colour as the items take it: 0xBBGGRR, each channel cut to a byte. */
#define PC_RGB(r, g, b) (((r) & 0xff) | ((g) & 0xff) << 8 | ((b) & 0xff) << 16)
#define PC_GREY(v) (((v) & 0xff) * 0x010101)

enum { PC_ITEM_PHOTO_HUD = 1, PC_ITEM_PHOTO_TIMER, PC_ITEM_PHOTO_WORD, PC_ITEM_PHOTO_GAME2D };
/* The photo layer a kind's drawing belongs to (0: none, always drawn): one sorting for the classic sites' items
 * (classic_bridge.c pc_classic_site) and the presenter's records (gpu_hw_photo.inc: the figure as the model, the
 * gauges, the target rows), so nothing drawn for the HUD escapes a hidden HUD. `kind` is a classic kind (hud.h's
 * PC_HUD_* have the same numbers) or a record's own (ui_damage.h PC_UI_*, from 1024: the dialogue, the fades, the
 * title's and menus' text: the game's 2D). The menus, the map and the port's own notices are no layer's. */
static inline int pc_photo_layer_of(int kind)
{
    if (kind >= 1024)
        return PC_ITEM_PHOTO_GAME2D;
    if (kind == PC_CLASSIC_TIMER)
        return PC_ITEM_PHOTO_TIMER;
    if (kind == PC_CLASSIC_ACTOR_WORD)
        return PC_ITEM_PHOTO_WORD;
    if (kind == PC_CLASSIC_MINIMAP || kind == PC_CLASSIC_EMOTE || kind == PC_CLASSIC_TEXT_FRAME
        || kind == PC_CLASSIC_TEXT_BAND || kind == PC_CLASSIC_BOX_TEXT || kind == PC_CLASSIC_IMAGE)
        return PC_ITEM_PHOTO_GAME2D;
    if ((kind >= PC_CLASSIC_STATUS && kind <= PC_CLASSIC_DAMAGE)
        || (kind >= PC_CLASSIC_GAUGES && kind <= PC_CLASSIC_ABILITY_ICONS)
        || kind == PC_CLASSIC_STATUS_PANEL || kind == PC_CLASSIC_TARGET_ROW
        || kind == PC_CLASSIC_TARGET_LINE || kind == PC_CLASSIC_TARGET_MARKER)
        return PC_ITEM_PHOTO_HUD;
    return 0;
}

/* What a game printer set a sprite as (B8), from the printer's own arguments only, never from a setting, a font or a render (it is saved
 * state with its item: a frame kept, rewound or restored keeps it): the character (Unicode), its style (ui_text.h PC_UI_TEXT_*), its string
 * (pc_frame_text_string: the glyphs one call of a printer set), the game's advance, the printer's word on its line's alignment
 * (PC_TEXT_ALIGN_*; 0 none); a font cell's glyph (0-377: a bank of 189 each; -1 none) and the row of a strip-drawn one (-1: the whole cell).
 * set 0: no printer said. */
typedef struct {
    unsigned codepoint, string;
    short glyph;
    signed char strip;
    unsigned char style, advance, align, set;
    unsigned char list; /* which list or text box it is of (ui_text.h PC_TEXT_LIST_*; 0: not said) */
} pc_item_text;

enum { PC_ITEM_PLACEMENTS = 5 }; /* the combinations of the settings an item's placement can differ by (draw_items.c placement_case) */

typedef struct {
    unsigned char kind;  /* PC_ITEM_* */
    unsigned char verts; /* polygon: 3 or 4 */
    unsigned short flags; /* PC_ITEM_* flags */
    unsigned short group; /* items added as one run share it; 0: none */
    unsigned short mode; /* see PC_ITEM_MODE */
    unsigned short clut; /* textured: the CLUT word (y << 6 | x >> 4) */
    unsigned short call; /* a record's call it draws (MENUF: 1 + its index in pc_classic_menuf; ui_traced.c places its quads), 0 none */
    int depth; /* sort key: larger first (see above) */
    short x[4], y[4]; /* polygon corners; a rectangle's top left is x[0], y[0] */
    short w, h;       /* a rectangle's size */
    unsigned char u[4], v[4]; /* textured: texel at each corner (a sprite's top left is u[0], v[0]) */
    unsigned char rgb[4][3];  /* colour per corner; a flat item's is rgb[0] */
    pc_tex_window tw;         /* the window's box when it sets one (pc_item_window; tex_window.h; none: the whole page) */
    unsigned native_list;     /* PC_ITEM_NATIVE: the list's id */
    int native_first, native_count; /* PC_ITEM_NATIVE, translucent: its entries */
    unsigned short after;     /* PC_ITEM_AFTER: the draw mode word's bits */
    unsigned short before;    /* PC_ITEM_BEFORE: likewise */
    unsigned short opacity;   /* PC_ITEM_OPACITY */
    float fade_y[2];          /* PC_ITEM_FADE: the two screen lines (draw coordinates, fractions of a pixel too) the opacity is given at */
    unsigned char fade_a[2];  /* PC_ITEM_FADE: the opacity (0..255) at each; past them the nearer one's */
    /* PC_ITEM_ANCHORED: the viewport layer the frame's ranges gave it under each combination of the settings that gate layers
     * (draw_items.c placement_case: the widescreen layout off; on with the widescreen scene and menu_slide each off or on), 0 none,
     * and the items in the range that gave it (the innermost range wins). Every combination is kept whatever the settings are (the
     * item list is the game's memory: a display setting must not change it); pc_frame_item_placement draws with the settings' own. */
    unsigned char anchor[PC_ITEM_PLACEMENTS];
    unsigned short anchor_span[PC_ITEM_PLACEMENTS];
    float sub[3];             /* has_sub: where it lies past the whole pixels of its corners, in game pixels: x, the top's y, the bottom's y */
    unsigned char has_sub;
    unsigned char photo_layer; /* visibility of this item in a held presentation */
    float wire[4];            /* PC_ITEM_WIRE */
    float span[5];            /* PC_ITEM_SPAN: the row's length (x1 - x0) and how its ends join the rows above and below: top left, top right, bottom left, bottom right */
    pc_item_text text;        /* a printer's glyph (above) */
} pc_item;
/* An item's texture window: its box when it sets one, NULL when it leaves the window as it is; and setting it. The one place the flag is
 * read or set (ps1_address_lint counts its uses: a reader that wants the window asks here). */
static inline const pc_tex_window* pc_item_window(const pc_item* it) { return it->flags & PC_ITEM_WINDOW ? &it->tw : NULL; }
static inline void pc_item_set_window(pc_item* it, pc_tex_window tw) { it->flags |= PC_ITEM_WINDOW, it->tw = tw; }
pc_view_placement pc_frame_item_placement(const pc_item* item);

/* The line item `it` takes the ends set by pc_frame_wire_next (if any). */
void pc_frame_wire_take(pc_item* it);

/* The sky (draw_items.c "The sky", sky_native.inc): the game says which sky the room shows and what drives it; the renderer makes the
 * polygons. Each makes one PC_ITEM_SKY item (0 when the frame is full). The caller places it (pc_frame_place) where the sky's polygons were
 * linked. pc_sky_sphere: the gradient sphere's five ring colours (0x00BBGGRR, zenith to nadir) and the view whose rotation turns it
 * (vs_gte_view, gte_value_core.h). pc_sky_flat: a texel of a page stretched over the view, tinted. pc_sky_panorama: a layout (its width,
 * height, a word, then its tiles of 24 bytes), the page and CLUT, the scroll in pixels and the camera's roll as cos and sin (4.12). */
int pc_sky_sphere(const int colour[5], const void* view);
int pc_sky_flat(int rgb, int page, int clut, int u, int v);
int pc_sky_panorama(const void* layout, int page, int clut, int scroll_x, int scroll_y, int roll_cos, int roll_sin);
/* The renderer's sky state as JSON (RPC sky). */
int pc_sky_json(char* out, int size);
/* Tuning: the dome's size about the eye (1: the game's) and the pixels it is moved down. */
extern float pc_sky_dome_scale, pc_sky_dome_lift;

/* The room's weather (T24, weather_native.inc). The game moves the particles (its own state: where they are, when they land or are recycled)
 * and says where each sparkle is: pc_weather_sparkle stages one (its screen place, its depth z, its place a frame before, whether its slot
 * is odd), pc_weather_sparkles_end makes the one PC_ITEM_WEATHER item (0 when the frame is full) from those and the room's fade; the
 * caller places it where the tiles were linked. The renderer makes the tiles: sizes, brightness with the fade, the trail, the culls. */
void pc_weather_sparkle(int x, int y, int z, int prev_x, int prev_y, int odd);
int pc_weather_sparkles_end(int fade);
/* Rain (weather kind 1): pc_weather_view takes the camera's view (vs_gte_view, the game's projection included) the frame's drops are
 * projected through; pc_weather_drop is one falling drop (its world place and the place a wind step back: the line between their
 * projections), pc_weather_splash one landed drop (its world place and the frame of the splash strip). Each makes one PC_ITEM_WEATHER
 * item (0 when the frame is full) that the caller places at the drop's depth slot; `hidden` leaves it out of the hardware picture (what
 * room geometry hides). The renderer projects and builds the line or the quad at the draw. */
void pc_weather_view(const void* view);
int pc_weather_drop(const short pos[3], const short back[3], int hidden);
int pc_weather_splash(const short pos[3], int frame, int hidden);
/* Snow (kind 2): pc_weather_flake is one flake (its world place; `dx`, `dy` the second tile's offset from the first; `flags` bit 0 the
 * first tile, bit 1 the second, bit 2 the first is 2 pixels square, bit 3 the second is; `grey` the grey of a landed flake's single tile,
 * 255 for a falling one's). The renderer projects the place the way the game's anchored 2D is (not narrowed in widescreen) and makes
 * the tiles. */
int pc_weather_flake(const short pos[3], int dx, int dy, int flags, int grey);
/* Streaks (kind 4): pc_weather_streak is one falling particle (its world place): a semi-transparent shaded quad from its projection to
 * the projection of the place 192 lower, widened at its head, both projected the way the game's anchored 2D is. */
int pc_weather_streak(const short pos[3]);
/* The box around a free camera (weather_native.inc): while a free camera flies, the rain, snow and streaks are the renderer's own particles
 * in a box about the camera, as dense per volume as the game's pool is at the game's camera; the game's items fade out and the box's in.
 * pc_weather_pool is the game's pool as the box takes it: `kind` the game's weather kind (1 rain, 2 snow, 4 streaks), the pool's size, the velocity of a visible
 * particle a tick, the ticks this game frame ran. It makes one PC_ITEM_WEATHER item the caller places. */
int pc_weather_pool(int kind, int count, const int vel[3], int ticks);
/* A held photo render's box (gpu_hw_photo.inc): pc_weather_photo_view gives the box's count now and whether the reference box on the view
 * is asked for, and sets the RPC's blend to the view's (1 moved, 0 not) without touching the game's handover; pc_weather_photo_drawn
 * reports the render's box particles on the view and the reference box's (-1: not measured). */
void pc_weather_photo_view(int moved, int* total, int* measure);
void pc_weather_photo_drawn(int drawn, int reference_here);
int pc_weather_json(char* out, int size);
extern float pc_weather_box_size, pc_weather_box_density, pc_weather_box_fade;
extern float pc_weather_density, pc_weather_size, pc_weather_brightness;

/* The talk bubbles (T24, bubble_native.inc). The game stages each face cell of a box's frame (pc_bubble_cell: a triangle or quad's corners,
 * x low and y high words), then pc_bubble_commit takes them as the frame's cells (0: none) and pc_bubble_item makes the box's two parts over
 * them: the faces (part 1, `rgb` the brightness colour 0xBBGGRR) and the shadows (part 2); the caller places each (pc_frame_place) where
 * its polygons were linked. The renderer makes the textured polygons, the shadows and their outlines at the draw. */
void pc_bubble_cell(int verts, const int xy[4]);
void pc_bubble_edge(int from, int to); /* an outline edge of the frame, staged before the cells: drawn in the faces' item, after them */
int pc_bubble_commit(int* first, int* count);
int pc_bubble_item(int first, int count, int part, int rgb);
int pc_bubble_json(char* out, int size);
/* Tuning: the shadow's offset in pixels (the game's: 2, 2), its colour and its outline's (0xRRGGBB; the game's: black) and the outline's width in pixels (1: lines). */
extern int pc_bubble_shadow_dx, pc_bubble_shadow_dy, pc_bubble_shadow_color, pc_bubble_outline_color, pc_bubble_outline_width;

/* The effect primitives (T24, prim_native.inc). The effect plugins' shared renderers project their control points and hand the result over as
 * ONE item (PC_ITEM_PRIM) instead of one item per polygon; the renderer makes the polygons at the draw, each in the ordering-table slot it had.
 * A patch: `rows` x `cols` projected points (`sxy` the GTE's screen word, `otz` its depth; `stride` ints from a row to the next); the cells are the
 * quads between neighbours (the last column joins the first when `wrap`; `transposed` swaps corners 1 and 2 and the texel axes), coloured by
 * `row_rgb` (a colour word a point row; `flat`: row_rgb[0] alone, a flat-coloured textured polygon), textured by `ua`/`ub` (u at the left and
 * right of a cell column) and `va`/`vb` (v at the top and bottom of a cell row); a cell's slot is the mean of its four depths plus `depth_add`,
 * culled outside (near_clip, 0x800), then mapped by `depth_mode` (the grids' 0 as is, 1 the far slot, 2 to 4 fixed slots, 5 sixteen nearer). */
typedef struct {
    int rows, cols, stride;
    const int *sxy, *otz;
    int wrap, transposed, flat;
    const int* row_rgb;
    const unsigned char *ua, *ub, *va, *vb;
    int tpage, clut, depth_add, depth_mode, near_clip;
    /* The control points as the game had them (set by vs_effect_patch): `vertices` rows x cols points of four shorts (x, y, z, pad; `stride` points a
     * row) in the space `view` (a vs_gte_view) takes to the camera, and `owner`, which effect the patch is the shape of (the shape's key from one
     * game frame to the next: its previous shape is where the display's in-between frames start). With them the renderer draws the cells as
     * world-space polygons, from the camera it draws with (effect_native.c pc_effect_patch_native); without, from the projected points. */
    const short* vertices;
    const void *view, *owner;
    int plain; /* untextured: the cells are flat or shaded colour, the page only names the blend mode */
    const void* source; /* identity of this grid inside its effect, for projected cells */
    /* A ring's parameters (vs_effect_patch_ring): the points above are the ring built from them. With them the renderer keeps the ring as state
     * (centre, radii, heights, angles) and builds the points at the display's own instant, so a ring turning fast turns along its arc. */
    const struct pc_ring* ring;
    /* A grid's parameters (vs_effect_patch_grid): the points above are the grid built from them. With them the renderer evaluates the waves at the
     * display's own instant, so a wave keeps its height between game frames where blended points flattened it. */
    const struct pc_grid* grid;
} pc_patch;
/* A ring of up to 5 rows of up to 16 columns, in the space `view` takes to the camera: the point of row r, column c is `centre` plus
 * (radius[r] cos(a), height[r], radius[r] sin(a)) for a = angle[c] + twist[r] (angles in 4096ths of a turn, unwrapped; the twist is a row's
 * turn about the axis, 0 for a ring and a row's own for a rotating surface). */
typedef struct pc_ring {
    short centre[3];
    int radius[5], height[5], twist[5];
    int angle[16];
} pc_ring;
/* A grid of 9 x 9 points (grids.h), in the space `view` takes to the camera: the point of row r, column c is
 * (x[c] + amplitude[0] sin(a), y, z[r] + amplitude[1] cos(b)) for a = phase[0] + r row_step[0] + c column_step[0] and b = phase[1] + r row_step[1] +
 * c column_step[1] (angles in 4096ths of a turn; the base phases as the game keeps them, wrapping at 16 bits). */
typedef struct pc_grid {
    int x[9], z[9], y;
    int amplitude[2], phase[2], row_step[2], column_step[2];
} pc_grid;
/* The native shape of a patch (effect_native.c): the cells as world-space polygons of an effects list, which `pc_effect_patch_native` fills (its entries in the order `order` names the cells in: the order the table draws them). */
int pc_effect_patch_native(const pc_patch* p, const unsigned char* order, unsigned* list, int* first);
/* One patch as one item and one marker placed in the table `ot` (a game's: ot + the cell's slot; NULL: a frame of items alone); 0 when the frame is full. */
int pc_prim_patch(const pc_patch* p, unsigned* ot, unsigned** cursor);
/* The effect plugins' staged geometry (trails, the particles' ribbons and lines, the ten-vertex meshes): the game hands over its points in the world and
 * what it makes of them, the renderer makes the polygons at the draw, from the camera that looks; each is a cell of the next batch, kept at the slot the game
 * gave it. pc_prim_commit_owned makes the staged cells one item and one marker (0: none staged), drawn from an effects list (`owner` is the effect, the key of
 * the batch's shape the frame before, which the display's in-between frames blend from); a batch the renderer cannot put in the world is not drawn.
 *
 * A polygon: its corners' points (`verts` short vectors in the space `view` takes to the camera), their texels (u, v), colour words, the PC_ITEM_* flags,
 * texture page and CLUT, at the slot `depth`. 0: the stage is full. */
int pc_prim_stage_polygon(const void* view, const short* const* corner, int verts, const unsigned char (*uv)[2], const int* rgb, int flags, int mode, int clut, int depth);
/* The cell staged last, a polygon of four corners, stands at these places of the world instead (unrounded). */
void pc_prim_stage_corners(const float (*corner)[3]);
/* The cell staged last once more, closed up at a point of the world and without colour: a batch keeps its number of cells. 0: the stage is full. */
int pc_prim_stage_closed(const float* point);
/* The cell staged last is blended as the effect `effect` (blend_style.h pc_blend_effect) has it. */
void pc_prim_stage_blend(int effect);
/* The corners `corners` (bits) of the cell staged last stand on the bone `bone` of instance `instance` of the object list `list`, at the display's instants too. */
void pc_prim_stage_carried(int corners, unsigned list, int instance, int bone);
int pc_prim_commit_owned(const void* owner, unsigned* ot, unsigned** cursor);
/* A ribbon: samples along a line in the world and its width in pixels at each. The renderer projects the samples at the draw and makes a quad of each
 * drawn segment: its edges at a sample are `width` pixels each side of the sample's projection, across the ribbon's direction on the screen there (the
 * segment's at the ends, and within the ribbon as `join` says), so the ribbon faces whichever camera looks and keeps its width. */
enum {
    PC_RIBBON_SHORTER = 1, /* join: within the ribbon, the mean of the two segments' angles, the shorter way round (the trails) */
    PC_RIBBON_MEAN = 2, /* ... the plain mean of the two angles (the particles' ribbons: a turn past a half has its edges crossed); neither: each segment its own (lines) */
    PC_RIBBON_WHOLE = 16, /* the game's fixed point: angles in 4096ths of a turn (the mean rounded toward zero), the offsets in whole pixels rounded down */
    /* (the renderer's own: the segment has a sample before it, after it) */
    PC_RIBBON_BEFORE = 4,
    PC_RIBBON_AFTER = 8,
};
#define PC_RIBBON_HIDDEN (-0x7fffffff - 1) /* a segment's slot: not drawn */
typedef struct {
    const short* point; /* the sample: a short vector in the space the ribbon's view takes to the camera; what blends between game frames */
    int sxy; /* where the game frame drew it: the GTE's screen word (x in the low half, y in the high) of the sample, or of where the tick's random
              * jitter along the curve put it (a particle ribbon's); held until the next game frame as pixels from the point's projection */
    float width; /* pixels each side */
    int rgb, u; /* colour word, texel column */
} pc_ribbon_sample;
typedef struct {
    const void* view; /* a vs_gte_view */
    const pc_ribbon_sample* sample;
    int count;
    const int* depth; /* each segment's slot (count - 1), or PC_RIBBON_HIDDEN */
    int join, flags, mode, clut; /* PC_RIBBON_*; PC_ITEM_* (textured, shaded, semi-transparent); texture page; CLUT */
    int v_plus, v_minus; /* the texel rows of the edges (the + side is the one the angle points to) */
} pc_ribbon;
int pc_prim_stage_ribbon(const pc_ribbon* ribbon);
/* A batch's cell in the world (effect_native.c pc_effect_batch_native fills the effects list from them, its entries in the order `order` names the cells in). */
typedef struct {
    float world[4][3]; /* a polygon's corners; a ribbon's: the segment's two samples, then the sample before the first and after the second (or the segment's own) */
    float jitter[4][2]; /* a ribbon: each sample's jitter, in pixels of the game's screen (where the game frame drew it from the point's projection at its camera) */
    float width[2]; /* a ribbon: the pixels each side of the segment's two samples */
    unsigned char ribbon, join; /* a ribbon's; its PC_RIBBON_* bits */
    unsigned char u[4], v[4], rgb[4][3]; /* a ribbon's corners: 0 and 2 the first sample's (+ and - edges), 1 and 3 the second's */
    unsigned char verts;
    unsigned char blend_effect; /* pc_blend_effect (blend_style.h), one a batch */
    unsigned char carried; /* the corners (bits) that stand on a drawn bone (render_instance.carried): of this list's instance */
    unsigned short flags, mode, clut;
    unsigned carried_list;
    int carried_instance, carried_bone;
} pc_native_cell;
int pc_effect_batch_native(const void* owner, const pc_native_cell* cells, int count, const int* order, unsigned* list, int* first);
/* The renderer's primitives as JSON (RPC prims). The effect colour scale (1: as the plugins built it). */
int pc_prim_json(char* out, int size);
extern float pc_effect_brightness;
/* Lua's retained primitives (rood.effects): world points (short x, y, z), projected through the battle camera each frame. A patch: `world` rows * cols
 * points row by row; the texel rectangle (u0, v0, uw, vh) spread over its cells. Quads: four world corners each, `uv` (u0, v0, u1, v1) and `rgb` a quad. */
typedef struct {
    int rows, cols, wrap, flat, tpage, clut, depth_add;
    const int* row_rgb;
    int u0, uw, v0, vh;
    const short (*world)[3];
} pc_lua_patch;
typedef struct {
    int count, tpage, clut, textured;
    const short (*world)[3];
    const unsigned char (*uv)[4];
    const int* rgb;
} pc_lua_quads;
int pc_prim_lua_patch(const char* id, const pc_lua_patch* p);
int pc_prim_lua_quads(const char* id, const pc_lua_quads* q);
void pc_prim_lua_remove(const char* id);
void pc_prim_lua_remove_prefix(const char* prefix); /* every id that starts so (a plugin's unload) */
void pc_prim_lua_clear(void);
unsigned* pc_prim_lua_flush(unsigned* packet, unsigned* ot, const void* view, int near_clip);

/* A new frame: the previous frame's items are dropped. */
void pc_frame_begin(void);
/* The next item, zeroed with its kind and depth set; NULL when the frame is full
 * (it is logged once and the item is left out). */
pc_item* pc_frame_add(int kind, int depth);
/* Helpers for the common ones (rgb, mode and clut are cut to their fields). */
void pc_frame_tile(int depth, int x, int y, int w, int h, int rgb, int mode, int flags);
/* A full-screen fade quad of the game (item `item`, a screen quad or tile): published as its level 0..255 (white: it adds, else it subtracts; flat: the screen has no 3D under it, so the layer is the whole fade) for the present pass to draw at each image's own level, the quad itself not drawn. */
void pc_screen_fade(int item, int level, int white, int flat);
void pc_frame_sprite(int depth, int x, int y, int w, int h, int u, int v, int rgb, int clut, int mode, int flags);
/* The next polygon item of a run of one, placed in the ordering table at slot
 * `depth` of the table at `ot` with a marker packet taken from `*cursor` (the
 * packet cursor, moved past it); a NULL `ot` places nothing (a frame of items alone). When the frame is full a spare item is returned
 * that is never drawn, so the caller can fill it all the same. */
pc_item* pc_frame_poly_at(int depth, int kind, int verts, int flags, unsigned* ot, unsigned** cursor);
/* The number of items so far: the first index of the next run. */
int pc_frame_count(void);
void pc_frame_photo_layer(int first, int end, int layer);
/* The classic layer's protocol (pc/src/classic): a site is a range of items, [first, end) of the frame's
 * list. pc_frame_site sets the range of the site about to be reported (PC_CLASSIC does, around the
 * statement), pc_frame_site_range reads it. */
void pc_frame_site(int first, int end);
void pc_frame_site_range(int* first, int* end);
/* Items [first, end) are no longer drawn (kind none); how many were. Items are mutable until the frame ends. */
int pc_frame_suppress(int first, int end);
/* Items [first, end), inside a record's range, stay the game's: the walk draws them at their own place in the ordering table, and the record
 * does not hold them (this frame). */
void pc_frame_walk_own(int first, int end);
/* The items' glyphs stay the game's drawing: the text sweep (draw_items.c sweep_text) makes no text record of them. */
void pc_frame_text_leave(int first, int end);
/* Drops the items from index `count` on (a draw that was never to show, given back). */
void pc_frame_rewind(int count);
/* Whether item `index` is placed in an ordering table, and its kind. */
int pc_frame_is_placed(int index);
/* Reads (pc_frame_order, pc_frame_view_item) see the last finished frame's items while on, not the frame being built: what
 * the picture shows at a vsync is the last frame's (RPC items {kind: "panels"}). */
void pc_frame_view_last(int on);
/* Items made in drawing order, with draw mode and texture window changes between them.
 * pc_frame_run_end attaches trailing state to the run
 * (a mode set after the last primitive stays with it, a window set after it is an item of its own). A primitive's `flags` are the
 * PC_ITEM_ ones of its kind (SEMI, RAW, TEXTURED, SHADED); a textured polygon takes its page word and CLUT. The caller fills the
 * item's corners, texels and colours. NULL when the frame is full (the run is then dropped by pc_frame_run_end). */
typedef struct {
    int start, depth, mode, window, last_mode, last_window, state_after, prims, bad;
    pc_item* last;
} pc_frame_run;
void pc_frame_run_begin(pc_frame_run* run, int depth);
void pc_frame_run_state(pc_frame_run* run, int mode); /* mode: -1 left as it is */
void pc_frame_run_window(pc_frame_run* run, pc_tex_window window); /* the texture window's box (tex_window.h) */
pc_item* pc_frame_run_poly(pc_frame_run* run, int verts, int flags, int page, int clut);
pc_item* pc_frame_run_tile(pc_frame_run* run, int flags);
pc_item* pc_frame_run_line(pc_frame_run* run, int flags);
void pc_frame_run_append(pc_frame_run* run, const pc_item* primitive);
/* Returns how many items the run made (from index *first), 0 when none (nothing is kept then): in the order a frame draws items of
 * one depth (the last made first), so they draw as the run was made. */
int pc_frame_run_end(pc_frame_run* run, int* first);
/* Items [first, first + count) in the order they draw (the larger depth first, then the later submission first),
 * leaving out items that are placed in a table when `unplaced` is set; their indices go to out (at most max). */
int pc_frame_order(int first, int count, int unplaced, int* out, int max);
/* Item `index` of the list reads see (pc_frame_view_last), NULL out of range. */
const pc_item* pc_frame_view_item(int index);
/* The cells box item `index` is drawn as (a talk bubble's outline, fill and shadow), in the order they were added: at most `max`, how
 * many; 0 when it is not a box. */
int pc_frame_bubble_cells(int index, pc_item* out, int max);
#define PC_FRAME_BUBBLE_CELLS 2560 /* the most cells a box is drawn as (bubble_native.inc BUBBLE_MAX_ITEMS) */
/* Items one frame can hold, and its markers. */
#define PC_FRAME_ITEMS 8192
/* Item `index`, to read or change before the frame is drawn; NULL out of range. */
pc_item* pc_frame_item(int index);
/* The items from `first` on drawn at once (a screen that drew with DrawPrim): a run the item walk draws in the order made, before anything
 * else reaches the frame buffer or VRAM and at the latest where the game frame closes (B7: draw_items.c pc_frame_kept_close), then given
 * back. */
void pc_frame_immediate(int first);
/* The same for a run (pc_frame_run_end) of rood.classic's, drawn by depth. */
void pc_frame_immediate_run(int first);
void pc_frame_immediate_placed(int marker);
/* RPC item_draw: the items from `first` on drawn now in the order made (a draw at once), then given back (pc_frame_rewind). */
void pc_frame_draw_now(int first);
/* A claim letting a draw at once it held go (classic_parity.c): its items drawn as a run in the order made, or left out. */
void pc_frame_kept_run(int first, int end);
void pc_frame_kept_drop(int first, int end);
/* Place immediate draws until the next hold. PC_LAYER_DEFAULT clears it. */
void pc_frame_hold_layer(pc_view_layer layer);
pc_view_placement pc_frame_immediate_placement(void);
/* The key (pc_frame_item_key) of the last item from `first` that is a primitive: what ui_text keys the glyph a printer drew at once on. */
const void* pc_frame_immediate_command(int first);
/* The same for every item: commands[k] is the key of the last primitive item up to first + k (k < room). */
void pc_frame_immediate_commands(int first, const void** commands, int room);
/* An item's key (B9 S6): the item's identity, its slot in the game's frame list. What the registries and lookups that used to be keyed by
 * the command word of a primitive take for an item: the glyph and word lookups (ui_text), the sub-pixel corners (ui_upscale's precise
 * quads), the effect ranges (pc_frame_marker_span), the classic capture's anchors, the replay's keyed flag. A key is compared, or turned back
 * into the item by pc_frame_key_item, never read as words; the same handle also carries a game packet's word (a primitive's first word
 * in guest memory), which pc_frame_key_item tells apart by a range check on the list (-1: not an item). Keys of one domain order as
 * their items or packets do; two of different domains are never ordered against each other. */
const void* pc_frame_item_key(int index);
int pc_frame_key_item(const void* key);
/* The printer's tag of the item a key names (NULL: not an item, or no tag). */
const pc_item_text* pc_frame_key_text(const void* key);
/* An ordering table made (ClearOTag, ClearOTagR: `reverse`), and the order the runs placed in the table of a DrawOTag's `head` draw in. */
void pc_frame_table(const void* base, int n, int reverse);
/* The frame's ordering tables, as the game makes and draws them (boot_sdk.c): a table of `n` entries made (a `reverse` one is drawn from its last entry), and the
 * table whose first-reached entry is `head` drawn. */
void pc_frame_table_clear(unsigned* ot, int n, int reverse);
void pc_frame_table_draw(unsigned* head);
void pc_frame_splice_table(const void* at, const void* head); /* the table at `head` is walked after the entry `at` (pc_frame_table_after) */
int pc_frame_run_live(int first, int count); /* a run with an item that draws */
/* The runs placed in the table `head` lies in, in draw order (pc_frame_table_order: how many, -1 when no table holds `head`), and run `k`'s marker
 * packet, the entry it is placed at and, for a spliced table's run, the entry of the drawn table it is drawn after (else NULL). The tripwire: how many
 * slots of the table (and markers) hold a link, that is a packet written into the table by hand. */
int pc_frame_table_order(const void* head);
void pc_frame_table_run(int k, const void** packet, const void** entry, const void** at);
int pc_frame_table_check(const void* head);
/* The marker packets placed at `entry` that lie in [lo, hi), in drawing order; the runs placed at the entries [lo, hi]. */
int pc_frame_markers_at(const void* entry, const void* lo, const void* hi, const void** out, int max);
int pc_frame_runs_between(const void* lo, const void* hi, int* firsts, int* counts, int max);
/* Whether the run [first, first + count) has a native list's draw (PC_ITEM_NATIVE). */
int pc_frame_run_has_native(int first, int count);
/* Whether `packet` is a marker (pc_frame_place) and the run of items it places. */
int pc_frame_marker(const unsigned* packet, int* first, int* count);
/* A marker for a batch item (one item, `cells` cells): each cell takes the slot pc_frame_cell_depth(first, cell) says at the draw (the entry's plus it;
 * below 0: not drawn). The caller provides pc_frame_cell_depth; returns the packet cursor moved past the marker's four words. */
unsigned* pc_frame_place_cells(int first, int cells, unsigned* ot_entry, unsigned* packet);
int pc_frame_run_pages(int first, int count, unsigned current, int (*wanted)(unsigned page));
/* The item indices [*first, *end) of the markers that lie in [start, end) of packet memory (a site whose statement
 * added items by printers that place them with markers: its item range, whoever called it); 0 when none. */
int pc_frame_marker_range(const void* start, const void* end, int* first, int* last);
/* The keys (pc_frame_item_key) of the items whose marker lies in [start, end) of packet memory: [*lo, *hi); both NULL when none does.
 * For the registries that know a range of packets by address (the effect ranges). */
int pc_frame_marker_span(const void* start, const void* end, const void** lo, const void** hi);
/* The sprite items [first, first + count) drawn in the E1 word `mode`, with the CLUT word `clut`, semi-transparent when `semi`:
 * a caller restyling the text it just printed (it used to patch the printer's packets by their words). */
void pc_frame_restyle(int first, int count, int mode, int clut, int semi);
/* A printer's call: its items [first, first + count) are one group (ui_text finds a word by it), and a draw mode alone is an
 * item too (a printer with nothing to print still set its draw mode). */
void pc_frame_group(int first, int count);
/* B8: the printers' text. A string's serial (saved state): pc_frame_text_new a new one; pc_frame_text_string the open scope's
 * (pc_frame_text_begin .. _end: a printer whose glyphs come from several calls, as vs_battle_renderValue's digits), else a new one.
 * pc_frame_text_tag: item `item` is that glyph (pc_item_text). */
/* A host draw through the game's printers (the classic draw's elements, the parity gate's copy, our pages): its strings are the host's
 * (below the game's serial nothing moves); pc_frame_text_host: 0 outside one, else the frame's number (+1) the host's strings belong to. */
void pc_frame_text_host_begin(void);
void pc_frame_text_host_end(void);
int pc_frame_text_host(void);
/* The printer's pen (ui_text.c pc_text_glyph): where the last glyph left it, and its string (a new one when a glyph is set elsewhere); the
 * alignment hints. The game's printers' (pc_text_pen_game) is saved state: it numbers the strings the items' tags carry, and a rewind or a
 * state file puts it back with the items; it is defined in draw_items.c, the host's side of the engine boundary, where saved state lives. */
typedef struct {
    int valid, y, next_x;
    unsigned string;
    int align_hint; /* pc_text_align_hint: for the next glyph reported */
    int line_align; /* pc_text_line_align: for every glyph reported while a printer sets its line */
    int epoch;      /* a host pen's: the frame (pc_frame_text_host) it belongs to */
} pc_text_pen;
extern pc_text_pen pc_text_pen_game;
unsigned pc_frame_text_new(void);
unsigned pc_frame_text_string(void);
void pc_frame_text_begin(void);
void pc_frame_text_end(void);
void pc_frame_text_tag(int item, unsigned codepoint, int style, unsigned string, int advance);
void pc_item_text_tag(pc_item* it, unsigned codepoint, int style, unsigned string, int advance); /* the same by the item */
void pc_frame_mode_item(int depth, int mode);
/* The next marker index, and placement for the item runs submitted since that index. */
int pc_frame_marker_count(void);
void pc_frame_view_layer_markers(int first, pc_view_layer layer);
/* Items [first, end) drawn with an opacity that runs down the screen: `a0` (0..255) at line `y0`, `a1` at line `y1`, linearly between
 * and the nearer one's beyond, by each vertex's own line (a menu list's end rows fading out: setting menu_fade). Over the item's own
 * opacity. The hardware path's 2D opacity (draw_items.h pc_frame_opacity), one value to a vertex. */
void pc_frame_fade(int first, int end, float y0, int a0, float y1, int a1);
/* The same over the items' own extent: `a0` at the topmost line any of them covers, `a1` at the lowest. */
void pc_frame_fade_extent(int first, int end, int a0, int a1);
/* Items [first, end) drawn at `opacity` (16.16, 0x10000 opaque): a faded text box's glyphs. */
void pc_frame_opacity(int first, int end, int opacity);
/* The game's text among items first .. end (a target row's name) is (dx, dy) game pixels from where the game drew it at the game frame before:
 * its text record (draw_items.c sweep_text) is lifted by that, as the row's plate is. */
void pc_frame_text_lift(int first, int end, int dx, int dy);
/* A window of a game screen that slides (T2 slice 3): items first .. end, which the game drew this game frame (dx, dy) game pixels from where it
 * had them at the game frame before, published as records the present pass draws at each image on the straight line from there (hud_bridge.c);
 * `key` names the window. */
void pc_ui_window_moved(const void* key, int first, int end, int dx, int dy);
/* The same for a window the game draws at an offset (x, y) it steps each game frame: the offset at the game frame before is kept by `key`
 * (a window just come up is drawn where it is). */
void pc_ui_window_at(const void* key, int first, int end, int x, int y);
/* A window drawn at once (no ordering table: the file menu's panels): the draws at once between _begin and _end are the window, at (x, y) this
 * game frame; the place at the game frame before is kept by `key`, and each draw's colours: a draw whose colours change runs from the frame
 * before's at each image (hud_bridge.c). */
void pc_ui_window_now_begin(const void* key, int x, int y);
void pc_ui_window_now_end(void);
/* A pointing hand drawn at once (the file menu's): the one sprite drawn at once between _begin and _end is published as a menu hand, which the
 * present pass glides between the places the game sets it as it does the other menus' hands (gpu_hw.c draw_menu_hand), at the edge its draw
 * holds; the game's draw is left out of the hardware picture (hud_bridge.c). */
void pc_ui_hand_now_begin(void);
void pc_ui_hand_now_end(void);
/* Lines whose ends follow a moving point (the Status screen's limb leaders): items first .. end, published with their ends at the game frame
 * before (hud_bridge.c, ui_damage.h pc_ui_follow_lines); `key` names them (the limb). */
void pc_ui_follow_lines_publish(int first, int end, int key);
/* A horizontal line item drawn as one row of a filled shape (the area map's floor): the shape it has, as gpu_hw.c draws it at upscale. */
/* The unrounded ends of the line item made next (battle_helpers.c vs_battle_lineModeItem takes them). */
void pc_frame_wire_next(float x0, float y0, float x1, float y1);
/* Nothing is left pending (called after the line was drawn, whether or not it made an item). */
void pc_frame_wire_clear(void);

/* ---- The battle targeting sphere as a world object (setting native_sphere) ----
 * The game builds the sphere's wire per tick: model points turned by a matrix and moved to the target's place (BATTLE 58350.s, drawMenuTargetShape in
 * game/battle/pc). What it hands the renderer is that state, per shape (the sphere and its inner ring are two): the model points, the
 * matrix, the place, the colour and the depth rules. The line items it makes carry which segment of which shape they are (the item's
 * native_* fields, unused by a line), and the renderer draws such a line again at an image between two game frames from the two ticks'
 * records: the points, matrix and place lerped, projected by the image's camera (gpu_hw.c replay_frame). The game's own state, packets
 * and the picture at the tick are unchanged. */
#include "gpu_attr.h"
#define PC_SPHERE_POINTS 300
typedef struct {
    unsigned char on, type;
    unsigned short count;
    int divisor, bias; /* the intensity's depth rule: 32 - ((sz0 + sz1) / 4 - bias) / divisor */
    unsigned colour;   /* 0xBBGGRR, scaled by the intensity */
    float m[9];        /* the shape's rotation and scale (row-major, 1.0 = 4096 in the game's), applied to the model points */
    float origin[3];   /* where the shape is, in the world */
    short pts[PC_SPHERE_POINTS][3];
} pc_sphere_shape;
typedef struct {
    pc_sphere_shape shape[2];
} pc_sphere_state;
extern int pc_native_sphere; /* setting native_sphere (0: the stepped lines the game made) */
/* The shape `shape` (0 or 1) of this game frame: `count` points of 8 bytes (x, y, z, flags), the matrix (nine shorts, 4.12) and the place (three shorts).
 * Returns whether the native sphere takes it (the caller then tags each line with pc_frame_sphere_next). */
int pc_sphere_begin(int shape, int type, int count, const short* points, const short* matrix, const short* origin, int divisor, int bias, unsigned colour);
/* The next line item made is segment `point` (the one that ends at it) of `shape`, its intensity `intensity`. */
void pc_frame_sphere_next(int shape, int point, int intensity);
/* The segment the line item with this attribute (pc_hw_attr.sphere) is, from the shapes of the game frame being drawn. 0: there is none. */
int pc_sphere_segment(int attribute, pc_hw_sphere_seg* out);
extern int pc_frame_drawing_sphere; /* the line item being drawn: 1 + (shape * 512 + point) | intensity << 16, 0 none (boot_runtime.c hands it on as the packet's attribute) */

void pc_frame_span(int item, int length, float top_left, float top_right, float bottom_left, float bottom_right);
/* A copy of the VRAM rectangle `rect` (x, y, w, h: four shorts) to (x, y), drawn after what the top slot of the frame's table holds (the effects' texture
 * moves): a PC_ITEM_COPY item placed at the end of that slot by a marker made at `packet`. A copy with no size draws nothing. */
void pc_frame_move(unsigned* packet, const short* rect, int x, int y);
/* A drawing of shapes published as a record (ui_shapes.c, ui_damage.h pc_ui_shapes): the items made from here on are group `key`'s (a room's
 * faces and lines, one of its markers), whose shapes keep their key from one game frame to the next; the drawing area the next drawing is
 * drawn in (game pixels). */
void pc_ui_shapes_group(int key);
void pc_ui_shapes_clip(int x, int y, int w, int h);
/* ui_shapes.c: the camera the drawing that follows projects room vertices from (the game's yaw, pitch, distance, its geometry offset (16.16) and
 * lens H), and the vertices the corners of the item just drawn were projected from (a room's SVECTORs; -1: no corner). */
void pc_ui_shapes_camera(int yaw, int pitch, int distance, int ofx, int ofy, int h);
void pc_ui_shapes_refs(const void* vertices, int a, int b, int c, int d);
/* The frame's serial: the classic UI's presenters keep what they read from one game frame for the next, and the frames built are counted. */
unsigned pc_frame_serial(void);
void pc_frame_restored(void); /* the game's state was put back: the presenters' records of the frame before are not this frame's */
/* Draws the frame's items in order: what DrawOTag did for a table. */
void pc_frame_draw(void);
/* Links a marker for items [first, first + count) at the head of `*ot_entry`
 * in a packet of four words at `packet`; returns the next free word. The
 * ordering-table walk draws the run (in order among themselves) where the
 * marker is, with the drawing state in effect there. */
unsigned* pc_frame_place(int first, int count, unsigned* ot_entry, unsigned* packet);

/* How far the system loaded the image from its link addresses (0 for an image at them): a code address less it is the
 * address the binary's symbols give (nm), as the censuses that name their callers print them. */
unsigned long long pc_image_load_bias(void);

#ifdef __cplusplus
}
#endif
#endif
