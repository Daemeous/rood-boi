/* Modern menus, the Score screen's Bestiary viewer: the game side (battle builds; ui_score.h).
 *
 * Circle on an unlocked foe (ui_score.cpp) shows it in the model column, turned by the right stick
 * or a drag, as the Ashley tab shows Ashley: through the shared model host (model_host.c: the
 * freeze, placement, turning, the back tile the presenters light with the menu's studio rig, the
 * framing from theme.json "model" "bestiary"). The foe is loaded by MENU9's own loader
 * (MENU9.PRG/57BC.c vs_menu9_loadZud / vs_menu9_freeZud, 592C.c: the ZUD read into the game heap,
 * parsed into actor slot 1 (and 16 for the two-part foes), MAINMENU's preview pose, the foe's
 * first animation), so the model, its weapon and shield, its colours and its camera are the
 * Encyclopaedia's.
 *
 * States (one tick each from pc_ui_menu_top, after the shell's tick and Ashley's model):
 *   none      no foe shown. A request starts a load once: MAINMENU is resident (its preview code
 *             and heap), the load queue and the object loader are free, actor slot 1 is free (16
 *             too for a two-part foe: else PC_UI_MODEL_SLOT_BUSY), the backdrop wait is over and
 *             the game heap has one free block for the file, the model buffer and a margin (else
 *             PC_UI_MODEL_NO_HEAP, tried again next tick; vs_menu9_zudHeapBytes). Then the world
 *             frozen (the host) and vs_menu9_loadZud's first step.
 *   loading   vs_menu9_loadZud each tick until it says done; the back tile is drawn meanwhile
 *   shown     placed at Ashley's place (rim copy dropped), drawn from the next tick
 *   draining  the request went away while loading: a load is never abandoned (the disc read
 *             writes into its heap block): pumped to its end (here, and from the heartbeat when the
 *             top level no longer ticks), then freed
 * Another foe (L1 / R1): freed, then loaded, the view kept (MENU9's states 25 / 26). No foe: freed,
 * the world given back. Results wait while a load runs (pc_ui_bestiary_model_busy: menu_bridge.c
 * holds them as for the Equipment screen's model reload), so an original screen never starts over
 * a load. A soft reset forgets (the heap is the next game's). */
#include "pc/src/fixed_angle.h"
#include "pc/src/gte_value_core.h"
#include "../view.h"
#include "common.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/2842C.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/30DB0.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/40564.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "../../../pc/src/game/MENU/MAINMENU.PRG/224.h"
#include "../../../pc/src/game/MENU/MENU9.PRG/57BC.h"
#include "../../../pc/src/game/MENU/MENU9.PRG/592C.h"
#include "../../../pc/src/game/SLUS_010.40/main.h"
#include "ui_shell.h"
#include "ui_score.h"
#include <libgte.h>
#define PC_UI_MODEL_HOST_GAME
#include "model_host.h"

void pc_ui_bestiary_model_tick(int resident, int held);
void pc_ui_bestiary_model_close(void);
void pc_ui_bestiary_model_forget(void);
void pc_ui_bestiary_model_heartbeat(void);
int pc_ui_bestiary_model_busy(void);

int pc_weapon_slots_menu_can_load(void); /* weapon_slots.c: the load queue is free */
extern int pc_live_camera_active(void) __attribute__((weak)); /* editor_view.cpp: the free camera drives the view */
extern unsigned pc_vsync_count(void) __attribute__((weak));
extern void pc_hw_detail_view(int on) __attribute__((weak)); /* gpu_hw.c (the host asks for it) */

/* Room left for allocations the count does not know about (the animation's, the loader's). */
#define HEAP_MARGIN 0x1000

enum { NONE, LOADING, SHOWN, DRAINING };
static pc_ui_model_host host = { PC_UI_MODEL_KIND_BESTIARY };
static struct {
    int state;
    int drawn;            /* SHOWN: drawn at least once (the first tick only places, as MENU9's skipped frame) */
    int foe, zud, variant; /* what is loaded or loading */
    int viewing;          /* a viewer session: the view is kept across foes, reset at the next session */
    int blocked;          /* PC_UI_MODEL_*: why no model */
    u_int need, largest;  /* heap units: the load's, the largest free block when it was checked */
    unsigned pumped;      /* pc_vsync_count at the last pump (the heartbeat pumps a drain only once a frame) */
} v = { NONE, 0, -1, -1 };

