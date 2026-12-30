/* Modern menus: the live model host (model_host.c), shared by the screens that show a game model
 * in a column of their layout: the Ashley tab (ashley_bridge.c: Ashley's menu clone) and the
 * Score screen's Bestiary (bestiary_bridge.c: a foe's ZUD through MENU9's own loader). Both draw
 * the model the way MENU4 / MENU9 do, through MAINMENU's actor preview in actor slot 1, with the
 * world frozen meanwhile; the presenters light it with the menu's studio rig (theme.json
 * "menu_model_light", menu_light.h) and show the picture of the world they kept behind it.
 *
 * What the host does, per screen (its own pc_ui_model_host):
 *   freeze   the world frozen (vs_field_setFieldRenderingEnabled(0)), the field HUD's status
 *            line off, the window's resolution asked for (pc_hw_detail_view); the values before
 *            kept for thaw
 *   place    the preview stood at Ashley's place in the room (the room's light, with the studio
 *            rig off, lights it as it lights him), the game's rim copy dropped (the studio rig has
 *            its own)
 *   turn     the right stick (the camera stick's settings) and the shell's drag
 *   draw     the back tile, then the orbit camera about the preview (MENU4's _drawScreen with its
 *            xOffset 0) at the screen's framing (theme.json "model", per kind: below), drawn with
 *            vs_menu_frameworkDrawActorPreview; the world's camera, view, projection distance and
 *            origin given back right after
 *   thaw     everything freeze took, given back
 * The build and the release are the screen's (the preview's own loaders). The backdrop wait and
 * the back tile's tag (pc_ui_ashley_ot_model, read by the presenters) are shared: one model shows
 * at a time.
 *
 * Framing (theme.json "model": "ashley", "bestiary"; pc_ui_theme_model_framing):
 *   fill              the model's height on screen as a share of the column's
 *   reference_height  the model's height in PS1 lines at projection distance 512 from its
 *                     record's menu camera distance (Ashley: 145, measured on MENU4's Status
 *                     screen); the projection distance that gives `fill` follows from it
 *   look_up           the outline's centre below the look-at point, as a share of the height
 *   yaw_start         the orbit's yaw when a view starts (4096 = a turn)
 *   pitch_max         the highest the view rises (0 level .. 1024 straight down)
 *   distance_min/max  the orbit's radius (the record's menuCameraDistance * 4) clamped, as MENU9
 *                     clamps it (0: not clamped) */
#ifndef PC_UI_MODEL_HOST_H
#define PC_UI_MODEL_HOST_H

#ifdef __cplusplus
extern "C" {
#endif

enum { PC_UI_MODEL_KIND_ASHLEY, PC_UI_MODEL_KIND_BESTIARY, PC_UI_MODEL_KINDS };

typedef struct {
    float fill, reference_height, look_up;
    int yaw_start, pitch_max;
    int distance_min, distance_max;
} pc_ui_model_framing;

/* The framing's defaults: Ashley's are the values MENU4's view was measured with; the Bestiary's
 * yaw, pitch range and radius clamp are MENU9's (_cameraAngles.vy 0x100 in our orbit's terms,
 * vx 0..0x400, _cameraDistance 0x280..0x1800). */
static inline void pc_ui_model_framing_defaults(int kind, pc_ui_model_framing* f)
{
    f->fill = 0.8f;
    f->reference_height = 145.0f;
    f->look_up = 0.09f;
    f->yaw_start = 0xB00; /* MENU4's _xPos: ONE / 16 * 11 */
    f->pitch_max = 896;
    f->distance_min = f->distance_max = 0;
    if (kind == PC_UI_MODEL_KIND_BESTIARY) {
        f->yaw_start = 0xD00; /* MENU9's vy 0x100: its camera at (sin vy, -cos vy), ours at (cos yaw, sin yaw) */
        f->pitch_max = 0x400;
        f->distance_min = 0x280;
        f->distance_max = 0x1800;
    }
}

/* The live framing (ui_theme.cpp: theme.json "model", reloaded with the theme). */
void pc_ui_theme_model_framing(int kind, pc_ui_model_framing* out);

#ifdef __cplusplus
}
#endif

#ifndef __cplusplus
/* The game side (C, battle builds): needs the game's headers before it (model_host.c's). */
#ifdef PC_UI_MODEL_HOST_GAME
typedef struct {
    int kind;                /* PC_UI_MODEL_KIND_* (its framing) */
    int yaw, pitch;          /* the orbit (4096 = a turn) */
    float yaw_frac, pitch_frac;
    unsigned vsync;          /* pc_vsync_count at the last turn */
    float rect[4];           /* layout units: the screen's model column */
    int frozen_by_host;      /* freeze ran, thaw not yet */
    /* the world's: backed up before each draw, restored after it and at thaw */
    MATRIX view, view_copy;
    vs_camera_t camera;
    int projection;
    char frozen, status_line; /* vs_field_isFieldRenderingEnabled and vs_battle_hudStatusIconsHidden before freeze */
    SVECTOR spot;            /* where the preview stands: Ashley's place in the room */
    int backdrop_ticks, backdrop_need, backdrop_seen; /* this host's backdrop wait (one host's reset is not another's) */
} pc_ui_model_host;

/* The view starts over: the kind's yaw_start, level. */
void pc_ui_model_host_reset_view(pc_ui_model_host* h);
/* Freeze the world for a build (see the file comment); the world's view backed up. */
void pc_ui_model_host_freeze(pc_ui_model_host* h);
/* Everything freeze took, given back (nothing when not frozen). */
void pc_ui_model_host_thaw(pc_ui_model_host* h);
/* The preview just built in actor slot 1: stood at Ashley's place, its rim copy dropped. */
void pc_ui_model_host_place(pc_ui_model_host* h);
/* The back tile for this frame (the presenters show the kept world there). */
void pc_ui_model_host_clear_behind(void);
/* One tick's turn (stick and the shell's drag), the back tile and the draw in h->rect. */
void pc_ui_model_host_draw(pc_ui_model_host* h);

/* The game heap, in heap units (VS_HEAP_UNIT bytes): what vs_main_allocHeapKind takes for `size` bytes, the
 * largest free block, and whether a load of `units` fits: in the largest free block, or in what the heap
 * grows by when a request does not fit (main.c _growHeap, inside its reservation). */
unsigned pc_ui_model_host_heap_units(unsigned size);
unsigned pc_ui_model_host_heap_largest(void);
int pc_ui_model_host_heap_fits(unsigned units);

/* The backdrop wait: a build waits (at most a few ticks) for a picture of the world kept with the
 * field HUD slid out (the presenters keep none once the model shows). reset: a session starts
 * over; ready: the wait is over (1), recording what it saw for pc_ui_ashley_backdrop_built.
 * The wait is each host's own (its ticks and the count it asked for are in the host): the Ashley tab's
 * per-tick reset does not touch a Bestiary viewer's. */
void pc_ui_model_host_backdrop_reset(pc_ui_model_host* h);
int pc_ui_model_host_backdrop_ready(pc_ui_model_host* h);
void pc_ui_model_host_backdrop_built(pc_ui_model_host* h);
#endif
#endif

#endif
