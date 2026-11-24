/* Weapon slots: a quick weapon (and shield) swap on L2 + R2, ported from
 * eremtsov's Vagrant Story QoL mod (CC0; https://github.com/eremtsov/rood-reverse,
 * branch qol-mod-classic, src/mod/wswap.c). Only this feature of the mod is
 * ported, as its "classic buttons" variant has it: every other control stays
 * the game's own. Reimplemented here for the native build; the behaviour,
 * the overlay layout and the save format are the mod's.
 *
 * Compiled with the game headers (battle builds). Off unless the option
 * pc_qol_weapon_slots (settings key qol_weapon_slots, RPC weapon_slots
 * {enabled}, editor Graphics > Gameplay) is set; while it is off the field
 * controls do nothing (the menus' Quick swap writes the slot bytes even with
 * the option off: they are compatible with the unmodded game, see below, and
 * the menus' model reload runs from this hook). The src hooks (ROOD_PC):
 *   vs_battle_exec (BATTLE 146C.c)  reads the pad through
 *                                   pc_weapon_slots_process_pad
 *   vs_battle_drawShortcutHud (BATTLE 5BF94.c)  the L2 shortcut overlay asks
 *                                   pc_weapon_slots_label for each label
 *   pc_store_to_card (ui/container_store.c) remaps 3 gem bytes, not 4 (see below)
 *
 * Controls (field, menu closed):
 *   L2 + R2 (held)        the L2 overlay shows the weapon of each of the 8 slots
 *                         (shortcut_menu tap: R2 held while the menu is open)
 *   ... + slot button     equips that slot's weapon and shield (Circle,
 *                         Triangle, Square, Cross, D-pad Up, Down, Right, Left =
 *                         slots 1..8; the D-pad slots react only to the real
 *                         D-pad, not to the left stick the game ORs into it)
 *   ... + Select          assign mode on/off: the next slot button puts the
 *                         equipped weapon (with the equipped shield when it is
 *                         one-handed) into that slot; a weapon in another slot
 *                         moves, its own slot clears
 *   ... + Start           the equipped shield becomes the shield of every
 *                         occupied one-handed slot (none equipped: they lose it)
 *   R2 (held) + Select    the equipped weapon into the first free slot, or out
 *                         of its slot
 *
 * A swap with the weapon drawn plays the game's sheathe animation
 * (vs_battle_beginAshleyWeaponToggle), waits until the actor is idle (vs_actors_isActorActionAnimationBusy), swaps while
 * the world is held (field mode 0) and draws again. The swap is the equip
 * menu's sequence (MENU3 _equipWeaponMenu, shield flags, model loads) as a
 * per-frame state machine; the new weapon's name shows in the information box
 * for about 2.5 s.
 *
 * Save format (the mod's, so memory cards are interchangeable with the mod
 * and with the unmodded game):
 *   vs_main_inventory.weapons[i].gems[3]  the weapon's slot, 1..8, 0 = none
 *       (no grip has a 4th gem slot: every gem loop of the game stops at 3 or
 *       at gemSlots <= 3, so the unmodded game leaves 0 there)
 *   vs_main_inventory.shields[i].gems[3]  bit N set = this shield belongs to
 *       slot N + 1 (one shield per slot; one shield may serve several slots)
 * Version 2 of the mod marked any number of favourites with 1; migrate() gives
 * those weapons distinct slots (and clears values above 8). The Container's
 * save (MENU7 _copyContainer) remapped all 4 gem bytes of weapons and
 * shields as gem indices, which scrambled these bytes; it remaps 3 (the card section's
 * conversion, ui/container_store.c, and the store carry the fourth).
 *
 * The modern menus (pc/src/ui/equip_bridge.c) use the exported helpers at the
 * end: the model reload after a menu equip (no field mode change, sheathe or
 * name box) and the quick slots' bytes; they work with the option off. */
#include "common.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/2842C.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/30DB0.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/3A1A0.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/44F14.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/4A0A8.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/573B8.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "../../pc/src/game/SLUS_010.40/main.h"
#include "pad_input.h"
extern int snprintf(char*, __SIZE_TYPE__, const char*, ...);
extern void pc_frame_text_host_begin(void); /* draw_items.h: the overlay draws text as the host */
extern void pc_frame_text_host_end(void);

extern int sprintf(char*, const char*, ...);

extern u_int vs_battle_execMode; /* field mode: 0 held, 1 field, 6 L2 shortcuts, 10 (un)sheathing */
extern u_char vs_battle_shortcutHudAnimationStep; /* L2 overlay slide: 10 hidden, 0 fully in */
int vs_actors_isActorActionAnimationBusy(int); /* the actor is busy (an animation runs) */
void vs_battle_beginAshleyWeaponToggle(void); /* draw/sheathe toggle (the field's button) */
void vs_field_endShortcutMenu(void); /* leave the L2 shortcut mode (6) for the field (1) */
void vs_menu_frameworkResetAshleyEquipmentPose(void); /* MAINMENU 224.c: actor 0 after the equip menu's model load (BATTLE data only) */
int vs_battle_shortcutIconBrightness(int); /* L2 overlay: the label's sprite (0 = not drawn) */
void vs_battle_drawShortcutButtonMarker(int xy, int sprite); /* L2 overlay: a label's bullet */

