/* Modern menus, Ashley tab: the game side (battle builds). menu_bridge.c
 * calls pc_ui_ashley_open when the shell takes over a menu session and
 * pc_ui_ashley_fill on every tick of the top level, before the shell's tick.
 *
 * What the snapshot (ui_model.h pc_ui_ashley) holds and where it comes from:
 *   HP / MP / RISK      Ashley's record (vs_battle_characterState->stats), as
 *                       MENU4's _renderBasicStats shows them
 *   STR / INT / AGL     the Status stats panel's EQP column (MAINMENU
 *                       vs_mainMenu_populateBaseStats + renderEquipStats for
 *                       actor 0): the record's current value (buffs in) plus
 *                       the accessory's
 *   limbs               limbs[] up to the first nameIndex 0; names from
 *                       BATTLE's vs_battle_statusStrings (as MENU4
 *                       _renderSelectedLimbCondition), state from
 *                       vs_battle_getLimbStatus
 *   effects             vs_battle_getStatusFlags' display bits in order (as
 *                       MENU4 _navigateStatusModifiers lists them); name and
 *                       description from MENU4's own status strings (the
 *                       game's text, generated from the disc at build time);
 *                       buff = MENU4's icon palette mask 0x0F0F906A; time
 *                       left from statusTimers (below)
 *   location            the live room (vs_field_pendingDestinationDoor) named through
 *                       room_warp.h pc_rooms_* (looked up at open: the first
 *                       call reads the disc)
 *   play time           vs_main_gametime
 *   model               Ashley's menu clone (below, pc_ui_ashley_model_tick)
 *
 * The model. MENU4's Status screen shows Ashley through MAINMENU's menu clone
 * (224.c: vs_menu_frameworkLoadActorPreview builds it in actor slot 1, vs_menu_frameworkDrawActorPreview animates and
 * draws it with a view matrix, vs_menu_frameworkReleaseActorPreview frees it) and freezes the world
 * meanwhile (vs_field_setFieldRenderingEnabled(0): vs_battle_exec then skips the sky, the actors'
 * animation and drawing, the load queue and its projection origin (160, 112);
 * vs_battle_hudStatusIconsHidden = 1 keeps the field HUD's status line off). The Ashley tab does
 * the same while it shows:
 *   build   the tab shows, MAINMENU is resident (its code), the load queue is
 *           empty (vs_menu_frameworkCloneActorPreview spins on vs_battle_processObjectDataQueue
 *           until it drains: only its own entries may be in it), no shell
 *           result is held, the editor's free camera is off (vs_render_buildCameraViewMatrix
 *           would build our view from it) and the game heap has one free
 *           block for the whole clone (heap_need: vs_menu_frameworkCloneActorPreview uses its
 *           allocations unchecked, so a full heap would crash it): freeze,
 *           build, stand the clone at Ashley's place (place_clone), drop
 *           the game's rim copy (no_rim_copy: the studio light has its own)
 *           and ask for the window's resolution
 *           (pc_hw_detail_view, given back at teardown). Otherwise no model
 *           (the screen draws its normal backdrop and says why). The first
 *           tick does not draw (as MENU4's skipped frame).
 *   draw    every later tick: pump the load queue (frozen, the world does
 *           not), back up the world's camera, view matrix (and its copy
 *           vs_render_cameraBasisMatrix), projection distance, then MENU4's orbit camera
 *           (_drawScreen, its xOffset 0, about the clone's place) with
 *           our yaw and pitch, our projection distance and a geometry offset
 *           that centres the model in the layout's model column
 *           (pc_ui_draw_model_column), vs_render_buildCameraViewMatrix + vs_menu_frameworkDrawActorPreview, and the
 *           world's camera, view matrix, projection distance and projection
 *           origin (160, 112) restored right after. The menu tick runs
 *           before vs_battle_exec's (gated) world draw and DrawOTag, as
 *           MENU4's does, so the clone goes into this frame's ordering table
 *           (actor_native.c reads the camera at each draw).
 *   tear    the tab no longer shows (tab change, Square's Status, close, a
 *           held hand-off), deliver, abandon: free the clone, restore, unfreeze.
 *           Before an original screen starts (MENU4 builds its own clone in
 *           slot 1). A soft reset only forgets (the heap is the next game's).
 * Turning: the right stick (the camera stick's settings) and the shell's
 * drag; never on its own. The freeze, placement, turning, back tile, orbit
 * camera, framing (theme.json "model" "ashley") and the backdrop wait are the
 * shared model host's (model_host.c), which the Score screen's Bestiary uses
 * too. */
