/* Modern menus: the live model host (model_host.h), the game side shared by the Ashley tab
 * (ashley_bridge.c) and the Score screen's Bestiary (bestiary_bridge.c). Battle builds. */
#include "pc/src/fixed_angle.h"
#include "pc/src/game_clock.h" /* game time: pc_clock_seconds */
#include "pc/src/gte_value_core.h"
#include "../view.h"
#include "common.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/2842C.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/3A1A0.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "../../../pc/src/game/MENU/MAINMENU.PRG/224.h"
#include "../../../pc/src/game/SLUS_010.40/main.h"
#include "scratch.h"
#include "gpu.h"
#include "../../../pc/src/game/spriteItem.h"
#include "../camera_stick.h"
#include "ui_shell.h"
#include <libgte.h>
#define PC_UI_MODEL_HOST_GAME
#include "model_host.h"

extern int vs_field_isFieldRenderingEnabled; /* BATTLE 146C.c: the world runs (vs_field_setFieldRenderingEnabled) */
extern MATRIX vs_render_cameraBasisMatrix; /* vs_render_buildCameraViewMatrix writes the view's rotation here too */
extern vs_main_HeapHeader heapA; /* main.c: the game heap's free list (vs_main_allocHeapKind) */
extern unsigned pc_vsync_count(void) __attribute__((weak));
extern int pc_window_stick(float out[2]) __attribute__((weak)); /* gamepad right stick and keys */
extern int pc_rpc_stick(float out[2]) __attribute__((weak));    /* RPC input {right_stick} */
/* gpu_hw.c: the internal resolution at least the window's while the model shows */
extern void pc_hw_detail_view(int on) __attribute__((weak));

/* Layout (y) units per PS1 screen unit: 720 / 240 lines. In x the same:
 * 960 / 320 in 4:3, and in 16:9 the GTE narrows X by 3/4 about the screen
 * centre (PsyX_GTE.cpp) on a 1280-wide layout: 4 * 3/4. */
#define LAYOUT_PER_PIXEL 3.0f

void pc_ui_model_host_reset_view(pc_ui_model_host* h)
{
    pc_ui_model_framing f;
    pc_ui_theme_model_framing(h->kind, &f);
    h->yaw = f.yaw_start & 0xFFF;
    h->pitch = 0;
    h->yaw_frac = h->pitch_frac = 0;
}

static void backup_world_view(pc_ui_model_host* h)
{
    h->view = vs_view.viewMatrix;
    h->view_copy = vs_render_cameraBasisMatrix;
    h->camera = vs_view.camera;
    h->projection = vs_main_projectionDistance;
}

static void restore_world_view(pc_ui_model_host* h)
{
    vs_view.camera = h->camera;
    vs_view.viewMatrix = h->view;
    vs_render_cameraBasisMatrix = h->view_copy;
    vs_battle_setProjectionDistance(h->projection);
    vs_gte_set_projection_origin(160, 112);
}

void pc_ui_model_host_freeze(pc_ui_model_host* h)
{
    if (h->frozen_by_host)
        return;
    backup_world_view(h);
    h->frozen = vs_field_isFieldRenderingEnabled != 0;
    h->status_line = vs_battle_hudStatusIconsHidden;
    vs_field_setFieldRenderingEnabled(0);
    vs_battle_hudStatusIconsHidden = 1;
    /* Drawn from the next tick at the window's resolution: this frame
     * (the back tile only) takes the change. */
    if (pc_hw_detail_view)
        pc_hw_detail_view(1);
    h->vsync = pc_vsync_count ? pc_vsync_count() : 0;
    h->frozen_by_host = 1;
}

void pc_ui_model_host_thaw(pc_ui_model_host* h)
{
    if (!h->frozen_by_host)
        return;
    if (pc_hw_detail_view)
        pc_hw_detail_view(0);
    restore_world_view(h);
    /* The world as it was before freeze; but a world that was already frozen by another owner (the
     * Score screen freezes it for itself) and that owner let run meanwhile (its close comes before
     * the Bestiary's teardown on the same tick) stays running: never frozen again for nobody. */
    if (h->frozen || !vs_field_isFieldRenderingEnabled)
        vs_field_setFieldRenderingEnabled(h->frozen);
    vs_battle_hudStatusIconsHidden = h->status_line;
    h->frozen_by_host = 0;
}