int pc_weapon_slots_process_pad(void);
void pc_ui_menu_heartbeat(void); /* ui/menu_bridge.c: ends a shell session the menu stopped running */
int pc_weapon_slots_label(int id);
void pc_weapon_slots_json(char* out, unsigned size);
int pc_weapon_slots_menu_models(vs_main_inventoryWeapon* w, vs_main_inventoryShield* shield);
int pc_weapon_slots_menu_busy(void);
int pc_weapon_slots_menu_can_load(void);
void pc_weapon_slots_left_battle(void);
int pc_weapon_slots_get(int weapon_index);
int pc_weapon_slots_shield_for(int slot);
void pc_weapon_slots_set(int slot, int weapon_index, int shield_index);
void pc_weapon_slots_clear(int slot);

extern int pc_qol_weapon_slots; /* project_settings.cpp */
extern int pc_shortcut_menu;    /* project_settings.cpp: 1 tap, the shortcut menu stays open with L2 up */
/* project_settings.cpp: qol_weapon_slots_name_ticks (how long the weapon name
 * stays up, game ticks), qol_weapon_slots_label<N> (text x, y, bullet x, y),
 * qol_weapon_slots_hint (x, y). */
extern int pc_qol_weapon_slots_name_ticks, pc_qol_weapon_slots_label[8][4], pc_qol_weapon_slots_hint[2];

#define SHEATHE_TIMEOUT 90
#define FIELD_MENU_CLOSED(m) (((m) & 0x3F) == 0x3F)
/* A field menu (ITEMS, the main menu, ...) is open (post_profile.cpp: no depth of field in menus). */
int pc_battle_field_menu_open(void) { return !FIELD_MENU_CLOSED(vs_battle_menuState.currentMenu); }
/* The first-person view is up (BATTLE 146C.c's flag; post_profile.cpp: its own depth of field). */
extern int _firstPersonViewEnabled;
int pc_battle_first_person(void) { return _firstPersonViewEnabled != 0; }

/* Per overlay label id (0..3 the button group, 4..7 the D-pad group): width
 * budget in characters (6 px each), slot. Its text x, y and bullet x, y are
 * settings (pc_qol_weapon_slots_label), with the overlay fully slid in; the
 * button group moves with +step, the D-pad group with -step. Odd ids are
 * right-aligned (the text ends at x). */
static const u_char labels[8][2] = {
    { 12, 2 }, { 17, 3 }, { 10, 1 }, { 19, 4 }, { 21, 5 }, { 11, 8 }, { 17, 7 }, { 12, 6 },
};
/* Slot 1..8 -> bit of the button words: Circle, Triangle, Square, Cross, Up,
 * Down, Right, Left. */
static const u_char slot_bits[8] = { 5, 4, 7, 6, 12, 14, 13, 15 };
/* Small-font palettes: weapon / equipped, the same in assign mode, the hint,
 * the assign prompt (4 white, 5 yellow, 6 orange, 7 dim). */
static const u_char palettes[6] = { 4, 5, 6, 5, 7, 6 };
/* Game text encoding (A..Z = 10..35, ':' 0x9E, ' ' 0x8F, end 0xE7):
 * "SELECT: ASSIGN  START: SHIELD", then "ASSIGN: PRESS A SLOT". */
static const u_char hints[2][32] = {
    { 28, 14, 21, 14, 12, 29, 0x9E, 0x8F, 10, 28, 28, 18, 16, 23, 0x8F, 0x8F, 28, 29, 10, 27, 29, 0x9E, 0x8F, 28,
        17, 18, 14, 21, 13, 0xE7 },
    { 10, 28, 28, 18, 16, 23, 0x9E, 0x8F, 25, 27, 14, 28, 28, 0x8F, 10, 0x8F, 28, 21, 24, 29, 0xE7 },
};

static struct {
    int loading; /* swap state machine: 0 idle, 1 waiting for the load queue, 2 sheathing */
    int redraw; /* draw the weapon again when the swap is done */
    int wait; /* frames left for the sheathe animation */
    int msg; /* ticks left for the weapon name box, 0 = not ours */
    vs_main_inventoryWeapon* target; /* weapon being swapped to */
    int wmode; /* the L2 overlay shows weapons instead of shortcuts */
    int assign; /* the next slot button assigns the equipped weapon */
    int raw; /* physical D-pad bits (12..15) of the previous frame */
    int swaps, assigns; /* counters (RPC) */
    int menu; /* a menu model reload is queued (pc_weapon_slots_menu_models) */
    int in_battle; /* the battle loop ran since the last jump to the title or a battle */
} s;

#define SHIELD_SLOTS(shield) ((shield)->gems[3])
#define SLOT_BIT(n) ((1 << (n)) >> 1) /* slot 1..8 -> bit 0..7, 0 -> 0 */

/* Two-handed blade categories (vs_mainMenu_weaponHands). */
static int two_handed_category(int category) { return (0x1D4 >> (category - 1)) & 1; }

static int two_handed(vs_main_inventoryWeapon* w)
{
    return two_handed_category((u_char)vs_main_inventory.blades[w->blade - 1].category);
}