#include "pc/src/fixed_angle.h"
#include "pc/src/gte_value_core.h"
#include "../view.h"
#include "common.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/2842C.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/3A1A0.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "../../../pc/src/game/MENU/MAINMENU.PRG/224.h"
#include "../../../pc/src/game/SLUS_010.40/main.h"
#include "build/assets/MENU/MENU4.PRG/status.h"
#include "scratch.h"
#include "gpu.h"
#include "../../../pc/src/game/spriteItem.h"
#include "../camera_stick.h"
#include "../room_warp.h"
#include "ui_shell.h"
#include "../hud/game_query.h"
#include <libgte.h>
#include "pc/src/disc_text.h"
#define PC_UI_MODEL_HOST_GAME
#include "model_host.h"

/* ui_text.h (stdio in a game-header unit is avoided) */
int pc_ui_text_decode(const unsigned char* text, int max_bytes, char* out, int out_size);

void pc_ui_ashley_open(void);
void pc_ui_ashley_fill(void);
void pc_ui_ashley_model_open(int fresh);
void pc_ui_ashley_model_tick(int resident, int held);
void pc_ui_ashley_model_close(void);
void pc_ui_ashley_model_forget(void);

int pc_weapon_slots_menu_can_load(void); /* weapon_slots.c: the load queue is free */
extern int pc_live_camera_active(void) __attribute__((weak)); /* editor_view.cpp: the free camera drives the view */
extern void pc_hw_detail_view(int on) __attribute__((weak)); /* gpu_hw.c (model_host.c asks for it) */
extern unsigned pc_vsync_count(void) __attribute__((weak));

/* MENU4.PRG's status strings (120.c _statusStrings), under our own name. */
static u_short status_text[] = {
#include "build/assets/MENU/MENU4.PRG/status.vsString"
};
PC_DISC_TEXT(status_text, "MENU/MENU4.PRG/status");

extern _mpdRoomDoorSection_t vs_field_pendingDestinationDoor; /* the live room (dev_state.c) */

#define EFFECT_COUNT 32
#define BUFF_MASK 0x0F0F906Au /* MENU4 _renderStatusIcons: set bit = the buff palette */

static pc_ui_ashley snap __attribute__((section(".data.rood_host"))); /* (a host copy of what the game holds, made each frame: not the game's memory) */

/* The model (see the file comment): the host's view (its orbit kept across
 * rebuilds in a menu session) and the clone's state. */
static pc_ui_model_host host = { PC_UI_MODEL_KIND_ASHLEY, 0xB00 /* MENU4's _xPos: ONE / 16 * 11 (theme.json "model") */ };
static struct {
    int state;         /* 0 none, 1 built (not drawn yet), 2 drawn */
    int blocked;       /* PC_UI_MODEL_*: why there is no model */
    u_int need, largest; /* heap units (16 bytes): the clone's, the largest free block */
} model;

/* Tests (RPC ui_menu {model_heap_extra}): bytes the heap check asks for on
 * top of the clone's (a huge value plays a full heap). */
int pc_ui_ashley_heap_extra;
static struct {
    int zone, room; /* what area/room were looked up for; -1 none */
    char area[64], room_name[96];
} where = { -1, -1, "", "" };
static int effects_decoded;
static void publish(void);
static char effect_name[EFFECT_COUNT][32];
static char effect_help[EFFECT_COUNT][160];

/* UTF-8 text into out, cut at a code point boundary (as equip_bridge.c). */
static void copy_text(char* out, int size, const char* text)
{
    int i;
    for (i = 0; i + 1 < size && text[i]; ++i)
        out[i] = text[i];
    if (((unsigned char)text[i] & 0xC0) == 0x80) {
        while (i > 0 && ((unsigned char)out[i - 1] & 0xC0) == 0x80)
            --i;
        if (i > 0)
            --i;
    }
    out[i] = 0;
}