/* The orbit camera: MENU4 _drawScreen with its xOffset 0 (the look-at point
 * on the model's axis), so the model sits at the geometry offset; about the
 * preview's place (pc_ui_model_host_place), where MENU4 looks at the origin.
 * z: the record's menuCameraDistance (the radius is z * 4), or the radius
 * clamped by the framing (MENU9's limits), divided by 4. */
static void place_camera(pc_ui_model_host* h, int z)
{
    D_800F4538_t* clone = vs_actors_actorRecords[1];
    vs_camera_t* camera = &vs_view.camera;
    int x = clone->menuCameraHeightOffset;
    int t;

    camera->lookAt.vx = h->spot.vx * ONE;
    camera->lookAt.vy = h->spot.vy * ONE - (x * ONE / 2);
    camera->lookAt.vz = h->spot.vz * ONE;
    camera->position.vx = camera->lookAt.vx + ((vs_core_mathCosineQ12(h->yaw) * vs_core_mathCosineQ12(h->pitch)) >> 0xA) * z;
    camera->position.vy = camera->lookAt.vy - vs_core_mathSineQ12(h->pitch) * z * 4;
    t = ((vs_core_mathSineQ12(h->yaw) * vs_core_mathCosineQ12(h->pitch)) >> 0xA) * z;
    camera->position.vz = camera->lookAt.vz + t;
    camera->angles.vx = camera->angles.vy = camera->angles.vz = 0;
    camera->farClip = ONE;
}

/* The preview where Ashley stands (vs_menu_frameworkResetActorPreviewPose puts it at the world's
 * origin, and MENU4's camera looks there). The renderer lights the model
 * with its studio light (pc_hw_present_menu_studio); with that off
 * (RPC graphics menu_studio 0) in world space, as the field: the room's
 * lights, shadows, global illumination and haze about Ashley's place light
 * the preview as they light him (the origin is anywhere in a room, often
 * outside it: dark, or in a wall). The orbit (place_camera) circles the same
 * place. */
static void place_clone(pc_ui_model_host* h)
{
    D_800F4538_t* clone = vs_actors_actorRecords[1];
    D_800F4538_t* actor = vs_actors_actorRecords[0];
    h->spot.vx = h->spot.vy = h->spot.vz = 0;
    if (!clone || !actor)
        return;
    h->spot.vx = actor->instance.position.vx;
    h->spot.vy = actor->instance.position.vy;
    h->spot.vz = actor->instance.position.vz;
    clone->instance.position.vx = h->spot.vx;
    clone->instance.position.vy = h->spot.vy;
    clone->instance.position.vz = h->spot.vz;
}

/* The game's rim: vs_menu_frameworkResetActorPreviewPose gives the preview a second copy of itself
 * (vs_battle_setActorEdgeHighlight: unk17FD 1, companionState = 2, -2, 2 world units off and 16 + 48
 * ordering-table entries behind; vs_menu_frameworkDrawActorPreview draws it after the preview in
 * its own colour), a lit edge where it peeks out. At the window's
 * resolution it reads as bright slivers, and the renderer lights the model
 * with a studio rig of its own (gpu_hw.c pc_hw_present_menu_studio,
 * menu_studio.glsl) with its own rim: the copy goes, as the game itself
 * drops it (30DB0.c: unk17FD 1 back to 0). */
extern int pc_hw_menu_studio __attribute__((weak)); /* gpu_hw.c */
static void no_rim_copy(void)
{
    D_800F4538_t* clone = vs_actors_actorRecords[1];
    if (clone && clone->companionSlot == 1 && &pc_hw_menu_studio && pc_hw_menu_studio)
        clone->companionSlot = 0;
}

void pc_ui_model_host_place(pc_ui_model_host* h)
{
    place_clone(h);
    no_rim_copy();
}

/* A full-screen tile behind everything this frame (the ordering table's
 * back slot, where MENU4 _drawMenuBackground links its picture): frozen, the
 * world draws nothing and the frame buffer keeps old frames (the model would
 * smear as it turns). Full width, so it covers the 16:9 view too (gpu_hw.c).
 * The theme's ground colour (ui_theme.cpp). The presenters show the
 * picture of the world they kept under the menu's ground in place of this
 * tile (gl_present.c "The modern menu's backdrop"; frames tagged through
 * pc_ui_ashley_ot_model), so the screen is see-through like the others; the
 * tile itself shows only when no picture was kept. */