/* The weapon in slot n (1..8), or NULL. */
static vs_main_inventoryWeapon* in_slot(int n)
{
    int i;
    for (i = 0; i < VS_INVENTORY_WEAPONS; ++i) {
        vs_main_inventoryWeapon* w = &vs_main_inventory.weapons[i];
        if (w->blade && w->gems[3] == n)
            return w;
    }
    return NULL;
}

/* Index of the equipped weapon, or -1. */
static int equipped_weapon(void)
{
    int i, found = -1;
    for (i = 0; i < VS_INVENTORY_WEAPONS; ++i) {
        if (vs_main_inventory.weapons[i].isEquipped && vs_main_inventory.weapons[i].blade)
            found = i;
    }
    return found;
}

/* Every weapon has its own slot. Version 2 of the mod marked any number of
 * favourites with 1: the first keeps slot 1, the others get the lowest free
 * slots in inventory order. Values above 8 are garbage. Idempotent, runs
 * every field frame. */
static void migrate(void)
{
    vs_main_inventoryWeapon* w = vs_main_inventory.weapons;
    int i, k, g;
    for (i = 0; i < VS_INVENTORY_WEAPONS; ++i) {
        g = w[i].gems[3];
        if (g > 8) {
            w[i].gems[3] = 0;
        } else if (g && w[i].blade && in_slot(g) != &w[i]) {
            for (k = 1; in_slot(k); ++k) {
            }
            w[i].gems[3] = k;
        }
    }
}

/* Slot n gets the equipped shield (with != 0) or none: its bit is set on the
 * equipped shield and cleared on all others. n == 0 does nothing. */
static void shield_bind(int n, int with)
{
    int i;
    for (i = 0; i < VS_INVENTORY_SHIELDS; ++i) {
        vs_main_inventoryShield* shield = &vs_main_inventory.shields[i];
        if (with && shield->isEquipped)
            SHIELD_SLOTS(shield) |= SLOT_BIT(n);
        else
            SHIELD_SLOTS(shield) &= ~SLOT_BIT(n);
    }
}

/* Start in the overlay: the equipped shield becomes the shield of every
 * occupied one-handed slot (none equipped: those slots lose theirs). */
static void shield_all(void)
{
    int i;
    for (i = 0; i < VS_INVENTORY_WEAPONS; ++i) {
        vs_main_inventoryWeapon* w = &vs_main_inventory.weapons[i];
        if (w->blade && !two_handed(w))
            shield_bind(w->gems[3], 1);
    }
    vs_main_playSfxDefault(0x7E, 0x18); /* the workshop's confirm */
}

/* The shield side of a swap to weapon w (two: two-handed): the slot's shield,
 * none for a two-handed weapon or a slot without a (still existing) shield.
 * The equip menu's steps (flags, stats, the model slot). Returns the shield
 * put on (its model is queued), or NULL. */
static vs_main_inventoryShield* shield_swap(vs_main_inventoryWeapon* w, int two)
{
    vs_main_inventoryShield* shields = vs_main_inventory.shields;
    vs_main_inventoryShield* on = NULL;
    vs_main_inventoryShield* want = NULL;
    int i;

    for (i = 0; i < VS_INVENTORY_SHIELDS; ++i) {
        if (shields[i].isEquipped)
            on = &shields[i];
        if (!two && (SHIELD_SLOTS(&shields[i]) & SLOT_BIT(w->gems[3])) && shields[i].base.id)
            want = &shields[i];
    }
    if (want == on)
        return NULL;
    for (i = 0; i < VS_INVENTORY_SHIELDS; ++i)
        shields[i].isEquipped = 0;
    if (want)
        want->isEquipped = 1;
    vs_battle_equipShield(want);
    vs_content_releaseWeaponModel(1);
    return want;
}

/* One load queue entry. direct: written in place at *q (the field swap's
 * original way: it starts with the queue empty and writes entries 0, 1, 2
 * field by field), else a zeroed entry through vs_battle_populateDataSlot
 * (the first free one, as MENU3 _populateDataSlot). */
static void queue_entry(vs_battle_objectData** q, int direct, int type, int index, int model, int material)
{
    vs_battle_objectData local;
    vs_battle_objectData* e = direct ? *q : &local;

    if (!direct)
        vs_main_bzero(&local, sizeof local);
    e->dataType = type;
    e->index = index;
    e->modelId = model;
    if (type == 3)
        e->destination = vs_battle_characterState->equipmentModels[index];
    e->actorId = 0;
    if (type == 3) {
        e->asset.attachmentSlot = 240 + index;
        e->material = material;
    }
    if (direct)
        ++*q;
    else
        vs_battle_populateDataSlot(&local);
}

/* _loadObjectData's queue for actor 0: the category's animations when they
 * change, the weapon model slot freed, then the weapon's model (wep 0: none)
 * and the shield's (NULL: none; index 1: wepId >= 96). */