static unsigned now(void) { return pc_vsync_count ? pc_vsync_count() : 0; }

static void publish(void)
{
    pc_ui_score_viewer_model p;
    vs_main_bzero(&p, sizeof p);
    p.model = v.state == SHOWN && v.drawn ? 2 : v.state == LOADING || v.state == SHOWN ? 1 : 0;
    p.foe = v.state == NONE || v.state == DRAINING ? -1 : v.foe;
    p.blocked = p.model ? PC_UI_MODEL_OK : v.blocked;
    if (p.model == 2)
        vs_main_memcpy(p.rect, host.rect, sizeof p.rect);
    p.yaw = host.yaw;
    p.pitch = host.pitch;
    p.heap_need = (int)(v.need * VS_HEAP_UNIT);
    p.heap_free = (int)(pc_ui_model_host_heap_largest() * VS_HEAP_UNIT);
    p.tick = now();
    pc_ui_score_viewer_publish(&p);
}

/* MENU9's vs_menu9_freeZud, with actor slot 16 released only when this foe used it (a two-part
 * foe's second model): there is no menu around the original's, so a world actor could hold it. */
static void release(void)
{
    vs_content_releaseActorModel(1);
    if (v.variant)
        vs_content_releaseActorModel(16);
    vs_menu9_freeZudFile();
    v.state = NONE;
    v.drawn = 0;
}

/* One step of the load: 1 once it is done (the preview built in actor slot 1). */
static int pump(void)
{
    v.pumped = now();
    return vs_menu9_loadZud(v.zud) == 0;
}

/* The world back and the viewer session over. */
static void end_session(void)
{
    pc_ui_model_host_thaw(&host);
    pc_ui_model_host_backdrop_reset(&host);
    v.viewing = 0;
    v.foe = -1;
}

/* Start loading foe `foe` (a MON index) when everything is free; 0 when not now (v.blocked says
 * why, or nothing when it only waits). */
static int start(int foe, int resident)
{
    const pc_ui_score* s = pc_ui_score_model();
    int zud, file, buffer;
    if (!s->valid || !s->mon_ok || foe < 0 || foe >= PC_MON_ENEMIES || !s->mon[foe].unlocked)
        return 0;
    zud = s->mon[foe].zud;
    if (vs_menu9_zudHeapBytes(zud, &file, &buffer) < 0) {
        v.blocked = PC_UI_MODEL_NO_HEAP; /* (an id outside MENU9's tables: never with the game's MON.BIN) */
        return 0;
    }
    if (vs_menu9_zudVariant(zud) && vs_actors_actorRecords[16]) {
        v.blocked = PC_UI_MODEL_SLOT_BUSY;
        return 0;
    }
    if (!resident || !pc_weapon_slots_menu_can_load() || vs_battle_loadObjectDataState != 0
        || vs_actors_actorRecords[1] || !vs_actors_actorRecords[0])
        return 0;
    if (!host.frozen_by_host && !pc_ui_model_host_backdrop_ready(&host))
        return 0;
    v.need = pc_ui_model_host_heap_units((u_int)file) + pc_ui_model_host_heap_units((u_int)buffer) + HEAP_MARGIN / 16;
    v.largest = pc_ui_model_host_heap_largest();
    if (!pc_ui_model_host_heap_fits(v.need)) { /* the load would run out of heap, grown as it can: none (tried again next tick) */
        v.blocked = PC_UI_MODEL_NO_HEAP;
        return 0;
    }
    v.blocked = PC_UI_MODEL_OK;
    if (!host.frozen_by_host)
        pc_ui_model_host_backdrop_built(&host);
    pc_ui_model_host_freeze(&host);
    if (!v.viewing)
        pc_ui_model_host_reset_view(&host); /* a new viewer: MENU9's view (state 19); another foe keeps it (26) */
    v.viewing = 1;
    v.foe = foe;
    v.zud = zud;
    v.variant = vs_menu9_zudVariant(zud);
    v.drawn = 0;
    v.state = LOADING;
    pump(); /* its first step: the file queued, the heap taken */
    return 1;
}