/* The game string at index i of a vsString table. */
static const u_char* table_string(const u_short* table, int i) { return (const u_char*)&table[table[i]]; }

/* Bytes before the string's end (0xE7) or its first line break (0xE8),
 * stepping over the operands of control bytes as pc_ui_text_decode does. */
static int first_line(const u_char* s, int max)
{
    int i = 0;
    while (i < max && s[i] != 0xE7 && s[i] != 0xE8) {
        if (s[i] == 0xFA || (s[i] >= 0xEC && s[i] != 0xFC))
            ++i;
        ++i;
    }
    return i < max ? i : max;
}

/* Each display bit's name (the first line) and description (the rest). */
static void decode_effects(void)
{
    int i, n;
    if (effects_decoded)
        return;
    for (i = 0; i < EFFECT_COUNT; ++i) {
        const u_char* s = table_string(status_text, VS_status_INDEX_strDown + i);
        n = first_line(s, 512);
        pc_ui_text_decode(s, n, effect_name[i], sizeof effect_name[i]);
        if (s[n] == 0xE8)
            pc_ui_text_decode(s + n + 1, 512, effect_help[i], sizeof effect_help[i]);
        else
            effect_help[i][0] = 0;
    }
    effects_decoded = 1;
}

/* statusTimers index of display bit i (vs_battle_getStatusFlags: display bits
 * 0..15 are the status word's bits 5..20, 16..31 its bits 21..28 spread by
 * element; the timers as vs_battle_inflictActorStatuses sets them): 0 STR/INT/AGL up and down
 * (word 0x7E0), 1 quicken (0x810), 2 equip and elemental (0x1FF80000), 3
 * paralysis (0x2000), 4 numbness (0x8000); silence, poison (timer 5 is its
 * damage interval), curse, regeneration (likewise) and magic ward have none. */
static int timer_of(int bit)
{
    if (bit <= 5)
        return 0;
    switch (bit) {
    case 6: return 1;
    case 8: return 3;
    case 10: return 4;
    default: return bit >= 14 ? 2 : -1;
    }
}

static vs_battle_actor2* ashley(void)
{
    return vs_battle_characterState ? vs_battle_characterState->stats : NULL;
}

static void room_now(int* zone, int* room)
{
    const _mpdRoomDoorSection_t* location = vs_field_pendingDestinationDoor.zndId ? &vs_field_pendingDestinationDoor : &vs_state_savedEntryDoor;
    *zone = location->zndId;
    *room = location->mpdId;
}

/* The shell takes over a menu session: name the room once (the room list is
 * built from the disc on its first use; the room does not change while the
 * menu shows). */
void pc_ui_ashley_open(void)
{
    int zone, room, i, n;
    room_now(&zone, &room);
    if (zone == where.zone && room == where.room)
        return;
    /* cached only once the list could be searched (else the next open asks again) */
    where.zone = where.room = -1;
    where.area[0] = where.room_name[0] = 0;
    if (!pc_rooms_count || !pc_rooms_get || (n = pc_rooms_count()) <= 0)
        return;
    where.zone = zone;
    where.room = room;
    for (i = 0; i < n; ++i) {
        const pc_room_info* r = pc_rooms_get(i);
        if (r && r->zone == zone && r->room == room) {
            copy_text(where.area, sizeof where.area, r->area);
            copy_text(where.room_name, sizeof where.room_name, r->name);
            break;
        }
    }
}

/* The Lua queries (hud/query_bridge.c, rood.game.ashley): a's statuses as
 * the Status screen lists them (the same names, buff flag and timers as the
 * tab's effects); returns how many. */
int pc_ui_ashley_statuses(vs_battle_actor2* a, pc_game_status* out, int max)
{
    int i, t, n = 0, flags;
    if (!a)
        return 0;
    decode_effects();
    flags = vs_battle_getStatusFlags(a);
    for (i = 0; i < EFFECT_COUNT && n < max; ++i) {
        if (!(((u_int)flags >> i) & 1))
            continue;
        copy_text(out[n].name, sizeof out[n].name, effect_name[i]);
        out[n].buff = (BUFF_MASK >> i) & 1;
        t = timer_of(i);
        out[n].seconds = t >= 0 && a->statusTimers[t] ? a->statusTimers[t] : -1;
        ++n;
    }
    return n;
}