static void queue_models(int category, int wep, int material, vs_main_inventoryShield* shield, int direct)
{
    vs_battle_objectData* q = vs_battle_objectDataSlots;
    int i;

    if (vs_actors_actorRecords[0]->sequenceModelId != category) {
        vs_content_releaseActorSequence(0, 0);
        queue_entry(&q, direct, 7, 0, category, 0);
    }

    vs_content_releaseWeaponModel(0);

    for (;;) { /* the weapon's model, then the shield's */
        if (wep) {
            i = wep >= 96;
            queue_entry(&q, direct, 3, i, wep, material);
        }
        if (shield == NULL)
            break;
        wep = (u_char)shield->base.wepId;
        material = shield->base.material;
        shield = NULL;
    }
}

/* The equip menu's sequence (MENU3 _equipWeaponMenu and _loadObjectData) on
 * actor 0; the main loop processes the load queue. */
static void begin_swap(vs_main_inventoryWeapon* w)
{
    vs_main_inventoryBlade* blade = &vs_main_inventory.blades[w->blade - 1];
    vs_main_inventoryShield* shield;
    int i;
    int category = (u_char)blade->category;
    int wep = (u_char)blade->wepId;
    int material = blade->material;

    for (i = 0; i < VS_INVENTORY_WEAPONS; ++i)
        vs_main_inventory.weapons[i].isEquipped = 0;
    w->isEquipped = 1;

    /* A two-handed weapon drops the shield, a one-handed one gets the slot's. */
    shield = shield_swap(w, two_handed_category(category));

    vs_battle_equipWeapon(w);

    queue_models(category, wep, material, shield, 1);

    s.target = w;
    vs_battle_execMode = 0; /* hold the world as the menu does (mode 0 does nothing) */
    s.loading = 1;
    ++s.swaps;
}

/* The moments a swap may start: no screen transition, no chain/defense
 * ability timing, the actor idle, nothing loading. */
static int swap_allowed(void)
{
    return ((vs_battle_screenTransitionStep - 1) >= 2U) && (vs_battle_screenTransitionStep != 4)
        && !(vs_actors_actorStateFlags(0) & 0x6000) && (vs_battle_actorStats(vs_battle_characterState)->actionRecoveryTimer == 0)
        && (vs_actors_isActorActionAnimationBusy(0) == 0) && (vs_battle_objectDataSlots[0].dataType == 0);
}

/* The sound, then sheathe first when the weapon is drawn, else swap at once. */
static void start_swap(vs_main_inventoryWeapon* w)
{
    vs_battle_playMenuChangeSfx();
    s.redraw = vs_battle_characterState->weaponDrawn & 1;
    if (s.redraw) {
        vs_battle_beginAshleyWeaponToggle();
        vs_battle_execMode = 0;
        s.target = w;
        s.wait = SHEATHE_TIMEOUT;
        s.loading = 2;
    } else {
        begin_swap(w);
    }
}

/* The equipped weapon into slot n; the weapon there loses it. Already in slot
 * n: the slot clears. n == 0: its own slot (clear), else the first free one.
 * Returns 1 when something changed. */
static int assign(int n)
{
    vs_main_inventoryWeapon* e;
    vs_main_inventoryWeapon* other;
    int current = equipped_weapon();

    if (current < 0) {
        vs_battle_playInvalidSfx();
        return 0;
    }
    e = &vs_main_inventory.weapons[current];
    if (n == 0) {
        n = e->gems[3];
        if (n == 0) {
            for (n = 1; n < 9 && in_slot(n); ++n) {
            }
            if (n == 9) {
                vs_battle_playInvalidSfx();
                return 0;
            }
        }
    }
    ++s.assigns;
    if (e->gems[3] == n) {
        e->gems[3] = 0;
        shield_bind(n, 0);
        vs_battle_playMenuLeaveSfx();
        return 1;
    }
    other = in_slot(n);
    if (other != NULL)
        other->gems[3] = 0;
    shield_bind(e->gems[3], 0); /* the slot it leaves has no weapon any more */
    shield_bind(n, !two_handed(e));
    e->gems[3] = n;
    vs_battle_playMenuSelectSfx();
    return 1;
}

/* Text in the game's small menu font (font table 0, glyphs in VRAM whenever
 * the field runs), at most max characters of 6 px. flags: bits 0-2 the
 * alignment (pixels per character the start moves left: 0 left, 3 centre, 6
 * right), bits 3.. the palette. Names separate words with `0xFA n` and prose
 * with 0x8F: both are drawn as one 0x8F; trailing blanks are dropped. */
static void draw_small(const u_char* text, int xy, int max, int flags)
{
    const u_char* e = text;
    int n = 0; /* characters that fit */
    int k = 0; /* characters up to the last visible one */
    int x = (short)xy;
    int c;

    while (n < max && (c = *e) != 0xE7) {
        ++n;
        e += 1 + (c == 0xFA);
        if (c != 0xFA && c != 0x8F)
            k = n;
    }
    x -= k * (flags & 7);
    vs_battle_setFontStyle(flags >> 3);
    pc_frame_text_host_begin(); /* (the option's overlay is the host's text: draw_items.h) */
    for (; k != 0; --k) {
        c = *text;
        if (c == 0xFA) {
            c = 0x8F;
            ++text;
        }
        ++text;
        x = vs_battle_printVariableWidthFontChar(
            c, x, (xy >> 16) - 1, (u_long*)((char*)vs_scratch_menu()->overlayOrderingTable - 12));
    }
    pc_frame_text_host_end();
}