static int ot_model; /* this tick's ordering table holds the tile (and the model): pc_ui_ashley_ot_model */
void pc_ui_model_host_clear_behind(void)
{
    unsigned* back = (unsigned*)((char*)vs_scratch.depthOt + 0x1FF4); /* (an item placed in the table's back slot) */
    int r, g, b;

    pc_ui_theme_ground_rgb(&r, &g, &b);
    vs_battle_tileFlatItem(back, 0, (r & 0xff) | (g & 0xff) << 8 | (b & 0xff) << 16, vs_getXY(0, 0), vs_getWH(320, 240));
    ot_model = 1;
}

/* The battle loop drew an ordering table (boot_runtime.c
 * pc_battle_frame_complete, right after its DrawOTag): 1 when it was one of
 * a model view's (the tile, the model), once. gpu_hw.c tags that frame:
 * presents that show it run the post stack neutral (the model is the only
 * 3D in it) and show the held picture of the world where the tile is
 * (gl_present.c / vk_present.c backdrop), so the screen is see-through like the
 * others while the post stack never touches the model. (The name is the
 * Ashley tab's, the first screen with a model.) */
int pc_ui_ashley_ot_model(void)
{
    int on = ot_model;
    ot_model = 0;
    return on;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* The right stick (as camera_stick.c reads it: the window's and the RPC's)
 * shaped with the camera stick's settings, plus the shell's drag. */
static void turn(pc_ui_model_host* h, int pitch_max)
{
    float stick[2] = { 0, 0 }, v[2], dx, dy, x, y, dt, step;
    unsigned t = pc_vsync_count ? pc_vsync_count() : 0, gap = t - h->vsync;
    int k, n;
    h->vsync = t;
    dt = pc_clock_seconds_f(gap < 1 ? 1 : gap > 8 ? 2 : (float)gap);
    if (pc_window_stick && pc_window_stick(v))
        stick[0] += v[0], stick[1] += v[1];
    /* The window/input recorder already combines the RPC stick. */
    if (!pc_window_stick && pc_rpc_stick && pc_rpc_stick(v))
        stick[0] += v[0], stick[1] += v[1];
    for (k = 0; k < 2; ++k)
        stick[k] = clampf(stick[k], -1, 1);
    x = pc_camera_stick_shape(stick[0], pc_camera_stick_deadzone, pc_camera_stick_curve);
    y = pc_camera_stick_shape(stick[1], pc_camera_stick_deadzone, pc_camera_stick_curve);
    if (pc_camera_stick_invert_x)
        x = -x;
    if (pc_camera_stick_invert_y)
        y = -y;
    pc_ui_shell_model_turn(&dx, &dy);
    step = pc_camera_stick_speed * (4096.0f / 360.0f) * dt;
    /* Stick right / drag right: the model turns right (its front follows the
     * pointer); stick down / drag down: the view rises above it. 1 layout
     * unit of drag = 8 angle units. */
    h->yaw_frac += -x * step - dx * 8.0f;
    h->pitch_frac += y * step + dy * 8.0f;
    n = (int)h->yaw_frac;
    h->yaw_frac -= (float)n;
    h->yaw = (h->yaw + n) & 0xFFF;
    n = (int)h->pitch_frac;
    h->pitch_frac -= (float)n;
    h->pitch += n;
    if (h->pitch < 0 || h->pitch > pitch_max) {
        h->pitch = h->pitch < 0 ? 0 : pitch_max;
        h->pitch_frac = 0;
    }
}

void pc_ui_model_host_draw(pc_ui_model_host* h)
{
    pc_ui_model_framing f;
    float W, ofx, ofy, d;
    int z;

    pc_ui_theme_model_framing(h->kind, &f);
    turn(h, f.pitch_max);
    pc_ui_model_host_clear_behind();

    /* The model column's centre as a geometry offset (layout x = W/2 +
     * 3 (sx - 160), y = 3 sy); its height sets the projection distance. */
    W = pc_view_logical_w(pc_view_n());
    ofx = 160.0f + (h->rect[0] + h->rect[2] * 0.5f - W * 0.5f) / LAYOUT_PER_PIXEL;
    ofy = (h->rect[1] + h->rect[3] * (0.5f - f.look_up * f.fill)) / LAYOUT_PER_PIXEL;
    d = 512.0f * (h->rect[3] * f.fill / LAYOUT_PER_PIXEL) / f.reference_height;

    /* The orbit's radius: the record's, clamped as the framing says (MENU9's limits). */
    z = vs_actors_actorRecords[1]->menuCameraDistance;
    if (f.distance_min > 0 && z * 4 < f.distance_min)
        z = f.distance_min / 4;
    if (f.distance_max > 0 && z * 4 > f.distance_max)
        z = f.distance_max / 4;

    /* The world's view as it is now (frozen, nothing should change it, but
     * whatever did between two ticks is what thaw gives back). Order per
     * frame: this menu tick, then vs_battle_exec's (frozen) world, which uses
     * the restored view; vs_render_buildCameraViewMatrix writes the view matrix and its copy
     * vs_render_cameraBasisMatrix, both restored right after the draw. */
    backup_world_view(h);
    vs_battle_setProjectionDistance((int)(d + 0.5f));
    place_camera(h, z);
    vs_gte_set_projection_origin((int)(ofx + 0.5f), (int)(ofy + 0.5f));
    vs_render_buildCameraViewMatrix();
    vs_menu_frameworkDrawActorPreview(&vs_view.viewMatrix);
    restore_world_view(h);
}

/* ---- the game heap ---- */

/* What vs_main_allocHeapKind takes for size bytes: heap units plus its header. */
unsigned pc_ui_model_host_heap_units(unsigned size) { return (size + VS_HEAP_UNIT - 1) / VS_HEAP_UNIT + 1; }

/* The largest free block in heap units, walking the free list as
 * vs_main_allocHeapKind does (circular through heapA, whose own size is 0). */
unsigned pc_ui_model_host_heap_largest(void)
{
    vs_main_HeapHeader* h = heapA.next;
    u_int best = 0;
    int guard;
    for (guard = 0; h && h != &heapA && guard < 0x10000; ++guard) {
        if (h->blockSz > best)
            best = h->blockSz;
        h = h->next;
    }
    return best;
}

int pc_ui_model_host_heap_fits(unsigned units)
{
    return pc_ui_model_host_heap_largest() >= units
        || (unsigned long long)vs_main_heapCapacity + (unsigned long long)units * VS_HEAP_UNIT <= ROOD_HEAP_RESERVE;
}

/* ---- the backdrop wait ---- */

/* The presenters keep a picture of the world on each world present while
 * the menu is up and show it, under the menu's ground at its opacity,
 * behind the model (gl_present.c / vk_present.c "The modern menu's
 * backdrop"); once the model is built every frame is the model's and none
 * is kept. So the build waits (at most BACKDROP_WAIT ticks) for a picture
 * taken with the field HUD slid out: two kept after the last tick that
 * drew the HUD (a present may show an earlier tick's frame). Without it a
 * menu opened straight onto a model screen, or back from an original screen
 * (MAINMENU resident: the build on the first tick), showed the ground
 * alone (opaque, whatever ui_menu_opacity) or the HUD in the picture. */
extern int pc_hw_active __attribute__((weak));                          /* gpu_hw.c */
extern int pc_gl_menu_backdrop_kept(void) __attribute__((weak));       /* 0: none, else a count */
extern int pc_vk_menu_backdrop_kept(void) __attribute__((weak));
enum { BACKDROP_WAIT = 20 };
static int built_kept = -1, built_need; /* at the last model build (RPC ui_menu backdrop_built; -1: none yet) */
void pc_ui_model_host_backdrop_reset(pc_ui_model_host* h) { h->backdrop_ticks = h->backdrop_need = 0; }
int pc_ui_model_host_backdrop_ready(pc_ui_model_host* h)
{
    int kept = (pc_gl_menu_backdrop_kept ? pc_gl_menu_backdrop_kept() : 0)
             + (pc_vk_menu_backdrop_kept ? pc_vk_menu_backdrop_kept() : 0);
    h->backdrop_seen = kept;
    if (!&pc_hw_active || !pc_hw_active || ++h->backdrop_ticks > BACKDROP_WAIT)
        return 1; /* (no presenter: nothing to keep) */
    if (vs_battle_hudSlideOffset != 0x200000)
        h->backdrop_need = kept + 2;
    return kept && kept >= h->backdrop_need;
}
/* A build starts now: what the wait saw is the build's (RPC ui_menu backdrop_built), the wait starts over. */
void pc_ui_model_host_backdrop_built(pc_ui_model_host* h)
{
    built_kept = h->backdrop_seen, built_need = h->backdrop_need;
    pc_ui_model_host_backdrop_reset(h);
}

/* Tests (RPC ui_menu backdrop_built): the presenter's keep count and the
 * count the wait asked for when a model was last built (kept -1: none
 * built yet). A build over a kept, HUD-free picture has kept >= need > 0. */
void pc_ui_ashley_backdrop_built(int* kept, int* need)
{
    *kept = built_kept;
    *need = built_need;
}