void pc_ui_ashley_fill(void)
{
    vs_battle_actor2* a = ashley();
    int i, flags;

    vs_main_bzero(&snap, sizeof snap);
    copy_text(snap.area, sizeof snap.area, where.area);
    copy_text(snap.room, sizeof snap.room, where.room_name);
    snap.play_h = (u_char)vs_main_gametime.t.h;
    snap.play_m = (u_char)vs_main_gametime.t.m;
    snap.play_s = (u_char)vs_main_gametime.t.s;
    snap.valid = a != NULL;
    snap.tick = pc_vsync_count ? pc_vsync_count() : 0;
    if (a) {
        snap.hp = a->currentHP;
        snap.hp_max = a->maxHP;
        snap.mp = a->currentMP;
        snap.mp_max = a->maxMP;
        snap.risk = a->risk;
        snap.str = a->strength + a->accessory.currentStr;
        snap.intel = a->intelligence + a->accessory.currentInt;
        snap.agl = a->agility + a->accessory.currentAgility;

        for (i = 0; i < PC_UI_LIMBS && a->limbs[i].nameIndex != 0; ++i) {
            vs_battle_uiEquipment_limb* limb = &a->limbs[i];
            pc_ui_limb* l = &snap.limbs[i];
            pc_ui_text_decode(table_string(vs_battle_statusStrings, limb->nameIndex), 64, l->name, sizeof l->name);
            l->hp = limb->hp;
            l->hp_max = limb->maxHp;
            l->state = vs_battle_getLimbStatus(limb);
        }
        snap.limb_count = i;

        decode_effects();
        flags = vs_battle_getStatusFlags(a);
        for (i = 0; i < EFFECT_COUNT && snap.effect_count < PC_UI_EFFECTS; ++i) {
            pc_ui_effect* e;
            int t;
            if (!(((u_int)flags >> i) & 1))
                continue;
            e = &snap.effects[snap.effect_count++];
            copy_text(e->name, sizeof e->name, effect_name[i]);
            copy_text(e->help, sizeof e->help, effect_help[i]);
            e->buff = (BUFF_MASK >> i) & 1;
            t = timer_of(i);
            e->seconds = t >= 0 && a->statusTimers[t] ? a->statusTimers[t] : -1;
        }
    }
    publish();
}

/* ---- the model: the game heap ---- */

/* Room left for allocations the count below does not know about. */
#define HEAP_MARGIN 0x1000

#define heap_units pc_ui_model_host_heap_units
#define heap_largest pc_ui_model_host_heap_largest

/* What vs_menu_frameworkLoadActorPreview(0) allocates (vs_menu_frameworkCloneActorPreview: the clone record; a second
 * record when actor 0 has a linked one (unk17FD >= 2); per held weapon its
 * record and, from _parseWep's copy for slots 2 and 3, its offsets buffer;
 * the animation buffer when actor 0 is slot 0's own), plus a margin, in heap
 * units; 0 without actor 0. One free block of this size serves them all: the
 * allocator is first fit, so smaller blocks earlier in the list only help. */
static u_int clone_units(void)
{
    D_800F4538_t* a = vs_actors_actorRecords[0];
    u_int n;
    int i;
    if (!a)
        return 0;
    n = heap_units(VS_OBJECT_REGION);
    if (a->companionSlot >= 2)
        n += heap_units(VS_OBJECT_REGION);
    for (i = 0; i < 2; ++i) {
        int k = a->instance.slot * 2 + i;
        if (k < 20 && vs_battle_wepModels[k])
            n += heap_units(sizeof(vs_battle_wepModels_t)) + heap_units(sizeof(_wepModelOffsets));
    }
    if (a->instance.slot == 0)
        n += heap_units(0x7800);
    return n + (HEAP_MARGIN + (u_int)(pc_ui_ashley_heap_extra > 0 ? pc_ui_ashley_heap_extra : 0)) / 16;
}