/* hud/hud_draw.cpp: with ui_text font a line is queued for the labels style (1: the game's glyphs are not drawn). */
extern int pc_weapon_slots_text_add(const char* utf8, int x, int y, int align, int palette) __attribute__((weak));
extern int pc_ui_text_decode(const unsigned char* text, int max_bytes, char* out, int out_size);
extern int pc_weapon_slots_text_json(char* out, int size) __attribute__((weak)); /* hud/hud_draw.cpp */

/* draw_small's line, set in the labels style when ui_text font is on: the palette's colour (4..7 -> 0..3), the alignment
 * (flags bits 0-2: 0 left, 3 centre, 6 right). */
static void draw_text(const u_char* text, int xy, int max, int flags)
{
    char utf8[64];
    int align = (flags & 7) == 6 ? 2 : (flags & 7) == 3 ? 1 : 0;
    /* (a string decoded for the modern menus collapses its blanks: the hint's gap between its two halves stays) */
    const char* gap = text == hints[0] ? "SELECT: ASSIGN    START: SHIELD" : NULL;
    if (gap != NULL)
        snprintf(utf8, sizeof utf8, "%s", gap);
    if (pc_weapon_slots_text_add != NULL && (gap != NULL || pc_ui_text_decode(text, max, utf8, sizeof utf8) > 0)
        && pc_weapon_slots_text_add(utf8, (short)xy, xy >> 16, align, (flags >> 3) - 4))
        return;
    draw_small(text, xy, max, flags);
}

/* button_prompts.c: the D-pad's arms with a usable action (its mode actions). */
void pc_button_prompts_cross_action(int arm, int usable);

/* vs_battle_drawShortcutHud (the L2 overlay) asks for each label, ids 4..7 then 0..3. Not
 * in weapon mode: the game's answer. In weapon mode the label sprite is not
 * drawn (0): the bullet and the weapon's name are drawn here instead. Ids
 * 4..7 sit by the D-pad's up, left, right and down arms: an arm has a usable
 * action when its label is drawn bright (0x180; 0x140 is the dimmed one) or
 * its slot holds a weapon. */
int pc_weapon_slots_label(int id)
{
    const u_char* t;
    const int* xy;
    vs_main_inventoryWeapon* w;
    int step;

    if (!s.wmode) {
        int sprite = vs_battle_shortcutIconBrightness(id);
        if (id >= 4)
            pc_button_prompts_cross_action(id - 4, sprite == 0x180);
        return sprite;
    }
    t = labels[id];
    xy = pc_qol_weapon_slots_label[id];
    w = in_slot(t[1]);
    if (id >= 4)
        pc_button_prompts_cross_action(id - 4, w != NULL);
    step = (u_char)vs_battle_rowAnimationSteps[vs_battle_shortcutHudAnimationStep];
    if (id >= 4)
        step = -step;
    vs_battle_drawShortcutButtonMarker(((xy[2] + step) & 0xFFFF) | (xy[3] << 16), w ? 0x180 : 0x140);
    if (w) { /* an empty slot shows the bullet only */
        draw_text((const u_char*)w->name, ((xy[0] + step) & 0xFFFF) | (xy[1] << 16), t[0],
            ((id & 1) * 6) | (palettes[s.assign * 2 + (w->isEquipped & 1)] << 3));
    }
    if (id == 4 && vs_battle_shortcutHudAnimationStep == 0) /* the line under the overlay: what Select does */
        draw_text(hints[s.assign], (pc_qol_weapon_slots_hint[0] & 0xFFFF) | (pc_qol_weapon_slots_hint[1] << 16), 30,
            3 | (palettes[4 + s.assign] << 3));
    return 0;
}

/* L2 + R2 held in the shortcut mode (6): Start writes shields, Select toggles
 * assign mode, a slot button assigns or equips. new_dpad: real D-pad buttons
 * that went down this frame. The game's own shortcut handler sees none of
 * these buttons while L2 + R2 are held. */
static void slot_mode(int new_dpad)
{
    int pressed = vs_main_buttonsPressed.all;
    int events = (pressed & PAD_FACE) | new_dpad;
    vs_main_inventoryWeapon* w;
    int k;

    vs_main_buttonsPressed.all &= ~(PAD_DPAD | PAD_FACE | PAD_SELECT | PAD_START);
    vs_main_buttonRepeat &= ~(PAD_DPAD | PAD_FACE | PAD_SELECT | PAD_START);
    if (pressed & PAD_START) { /* one press, one write; swallowed (no first-person view) */
        shield_all();
        return;
    }
    if (pressed & PAD_SELECT) {
        s.assign ^= 1;
        if (s.assign)
            vs_battle_playMenuSelectSfx();
        else
            vs_battle_playMenuLeaveSfx();
        return;
    }
    for (k = 0; k < 8; ++k) {
        if ((events >> slot_bits[k]) & 1)
            break;
    }
    if (k == 8)
        return;
    ++k;
    if (s.assign) {
        if (assign(k))
            s.assign = 0;
        return;
    }
    w = in_slot(k);
    if (w == NULL || w->isEquipped || !swap_allowed()) {
        vs_battle_playInvalidSfx();
        return;
    }
    vs_field_endShortcutMenu(); /* the game's own way out of the shortcut mode */
    start_swap(w);
}