/* Every top-level tick, after Ashley's (menu_bridge.c pc_ui_menu_top): resident: MAINMENU drives
 * the menu; held: a shell result waits (no foe wanted: a load drains). */
void pc_ui_bestiary_model_tick(int resident, int held)
{
    int live = pc_live_camera_active && pc_live_camera_active();
    int want = held || live ? -1 : pc_ui_shell_wants_foe();

    if (v.state == LOADING || v.state == DRAINING) {
        if (want != v.foe && v.state == LOADING)
            v.state = DRAINING;
        if (!pump()) {
            pc_ui_model_host_clear_behind(); /* (the frozen world draws nothing: the kept picture, not old frames) */
            publish();
            return;
        }
        if (v.state == DRAINING) {
            release();
        } else {
            pc_ui_model_host_place(&host);
            v.state = SHOWN; /* drawn from the next tick */
            pc_ui_model_host_clear_behind();
            publish();
            return;
        }
    }
    if (v.state == SHOWN) {
        if (want == v.foe && vs_actors_actorRecords[1]) {
            /* Frozen, vs_battle_exec does not drain the load queue. */
            if (vs_battle_objectDataSlots[0].dataType)
                vs_battle_processObjectDataQueue();
            pc_ui_score_model_rect(host.rect);
            pc_ui_model_host_draw(&host);
            v.drawn = 1;
            publish();
            return;
        }
        if (vs_actors_actorRecords[1])
            release();
        else /* something else freed it: only the file buffer is left */
            vs_menu9_freeZudFile(), v.state = NONE, v.drawn = 0;
    }
    /* none: start the wanted foe, or give the world back */
    if (want < 0) {
        v.blocked = live ? PC_UI_MODEL_FREE_CAMERA : PC_UI_MODEL_OK;
        end_session();
        publish();
        return;
    }
    if (!start(want, resident) && host.frozen_by_host)
        pc_ui_model_host_clear_behind(); /* between two foes */
    publish();
}

/* The session ends or an original screen is about to start (menu_bridge.c abandon, pc_ui_menu_open,
 * close_for_cast, deliver): the foe freed and the world back. A load that is still running is finished
 * here, now (the game's own wait: a queue pass a frame), not left for the heartbeat: the next screen
 * (its own model in actor slot 1, the world's flags) must not start over a load or a frozen world. The
 * top level's tick drains a viewer that went away by itself (pc_ui_bestiary_model_tick); this is for
 * every exit that does not tick it. */
void pc_ui_bestiary_model_close(void)
{
    if (v.state == LOADING || v.state == DRAINING) {
        int done = pump();
        for (int guard = 0; !done && guard < 4096; ++guard) {
            vs_main_gametimeUpdate(0);
            done = pump();
        }
        if (!done)
            return; /* (the disc never answered: the heartbeat keeps trying) */
        release();
    }
    if (v.state == SHOWN) {
        if (vs_actors_actorRecords[1])
            release();
        else
            vs_menu9_freeZudFile(), v.state = NONE, v.drawn = 0;
    }
    end_session();
    publish();
}

/* Every battle frame (menu_bridge.c pc_ui_menu_heartbeat): a drain the top level no longer pumps
 * runs to its end, then the world comes back. */
void pc_ui_bestiary_model_heartbeat(void)
{
    if (v.state != DRAINING || v.pumped == now())
        return;
    if (!pump())
        return;
    release();
    end_session();
    publish();
}

/* A soft reset: the heap, the actors and the world are the next game's; nothing is freed. */
void pc_ui_bestiary_model_forget(void)
{
    if (host.frozen_by_host && pc_hw_detail_view)
        pc_hw_detail_view(0);
    host.frozen_by_host = 0;
    v.state = NONE;
    v.drawn = 0;
    v.viewing = 0;
    v.foe = -1;
    v.blocked = PC_UI_MODEL_OK;
    pc_ui_model_host_backdrop_reset(&host);
    publish();
}

/* A load runs (or drains): results wait. */
int pc_ui_bestiary_model_busy(void) { return v.state == LOADING || v.state == DRAINING; }