/* Free the clone and give the world back. */
void pc_ui_ashley_model_close(void)
{
    pc_ui_model_host_backdrop_reset(&host); /* every session (and a return from an original screen) waits its full time */
    if (!model.state)
        return;
    if (vs_actors_actorRecords[1])
        vs_menu_frameworkReleaseActorPreview();
    pc_ui_model_host_thaw(&host);
    model.state = 0;
    publish();
}

/* A soft reset: the heap and the world are the next game's; nothing to give
 * back. The view starts over at the next session. */
void pc_ui_ashley_model_forget(void)
{
    pc_ui_model_host_backdrop_reset(&host); /* a soft reset inside the wait: the next game's first session waits afresh */
    if (model.state && pc_hw_detail_view)
        pc_hw_detail_view(0);
    host.frozen_by_host = 0; /* (the world is the next game's) */
    model.state = 0;
    model.blocked = PC_UI_MODEL_OK;
    pc_ui_model_host_reset_view(&host);
    publish();
}

/* The shell (re)opens the top level (menu_bridge.c pc_ui_menu_open): a
 * leftover clone goes (it never should be there); a new menu session
 * (fresh) starts the view over, a return from an original screen keeps it. */
void pc_ui_ashley_model_open(int fresh)
{
    pc_ui_ashley_model_close();
    if (fresh)
        pc_ui_model_host_reset_view(&host);
}

/* This tick's model state into the snapshot the shell shows (the fill ran
 * before the shell's tick, this after it). */
static void publish(void)
{
    snap.model = model.state;
    snap.model_yaw = host.yaw;
    snap.model_pitch = host.pitch;
    snap.model_blocked = model.state ? PC_UI_MODEL_OK : model.blocked;
    snap.heap_free = (int)(heap_largest() * VS_HEAP_UNIT);
    snap.heap_need = (int)(model.need * VS_HEAP_UNIT);
    if (model.state)
        vs_main_memcpy(snap.model_rect, host.rect, sizeof snap.model_rect);
    else
        vs_main_bzero(snap.model_rect, sizeof snap.model_rect);
    pc_ui_shell_set_ashley(&snap);
}

/* Every top-level tick, after the shell's (menu_bridge.c pc_ui_menu_top):
 * resident: MAINMENU drives the menu; held: a shell result waits. */
void pc_ui_ashley_model_tick(int resident, int held)
{
    int live = pc_live_camera_active && pc_live_camera_active();

    if (!pc_ui_shell_wants_model() || held || live) {
        model.blocked = live ? PC_UI_MODEL_FREE_CAMERA : PC_UI_MODEL_OK;
        pc_ui_ashley_model_close(); /* publishes when there was a model */
        pc_ui_model_host_backdrop_reset(&host);
        publish();
        return;
    }
    pc_ui_draw_model_column(host.rect);
    if (!model.state) {
        if (!resident || !pc_weapon_slots_menu_can_load() || vs_actors_actorRecords[1] || !vs_actors_actorRecords[0]
            || !pc_ui_model_host_backdrop_ready(&host)) {
            publish();
            return;
        }
        pc_ui_model_host_backdrop_built(&host);
        model.need = clone_units();
        model.largest = heap_largest();
        if (!pc_ui_model_host_heap_fits(model.need)) { /* the build would run out of heap, grown as it can: none (tried again next tick) */
            model.blocked = PC_UI_MODEL_NO_HEAP;
            publish();
            return;
        }
        model.blocked = PC_UI_MODEL_OK;
        pc_ui_model_host_freeze(&host); /* (the window's resolution from the next tick) */
        vs_menu_frameworkLoadActorPreview(0);
        pc_ui_model_host_place(&host);
        model.state = 1; /* drawn from the next tick (MENU4 skips a frame too) */
        pc_ui_model_host_clear_behind();
        publish();
        return;
    }
    if (!vs_actors_actorRecords[1]) { /* something else freed it */
        pc_ui_ashley_model_close();
        return;
    }
    /* Frozen, vs_battle_exec does not drain the load queue. */
    if (vs_battle_objectDataSlots[0].dataType)
        vs_battle_processObjectDataQueue();
    pc_ui_model_host_draw(&host); /* turned, the back tile, the orbit at the framing */
    model.state = 2;
    publish();
}