/* After a reload drained: the idle animation (1 sheathed, 101 drawn) on the
 * category's table, the pose and the model flags. */
static void finish_models(D_800F4538_t* a, int animation)
{
    vs_actors_recordAppearance(a)->animationTableToken = 0;
    vs_actors_playActorAnimation(0, animation, 0, 0);
    vs_actors_advanceSkeletalAnimation(a, &a->pose, 1);
    vs_main_memcpy(&a->blendPose, &a->pose, sizeof a->blendPose);
    a->pose.frame = 0;
    vs_actors_setActorWeaponDrawn(0, vs_actors_recordAppearance(a)->instance.weaponDrawn, 2);
}

/* The swap state machine, one step per frame; 1 while it holds the frame. */
static int swap_step(void)
{
    D_800F4538_t* a = vs_actors_actorRecords[0];
    vs_battle_textBox* box;

    if (vs_battle_execMode == 0) {
        vs_actors_setDirectMovement(0, 0, 0); /* stand still, as the game does while (un)sheathing */
    } else if (s.loading == 2) {
        s.loading = 0; /* something else took over the world: give up */
        return 1;
    }
    if (s.loading == 2) {
        if (vs_actors_isActorActionAnimationBusy(0) == 0 || --s.wait <= 0)
            begin_swap(s.target);
        return 1;
    }
    if (vs_battle_objectDataSlots[0].dataType != 0)
        return 1;
    /* The queue drained: restart the idle animation on the (maybe new)
     * category's table and refresh the pose and the model flags, as
     * vs_menu_frameworkResetAshleyEquipmentPose does after the menu changed the weapon. */
    finish_models(a, 1);
    if (vs_battle_execMode == 0) {
        if (s.redraw)
            vs_battle_beginAshleyWeaponToggle(); /* draw the new weapon (mode 10) */
        else
            vs_battle_execMode = 1;
        box = &vs_battle_textBoxes[7];
        if (box->state == 0 || s.msg) {
            vs_battle_initInformationTextBox(informationTextBoxHeaderNone);
            vs_battle_setTextBox(7, s.target->name);
            s.msg = pc_qol_weapon_slots_name_ticks > 0 ? pc_qol_weapon_slots_name_ticks : 1;
        }
    }
    s.loading = 0;
    return 0;
}

static void menu_step(void);

/* vs_battle_exec's pad read. With the option off: vs_main_processPadState
 * alone (a swap that is under way still finishes). Every frame, with the
 * option on or off: the modern menus' heartbeat and their model reload's
 * progress (menu_step), so neither depends on the menu still running. */
int pc_weapon_slots_process_pad(void)
{
    int ret = vs_main_processPadState(); /* a soft reset leaves from here (a jump to the title phase, main.c _enterPhase) */
    int dpad, new_dpad, mode, l2, both;
    vs_battle_textBox* box;

    s.in_battle = 1;
    pc_ui_menu_heartbeat();
    menu_step();

    if (!pc_qol_weapon_slots) {
        /* Never on: nothing here runs. Turned off: what was under way ends. */
        s.wmode = s.assign = 0;
        if (s.msg) {
            box = &vs_battle_textBoxes[7];
            if ((unsigned long)((char*)box->string - (char*)vs_main_inventory.weapons)
                < sizeof vs_main_inventory.weapons)
                vs_battle_dismissTextBox(7);
            s.msg = 0;
        }
        if (s.loading)
            swap_step();
        return ret;
    }

    /* The real D-pad: the game ORs the left stick into the D-pad bits. */
    dpad = (vs_main_padInput[0].buttons & PAD_DPAD) & vs_main_buttonsState;
    new_dpad = dpad & ~s.raw;
    s.raw = dpad;

    /* The weapon name box: ours while box 7 still shows an inventory name. */
    if (s.msg) {
        box = &vs_battle_textBoxes[7];
        if ((unsigned long)((char*)box->string - (char*)vs_main_inventory.weapons)
            >= sizeof vs_main_inventory.weapons) {
            s.msg = 0; /* the game took the box over */
        } else if (!FIELD_MENU_CLOSED(vs_battle_menuState.currentMenu)
                   || (s.msg -= vs_gametime_tickspeed) <= 0) {
            vs_battle_dismissTextBox(7);
            s.msg = 0;
        }
    }

    if (s.loading && swap_step())
        return ret;

    /* L2 + R2: the overlay shows weapons. The mode stays on until the overlay
     * is hidden, so the game's labels do not flash while it slides out. With
     * the shortcut menu tapped open (shortcut_menu tap) L2 is up: the open
     * menu stands for it, and R2 held alone shows the weapons. */
    mode = vs_battle_execMode;
    l2 = (vs_main_buttonsState & PAD_L2) || (pc_shortcut_menu && mode == 6);
    both = l2 && (vs_main_buttonsState & PAD_R2);
    if (both) {
        if (FIELD_MENU_CLOSED(vs_battle_menuState.currentMenu) && (mode == 1 || mode == 6))
            s.wmode = 1;
    } else {
        s.assign = 0;
        if (l2 || vs_battle_shortcutHudAnimationStep == 10)
            s.wmode = 0;
    }

    if (!FIELD_MENU_CLOSED(vs_battle_menuState.currentMenu))
        return ret;
    migrate();
    if (mode == 6) {
        if (both)
            slot_mode(new_dpad);
        return ret;
    }
    /* R2 + Select: the one input outside the overlay that changes slots. */
    if (mode == 1 && (vs_main_buttonsState & PAD_R2) && (vs_main_buttonsPressed.all & PAD_SELECT)) {
        if (equipped_weapon() >= 0)
            assign(0);
        vs_main_buttonsPressed.all &= ~PAD_SELECT;
        vs_main_buttonRepeat &= ~PAD_SELECT;
    }
    return ret;
}

/* RPC weapon_slots: the option, the state and the slots. */
void pc_weapon_slots_json(char* out, unsigned size)
{
    char* p = out;
    int i;
    if (size < 2048) {
        if (size)
            *out = 0;
        return;
    }
    p += sprintf(p,
        "{\"enabled\":%d,\"overlay\":%d,\"assign\":%d,\"loading\":%d,\"swaps\":%d,\"assigns\":%d,"
        "\"field_mode\":%d,\"equipped\":%d,\"menu_reload\":%d,\"weapons\":[",
        pc_qol_weapon_slots != 0, s.wmode, s.assign, s.loading, s.swaps, s.assigns, (int)vs_battle_execMode,
        equipped_weapon(), s.menu);
    for (i = 0; i < VS_INVENTORY_WEAPONS; ++i) {
        vs_main_inventoryWeapon* w = &vs_main_inventory.weapons[i];
        p += sprintf(p, "%s{\"blade\":%d,\"equipped\":%d,\"slot\":%d}", i ? "," : "", w->blade,
            w->isEquipped != 0, w->gems[3]);
    }
    p += sprintf(p, "],\"shields\":[");
    for (i = 0; i < VS_INVENTORY_SHIELDS; ++i) {
        vs_main_inventoryShield* shield = &vs_main_inventory.shields[i];
        p += sprintf(p, "%s{\"id\":%d,\"equipped\":%d,\"slots\":%d}", i ? "," : "", shield->base.id,
            shield->isEquipped != 0, SHIELD_SLOTS(shield));
    }
    p += sprintf(p, "],\"name_ticks\":%d,\"msg\":%d,\"hint\":[%d,%d],\"labels\":[", pc_qol_weapon_slots_name_ticks,
        s.msg, pc_qol_weapon_slots_hint[0], pc_qol_weapon_slots_hint[1]);
    for (i = 0; i < 8; ++i) {
        const int* xy = pc_qol_weapon_slots_label[i];
        p += sprintf(p, "%s[%d,%d,%d,%d]", i ? "," : "", xy[0], xy[1], xy[2], xy[3]);
    }
    p += sprintf(p, "]");
    /* What Ashley's battle record has on (the equip routines' result): the
     * inventory index of the weapon and the shield (0 none), the model's
     * category. Only in battle: over the title they are a past battle's. */
    if (s.in_battle && vs_battle_characterState && vs_battle_actorStats(vs_battle_characterState) && vs_actors_actorRecords[0]) {
        vs_battle_actor2* actor = vs_battle_actorStats(vs_battle_characterState);
        p += sprintf(p, ",\"actor_weapon\":%d,\"actor_shield\":%d,\"actor_category\":%d,\"weapon_drawn\":%d",
            actor->weapon.index, actor->shield.index, vs_actors_actorRecords[0]->sequenceModelId,
            vs_battle_characterState->weaponDrawn & 1);
    }
    if (pc_weapon_slots_text_json) { /* the typography the lines were last drawn with (RPC weapon_slots) */
        p += sprintf(p, ",\"text\":");
        p += pc_weapon_slots_text_json(p, 900);
    }
    sprintf(p, "}");
}

/* ---- Modern menus (pc/src/ui/equip_bridge.c) ---- */

/* 1 when pc_weapon_slots_menu_models would queue now (no load or swap under
 * way): the bridge asks before it changes any equipment. */
int pc_weapon_slots_menu_can_load(void)
{
    return !(s.loading || s.menu || vs_battle_objectDataSlots[0].dataType != 0 || !vs_actors_actorRecords[0]);
}

/* Reload actor 0's weapon and shield models after the caller equipped them
 * (vs_battle_equipWeapon/Shield and the isEquipped flags, MENU3's order): w
 * NULL is bare hands (category 10, no model), shield NULL none. Both model
 * slots are reloaded, also for a shield change, where MENU3 _equipShieldMenu
 * reloads only the shield's: the weapon's model and texture come back the
 * same (ui_equip_smoke compares the model headers and actor 0 with the
 * original's after each change), at the cost of one more queue entry. The
 * field mode (vs_battle_execMode) is left alone; the main
 * loop drains the queue at the top level and pc_weapon_slots_menu_busy
 * finishes. 0 when queued, -1 when a load or a swap is under way. */
int pc_weapon_slots_menu_models(vs_main_inventoryWeapon* w, vs_main_inventoryShield* shield)
{
    vs_main_inventoryBlade* blade = w && w->blade ? &vs_main_inventory.blades[w->blade - 1] : NULL;

    if (!pc_weapon_slots_menu_can_load())
        return -1;
    if (shield && !shield->base.id)
        shield = NULL;
    vs_content_releaseWeaponModel(1); /* the shield's model slot (queue_models frees the weapon's) */
    queue_models(blade ? (u_char)blade->category : 10, blade ? (u_char)blade->wepId : 0,
        blade ? blade->material : 0, shield, 0);
    s.menu = 1;
    return 0;
}

/* A menu model reload's progress: on the frame the queue drains it runs the
 * finish. The finish is the equip menu's own for actor 0 (MENU3
 * _loadObjectData, queue drained: vs_menu_frameworkResetAshleyEquipmentPose: the models' drawn flags, the
 * idle (drawn: 101) set up in place), not the field swap's restart through
 * vs_actors_playActorAnimation: Ashley's animation state after the menu is then the
 * original's (pc/tests/ui_equip_smoke.py compares it). Runs from
 * process_pad every frame and from pc_weapon_slots_menu_busy (whichever
 * comes first after the drain). */
static void menu_step(void)
{
    if (!s.menu || vs_battle_objectDataSlots[0].dataType != 0)
        return;
    s.menu = 0;
    if (vs_actors_actorRecords[0])
        vs_menu_frameworkResetAshleyEquipmentPose();
}

/* The game left the battle loop (soft reset, title, ending: menu_bridge.c
 * pc_ui_menu_reset): a menu reload queued before is not the next scene's
 * actor 0's, its finish must not run there; until the battle loop runs again
 * the battle records are stale (RPC weapon_slots leaves them out). */
void pc_weapon_slots_left_battle(void)
{
    s.menu = 0;
    s.in_battle = 0;
}

/* 1 while a menu model reload runs (the finish runs on the tick the queue
 * drains, see menu_step). */
int pc_weapon_slots_menu_busy(void)
{
    menu_step();
    return s.menu;
}

/* The quick slot (1..8, 0 none) of inventory weapon weapon_index (0-based,
 * vs_main_inventory.weapons[]). */
int pc_weapon_slots_get(int weapon_index)
{
    vs_main_inventoryWeapon* w;

    if (weapon_index < 0 || weapon_index >= 8)
        return 0;
    w = &vs_main_inventory.weapons[weapon_index];
    return w->blade && w->gems[3] <= 8 ? w->gems[3] : 0;
}

/* The shield (0-based vs_main_inventory.shields[] index) of slot 1..8, or -1. */
int pc_weapon_slots_shield_for(int slot)
{
    int i;

    if (slot < 1 || slot > 8)
        return -1;
    for (i = 0; i < VS_INVENTORY_SHIELDS; ++i) {
        vs_main_inventoryShield* shield = &vs_main_inventory.shields[i];
        if ((SHIELD_SLOTS(shield) & SLOT_BIT(slot)) && shield->base.id)
            return i;
    }
    return -1;
}

/* Slot n's shield bit on shield `index` only (-1: none). */
static void bind_shield_index(int n, int index)
{
    int i;
    for (i = 0; i < VS_INVENTORY_SHIELDS; ++i) {
        vs_main_inventoryShield* shield = &vs_main_inventory.shields[i];
        if (i == index)
            SHIELD_SLOTS(shield) |= SLOT_BIT(n);
        else
            SHIELD_SLOTS(shield) &= ~SLOT_BIT(n);
    }
}

/* Inventory weapon weapon_index (0-based) into slot 1..8 with shield
 * shield_index (0-based; -1 none; ignored for a two-handed weapon), as
 * assign() does: the weapon there loses the slot, the slot this weapon
 * leaves loses its shield. No sound, no equip. */
void pc_weapon_slots_set(int slot, int weapon_index, int shield_index)
{
    vs_main_inventoryWeapon* w;
    vs_main_inventoryWeapon* other;

    if (slot < 1 || slot > 8 || weapon_index < 0 || weapon_index >= 8)
        return;
    w = &vs_main_inventory.weapons[weapon_index];
    if (!w->blade)
        return;
    if (shield_index < 0 || shield_index >= 8 || !vs_main_inventory.shields[shield_index].base.id || two_handed(w))
        shield_index = -1;
    if (w->gems[3] != slot) {
        other = in_slot(slot);
        if (other != NULL)
            other->gems[3] = 0;
        if (w->gems[3] >= 1 && w->gems[3] <= 8)
            bind_shield_index(w->gems[3], -1);
        w->gems[3] = slot;
    }
    bind_shield_index(slot, shield_index);
    ++s.assigns;
}

/* Slot 1..8 empty: its weapon loses it, no shield is bound to it. */
void pc_weapon_slots_clear(int slot)
{
    vs_main_inventoryWeapon* w;

    if (slot < 1 || slot > 8)
        return;
    while ((w = in_slot(slot)) != NULL)
        w->gems[3] = 0;
    bind_shield_index(slot, -1);
    ++s.assigns;
}
