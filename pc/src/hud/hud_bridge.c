/* HUD elements, the game side (hud.h; battle builds, compiled with the game
 * headers): src's PC_HUD hook (hud_hook.h) reads the game's record into a
 * pc_hud_fields copy and, when hud_elements.cpp says a claim is honoured,
 * turns the element's quads into no-ops (their packets' length 0: the links
 * stay, the GPU skips them; draw-mode packets kept, so nothing after them
 * changes). rood.dev.show's moments: the game's own spawner and the hold
 * (the record's age pinned each vsync).
 *
 * The game's labels (D_800F1BAC_t, BATTLE.PRG 2842C.c vs_battle_updateAndDrawFloatingLabels's loop):
 *   status: vs_battle_drawAbilityTimingResult from case 4 (TOO FAST!, FAST!, SLOW!, TOO SLOW!, or
 *     COOL!, GOOD!, ... for a well-timed chain): value the timing,
 *     displayTextLen the success word, frame the age; gone at 46. Sprites.
 *   chain: vs_battle_drawChainCount from case 5 ("3 CHAINS"): value the count; gone at 91.
 *   buff: vs_battle_drawEquipmentStatChange from case 6 (kind 7 waits for the equipment menu to
 *     close, vs_battle_activateQueuedEquipmentStatLabels): colorFlags the equipment (vs_battle_statChangeFirstWordRects's words), limb
 *     the class or affinity (vs_battle_statChangeSecondWordRects's), value the amount (0x8000 a loss),
 *     queueDelay its place in the queue (shown below 0), scaleY the rows it rose;
 *     gone at 61. Textured quads: the two words, the sign, the digits.
 *   damage: vs_battle_drawActorValueLabel from case 1: u8[1] the actor, colorFlags 0 HP, 1 MP, 3..8
 *     a stat change (its icon: HP, MP, STR, INT, AGL, RISK, and a sign first:
 *     vs_battle_drawValueLabelCaption; the word named from ui_labels.h), value the amount
 *     (0x8000 damage, else healing), the digits in displayText; gone at 31.
 *     Textured quads.
 *   travel: not the game's (fast_travel_prompt.cpp records it); its show is
 *     fast_travel.c's forced prompt.
 *   name_window: text box 7 with vs_battle_displaySceneMessage's text
 *     (vs_menu_sceneNotificationBuffer, allocated there and freed by vs_menu_closeSceneMessage; drawn as a band
 *     across the bottom of the screen, vs_menu_drawInformationBoxBackdrop); the hook at its
 *     end (pc_hud_name_window) gives its message and action and starts its age;
 *     read each vsync (pc_hud_bridge_name_window, an event: never suppressed).
 *     Its show opens it (the battle's own closes it when its action ends; the
 *     field nothing: the hold keeps it, a show without hold is closed after its
 *     life, both only if it is still the one shown). */
#include <limits.h>
#include "common.h"
#include <string.h>
#include "../../../pc/src/game/spriteItem.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "../widescreen.h"
#include "../ui/vs_encode.h"
#include "../classic/classic_parity.h"
#include "../classic/classic_hook.h"
#include "../../../pc/src/game/include/gpu.h" /* (vs_mainmenu_renderButtonBackground's packets) */
#include "hud.h"
#include "ui_damage.h"

extern int pc_frame_ui_add(const pc_ui_record*, int first, int end) __attribute__((weak));
extern int pc_hw_active __attribute__((weak));
extern int pc_photo_hide_hud(void) __attribute__((weak));
#include "../draw_items.h"
#include "../menu_edges.h"
/* The element records the hooks build each call (their statics): scratch of the host, fully made again every call, read by the claim; not the game's
 * memory, which the state proofs (classic_parity) compare between a claim's draw and the game's own. */
#define HUD_HOST __attribute__((section(".data.rood_host")))


extern short vs_battle_floatingLabelCount; /* the labels in vs_battle_floatingLabels */
int vs_battle_renderBattleAbilityTimingResult(int arg0);
int vs_battle_queueChainCount(int count);                              /* chain */
int vs_battle_queueActorValueLabel(int actor, int limb, int amount, int kind); /* damage */
int vs_battle_queueEquipmentStatChangeLabel(int slot, int stat, int amount);        /* buff (kind 7) */
void vs_battle_activateQueuedEquipmentStatLabels(void);                                  /* kind 7 -> 6 */
void pc_fast_travel_force_prompt(int on);                  /* fast_travel.c */
const char* pc_ui_text_label_at(int page_x, int page_y, int u0, int v0, int u1, int v1) __attribute__((weak));
int pc_fast_travel_prompt_is_forced(void);

void pc_hud_element(int kind, void* record, int x, int y, void* first, void* end);
void pc_hud_name_window(int message, int action);
extern unsigned pc_vsync_count(void) __attribute__((weak));
extern int* vs_menu_sceneNotificationBuffer; /* the name window's text (5BF94.c) */
extern char vs_menu_sceneNotificationTimer; /* its countdown (vs_menu_pollSceneMessage) */
int pc_ui_text_decode(const unsigned char* text, int max_bytes, char* out, int out_size); /* ui_text.c */
static void classic_packets(const pc_hud_classic_cmd* cmds, int n, int anchor, int kind, int shadowed);
int pc_classic_walk_slots(const int* offsets, int count, int with_unk8, int enclosing, const void* first,
    const void* end, pc_classic_packet* out, int max); /* classic_bridge.c */
static pc_view_layer classic_layer(int anchor)
{
    switch (anchor) {
    case PC_HUD_ANCHOR_LEFT: return PC_LAYER_CLASSIC_LEFT;
    case PC_HUD_ANCHOR_RIGHT: return PC_LAYER_CLASSIC_RIGHT;
    case PC_HUD_ANCHOR_GAME: return PC_LAYER_DEFAULT;
    default: return PC_LAYER_CENTERED_IMAGE;
    }
}
void _renderDigit(int font, int xy, int digit, u_long* before); /* 5BF94.c */

/* The ordering-table slot each kind's game drawing links into (bytes from vs_scratch.depthOt): the status
 * words and the chain count -16 (vs_battle_drawAbilityTimingResult, vs_battle_drawChainCount), a buff +8 (vs_battle_drawEquipmentStatChange), a number -20
 * (vs_battle_drawActorValueLabel) and a word over an actor -20, the timer -4 (_renderTimer), an emote its own (its actor's
 * depth: element_slot) (vs_battle_drawLockedFloatingLabel, vs_battle_drawActorStatusLabel, its arrow vs_battle_drawStatusRemovalMarker), the
 * gauges -12 (their bars, labels and separators; their digits -16), a target row its own (vs_scratch.frontOt + 8, the
 * selected + 4: element_slot) and its leader lines vs_scratch.frontOt, the area target's marker -4, MAINMENU's background
 * its own (_backgroundOtOffset: element_slot), its command title, rows, hand and tab arrows vs_scratch.frontOt (a row's
 * emit links at unk8 - 4 .. + 12: d.menu_row's own). A classic draw links its packets there too, unless it names another (d.layer). */
static const int kind_slot[PC_HUD_KINDS] = { 0, -16, -16, 8, -20, 0, 0, 0, -12, -4, -4, -12, PC_HUD_LAYER_UNK8, -20, -4,
    PC_HUD_LAYER_ELEMENT, 0, 0, 0, PC_HUD_LAYER_ELEMENT, PC_HUD_LAYER_ELEMENT, PC_HUD_LAYER_UNK8, -4,
    PC_HUD_LAYER_ELEMENT, PC_HUD_LAYER_UNK8, PC_HUD_LAYER_UNK8, PC_HUD_LAYER_UNK8, PC_HUD_LAYER_UNK8, PC_HUD_LAYER_UNK8,
    PC_HUD_LAYER_UNK8, PC_HUD_LAYER_UNK8, -24, -12, PC_HUD_LAYER_UNK8, -12, -12, PC_HUD_LAYER_UNK8, PC_HUD_LAYER_UNK8,
    PC_HUD_LAYER_UNK8, PC_HUD_LAYER_UNK8, PC_HUD_LAYER_UNK8, PC_HUD_LAYER_UNK8, 0, 0, -28, 0, 0, 0 };
static int element_slot HUD_HOST; /* PC_HUD_LAYER_ELEMENT: the slot the element just recorded was linked into */
static const int gauge_slots[2] = { -12, -16 };
/* (the classic layer's kinds are the HUD layer's, by number) */
typedef char pc_hud_classic_kinds_agree[PC_CLASSIC_STATUS == PC_HUD_STATUS && PC_CLASSIC_CHAIN == PC_HUD_CHAIN
            && PC_CLASSIC_BUFF == PC_HUD_BUFF && PC_CLASSIC_DAMAGE == PC_HUD_DAMAGE && PC_CLASSIC_GAUGES == PC_HUD_GAUGES
            && PC_CLASSIC_FIGURE == PC_HUD_FIGURE && PC_CLASSIC_STATUS_ICONS == PC_HUD_STATUS_ICONS
            && PC_CLASSIC_BATTLE_MODE == PC_HUD_BATTLE_MODE && PC_CLASSIC_ABILITY_ICONS == PC_HUD_ABILITY_ICONS
            && PC_CLASSIC_ACTOR_WORD == PC_HUD_ACTOR_WORD && PC_CLASSIC_TIMER == PC_HUD_TIMER
            && PC_CLASSIC_EMOTE == PC_HUD_EMOTE && PC_CLASSIC_TEXT_FRAME == PC_HUD_TEXT_FRAME
            && PC_CLASSIC_TEXT_BAND == PC_HUD_TEXT_BAND && PC_CLASSIC_BOX_TEXT == PC_HUD_BOX_TEXT
            && PC_CLASSIC_IMAGE == PC_HUD_IMAGE && PC_CLASSIC_TARGET_ROW == PC_HUD_TARGET_ROW
            && PC_CLASSIC_TARGET_LINE == PC_HUD_TARGET_LINE && PC_CLASSIC_TARGET_MARKER == PC_HUD_TARGET_MARKER
            && PC_CLASSIC_MENU_BACKGROUND == PC_HUD_MENU_BACKGROUND && PC_CLASSIC_MENU_COMMAND == PC_HUD_MENU_COMMAND
            && PC_CLASSIC_MENU_ROW == PC_HUD_MENU_ROW && PC_CLASSIC_MENU_CURSOR == PC_HUD_MENU_CURSOR
            && PC_CLASSIC_MENU_TABS == PC_HUD_MENU_TABS && PC_CLASSIC_OPTION_VALUE == PC_HUD_OPTION_VALUE
            && PC_CLASSIC_ITEMS_CATEGORY == PC_HUD_ITEMS_CATEGORY
            && PC_CLASSIC_ITEMS_STATUS_BUTTON == PC_HUD_ITEMS_STATUS_BUTTON && PC_CLASSIC_EQUIP_STATS == PC_HUD_EQUIP_STATS
            && PC_CLASSIC_DP_PP_BARS == PC_HUD_DP_PP_BARS && PC_CLASSIC_GEM_SLOTS == PC_HUD_GEM_SLOTS
            && PC_CLASSIC_STAT_PAGE == PC_HUD_STAT_PAGE && PC_CLASSIC_OK_MARK == PC_HUD_OK_MARK
            && PC_CLASSIC_STORAGE_BUTTONS == PC_HUD_STORAGE_BUTTONS && PC_CLASSIC_STORAGE_COUNTS == PC_HUD_STORAGE_COUNTS
            && PC_CLASSIC_LOOT_CAPACITIES == PC_HUD_LOOT_CAPACITIES && PC_CLASSIC_DISCARD_COUNT == PC_HUD_DISCARD_COUNT
            && PC_CLASSIC_RENAME_GRID == PC_HUD_RENAME_GRID && PC_CLASSIC_RENAME_BOX == PC_HUD_RENAME_BOX
            && PC_CLASSIC_MENUF == PC_HUD_MENUF && PC_CLASSIC_MENUF_LOAD == PC_HUD_MENUF_LOAD
            && PC_CLASSIC_MAP_ROOMS == PC_HUD_MAP_ROOMS && PC_CLASSIC_MINIMAP == PC_HUD_MINIMAP
        ? 1
        : -1];

#define STATUS_LIFE 46
#define CHAIN_LIFE 91
#define BUFF_LIFE 61
#define DAMAGE_LIFE 31

static int status_field(void)
{
    return vs_battle_roomData.isLoaded == 1 && vs_battle_characterState != NULL && vs_battle_floatingLabels != NULL
        && vs_battle_floatingLabelCount >= 0 && vs_battle_floatingLabelCount <= 32;
}

/* vs_battle_queueEquipmentStatChangeLabel's equipment codes by vs_battle_statChangeFirstWordRects's word (its switch, inverted). */
static const int slot_codes[7] = { 240, 241, 2, 3, 1, 6, 4 };
static const char* const slot_words[7] = { "WEAPON", "SHIELD", "R.ARM", "L.ARM", "HEAD", "BODY", "LEGS" };
static const char* const stat_words[13] = { "HUMAN", "BEAST", "UNDEAD", "PHANTOM", "DRAGON", "EVIL", "PHYSICS", "AIR",
    "FIRE", "EARTH", "WATER", "LIGHT", "DARKNESS" };

/* (the game's headers stand in for libc: plain helpers) */
static char* append(char* out, char* end, const char* s)
{
    while (*s && out < end - 1)
        *out++ = *s++;
    *out = 0;
    return out;
}
static char* number(char* out, char* end, int v)
{
    char digits[12];
    int n = 0;
    if (v < 0) {
        out = append(out, end, "-");
        v = -v;
    }
    do
        digits[n++] = (char)('0' + v % 10);
    while ((v /= 10) && n < 11);
    while (n && out < end - 1)
        *out++ = digits[--n];
    *out = 0;
    return out;
}

static int amount_of(const pc_hud_spawn* s) { return (s->value & 0x7FFF) | (s->sign < 0 ? 0x8000 : 0); }

/* The game's record of kind: status and chain are one at a time; a buff or a damage
 * number is the one shown (s: the one spawned; NULL: the first), not one that is ending. */
static D_800F1BAC_t* find(int kind, const pc_hud_spawn* s)
{
    D_800F1BAC_t* p;
    int i;
    if (!status_field())
        return NULL;
    p = *vs_battle_floatingLabels;
    for (i = 0; i < vs_battle_floatingLabelCount; ++i, ++p) {
        switch (kind) {
        case PC_HUD_STATUS:
            if (p->key.u16 == 4)
                return p;
            break;
        case PC_HUD_CHAIN:
            if (p->key.u16 == 5)
                return p;
            break;
        case PC_HUD_BUFF:
            if ((p->key.u8[0] == 6 || p->key.u8[0] == 7) && p->frame < BUFF_LIFE
                && (!s || (p->colorFlags == s->slot && p->limb == s->stat && p->value == amount_of(s))))
                return p;
            break;
        case PC_HUD_DAMAGE:
            if (p->key.u8[0] == 1 && p->key.u8[1] == 0 && p->frame < DAMAGE_LIFE
                && (!s || ((p->value & 0xFFFF) == amount_of(s) && (p->colorFlags & 0x7F) == (s->pool == 2 ? 3 + s->stat
                                                                                          : s->pool))))
                return p;
            break;
        }
    }
    return NULL;
}

/* A PS1 colour word's BGR at full brightness (0x80 -> 0xFF) as 0xRRGGBB. */
static unsigned full_rgb(unsigned bgr)
{
    unsigned out = 0, v;
    int i;
    for (i = 0; i < 3; ++i) {
        v = (bgr >> (8 * i)) & 255u;
        v = v * 2 > 255 ? 255 : v * 2;
        out |= v << (8 * (2 - i));
    }
    return out;
}

/* The packets [first, end) the hook saw: its quads (sprites GP0 0x64-0x67, textured
 * four-point polygons 0x2C-0x2F) in drawing order. */
#define MAX_QUADS 16
typedef struct {
    u_int* packet; /* NULL: a draw item (item) */
    int item;
    int x0, y0, x1, y1;
    unsigned rgb;
} hud_quad;

static int quads(void* first, void* end, hud_quad* out)
{
    u_int* w = first;
    u_int* stop = end;
    int count = 0;
    if (!w || !stop || stop <= w || stop - w > 10 * 64)
        return 0;
    while (w + 1 < stop && count < MAX_QUADS) {
        u_int len = w[0] >> 24, code = w[1] >> 24;
        hud_quad* q = &out[count];
        int run, run_count;
        if (pc_frame_marker((const unsigned*)w, &run, &run_count)) { /* a printer's items, placed here by a marker */
            int order[MAX_QUADS * 4], k, m = pc_frame_order(run, run_count, 0, order, MAX_QUADS * 4);
            for (k = 0; k < m && count < MAX_QUADS; ++k) {
                const pc_item* it = pc_frame_item(order[k]);
                int sprite = it && it->kind == PC_ITEM_SPRITE;
                int quad = it && it->kind == PC_ITEM_POLY && it->verts == 4 && (it->flags & PC_ITEM_TEXTURED);
                if (!sprite && !quad)
                    continue;
                q = &out[count++];
                q->packet = NULL, q->item = order[k];
                if (sprite) {
                    q->x0 = it->x[0], q->y0 = it->y[0], q->x1 = it->x[0] + it->w, q->y1 = it->y[0] + it->h;
                } else { /* (a textured quad: its corners' box) */
                    q->x0 = q->y0 = 1 << 20, q->x1 = q->y1 = -(1 << 20);
                    for (int c = 0; c < 4; ++c) {
                        q->x0 = it->x[c] < q->x0 ? it->x[c] : q->x0, q->y0 = it->y[c] < q->y0 ? it->y[c] : q->y0;
                        q->x1 = it->x[c] > q->x1 ? it->x[c] : q->x1, q->y1 = it->y[c] > q->y1 ? it->y[c] : q->y1;
                    }
                }
                q->rgb = full_rgb((unsigned)it->rgb[0][0] | (unsigned)it->rgb[0][1] << 8 | (unsigned)it->rgb[0][2] << 16);
            }
            w += 1 + len;
            continue;
        }
        if (len == 4 && (code & 0xfc) == 0x64 && w + 5 <= stop) {
            int x = (short)(w[2] & 0xffff), y = (short)(w[2] >> 16);
            q->x0 = x, q->y0 = y, q->x1 = x + (int)(w[4] & 0xffff), q->y1 = y + (int)(w[4] >> 16);
        } else if (len == 9 && (code & 0xfc) == 0x2c && w + 10 <= stop) {
            int k;
            q->x0 = q->y0 = 1 << 20, q->x1 = q->y1 = -(1 << 20);
            for (k = 0; k < 4; ++k) {
                int x = (short)(w[2 + 2 * k] & 0xffff), y = (short)(w[2 + 2 * k] >> 16);
                q->x0 = x < q->x0 ? x : q->x0, q->y0 = y < q->y0 ? y : q->y0;
                q->x1 = x > q->x1 ? x : q->x1, q->y1 = y > q->y1 ? y : q->y1;
            }
        } else {
            w += 1 + len;
            continue;
        }
        q->packet = w, q->item = -1;
        q->rgb = full_rgb(w[1] & 0xffffff);
        ++count;
        w += 1 + len;
    }
    return count;
}

/* The union of quads [a, b) as a part (and its text). */
static void part(pc_hud_fields* f, const hud_quad* q, int a, int b, const char* text)
{
    pc_hud_part* p;
    int i, x0 = 1 << 20, y0 = 1 << 20, x1 = -(1 << 20), y1 = -(1 << 20);
    if (a >= b || f->part_count >= PC_HUD_PARTS)
        return;
    for (i = a; i < b; ++i) {
        x0 = q[i].x0 < x0 ? q[i].x0 : x0, y0 = q[i].y0 < y0 ? q[i].y0 : y0;
        x1 = q[i].x1 > x1 ? q[i].x1 : x1, y1 = q[i].y1 > y1 ? q[i].y1 : y1;
    }
    p = &f->parts[f->part_count++];
    p->x = (float)x0, p->y = (float)y0, p->w = (float)(x1 - x0), p->h = (float)(y1 - y0);
    append(p->text, p->text + sizeof p->text, text);
}

/* f's box: every quad's; x, y its centre. */
static void box(pc_hud_fields* f, const hud_quad* q, int n)
{
    int i, x0 = 1 << 20, y0 = 1 << 20, x1 = -(1 << 20), y1 = -(1 << 20);
    for (i = 0; i < n; ++i) {
        x0 = q[i].x0 < x0 ? q[i].x0 : x0, y0 = q[i].y0 < y0 ? q[i].y0 : y0;
        x1 = q[i].x1 > x1 ? q[i].x1 : x1, y1 = q[i].y1 > y1 ? q[i].y1 : y1;
    }
    f->x = (float)(x0 + x1) * 0.5f, f->y = (float)(y0 + y1) * 0.5f;
    f->w = (float)(x1 - x0), f->h = (float)(y1 - y0);
}

/* Each word as vs_battle_drawAbilityTimingResult prints it (its strings' $ and wide spaces left out). */
static const char* const timing_words[] = { "TOO FAST!", "FAST!", "", "SLOW!", "TOO SLOW!" };
static const char* const success_words[] = { "COOL!", "GOOD!", "EXCELLENT!", "RIGHT ON!", "PERFECT!",
    "WELL TIMED!", "NICE!", "GREAT!" };
/* vs_battle_drawActorValueLabel's bounce, by frame. */
static const signed char bounce[] = { 0, -6, -12, -14, -16, -10, -5, -1, 0, -3, -6, -7, -8, -5, -3, -1, 0, -2, -1, 0 };

/* The parity gate (classic_parity.h): the game's drawing of the element just recorded stays live; its
 * classic claim draws into a shadow slot (packets after the game's, never linked into the ordering
 * table, then given back), normalised and compared with the game's capture. */
/* A site that drew nothing: no packets between its cursor values, and no draw items. */
static int site_empty(const void* first, const void* end)
{
    int a, b;
    pc_classic_site_items(&a, &b);
    return first == end && a == b;
}
static u_long* packet_cursor(void) { return vs_scratch.nextPrim; }
static void packet_cursor_set(u_long* p) { vs_scratch.nextPrim = p; }
static int lua_anchor HUD_HOST;
/* The parity mode's pieces that hold an edge of their own (d.edge): the packets [from, to) and the items' packets [item_from, item_to] of a
 * run of commands, and the anchor a range of them records (classic_packets). */
static struct {
    const void *from, *to, *item_from, *item_to;
    int anchor;
} shadow_runs[16] HUD_HOST;
static int shadow_run_count HUD_HOST;
static int shadow_anchor(const unsigned* tag, void* user)
{
    int i;
    (void)user;
    for (i = 0; i < shadow_run_count; ++i)
        if (((const void*)tag >= shadow_runs[i].from && (const void*)tag < shadow_runs[i].to)
            || (shadow_runs[i].item_from && (const void*)tag >= shadow_runs[i].item_from && (const void*)tag <= shadow_runs[i].item_to))
            return shadow_runs[i].anchor;
    return lua_anchor;
}
/* The parity mode's shadow slots: one word per slot a classic draw links into (its d.layer's), in place of
 * the ordering table's; walked in the table's drawing order (the higher slot first). */
#define SHADOW_SLOTS 8
static struct {
    int offset; /* bytes from vs_scratch.depthOt */
    u_long head;
} shadows[SHADOW_SLOTS] __attribute__((section(".data.rood_host"))); /* (host scratch: the phase lists use them too, and the game's state is not theirs) */
static int shadow_count __attribute__((section(".data.rood_host"))), shadowing __attribute__((section(".data.rood_host")));
/* A claim's draws as draw items (the game's own were: classic_finish): placed in the ordering table by markers
 * (a frame that has one) or not (items alone); `depth` the slot the command draws at, in words from vs_scratch.depthOt. */
static int emit_items HUD_HOST, emit_placed HUD_HOST, emit_depth HUD_HOST;
/* vs_scratch.frontOt from unk4, in bytes: the battle's own table's 16 words before it, and a frame of items alone has
 * neither pointer set. */
static int unk8_offset(void)
{
    if (emit_items && !emit_placed)
        return -64;
    return (int)((char*)vs_scratch.frontOt - (char*)vs_scratch.depthOt);
}
static int slot_offset(int kind, int layer)
{
    int slot = layer != PC_HUD_LAYER_KIND ? layer : kind_slot[kind >= 1 && kind < PC_HUD_KINDS ? kind : 1];
    if (slot == PC_HUD_LAYER_ELEMENT)
        slot = element_slot;
    if (PC_HUD_LAYER_IS_UNK8_AT(slot)) /* (vs_scratch.frontOt + bytes) */
        return unk8_offset() + (slot + 0x7F00);
    /* Resolve before shadow lookup/sort: aliases coalesce and real OT order is preserved. */
    return slot == PC_HUD_LAYER_UNK8 ? unk8_offset() : slot;
}
static u_long* slot_for(int kind, int layer)
{
    int offset = slot_offset(kind, layer), i;
    if (!shadowing)
        return (u_long*)((char*)vs_scratch.depthOt + offset);
    for (i = 0; i < shadow_count; ++i)
        if (shadows[i].offset == offset)
            return &shadows[i].head;
    if (shadow_count == SHADOW_SLOTS)
        i = SHADOW_SLOTS - 1; /* (more slots than any draw uses: the last is shared) */
    else
        ++shadow_count;
    shadows[i].offset = offset;
    shadows[i].head = 0;
    return &shadows[i].head;
}
/* The text boxes' own ordering table (vs_menu_activeTextBoxOrderingTable: 34 entries, 4 a box, spliced into the frame's by vs_menu_updateTextBoxes;
 * drawn from its first entry): a box's frame links into its entries 1 (the shadow) and 2 (the body, the outline,
 * the draw modes). A classic frame drawn in the parity mode goes into a table of its own (box_shadow, never
 * spliced). */
extern u_long* vs_menu_activeTextBoxOrderingTable; /* 5BF94.c */
static u_long box_shadow[34] HUD_HOST, band_icon_shadow HUD_HOST; /* (band_icon_shadow: vs_scratch.frontOt's for the band's icon) */
static int box_shadow_id HUD_HOST = -1;
/* A menu row's emit links at vs_scratch.frontOt - 4, + 0, + 4, + 8 and + 12 (its glyphs, the scroll arrow and the
 * material, the row icon, the window and its sprites, the tile): in the parity mode d.menu_row runs with unk8 pointed
 * at menu_shadow + 2 (never drawn). */
static u_long menu_shadow[8] HUD_HOST;
static int menu_shadowed HUD_HOST;
extern int pc_hw_anchor_muted __attribute__((weak)), pc_hw_anchor_muted_as __attribute__((weak));
static int text_recording HUD_HOST, text_glyph_count HUD_HOST, text_box_id HUD_HOST; /* the text boxes' glyphs (below, char_packets) */
static void* image_records[3] HUD_HOST; /* the images recorded this frame (pc_hud_image, image_packets) */
/* A kind's entries: the frames' 1 and 2, the text's 3 (vs_battle_printVariableWidthFontChar links at the box's
 * entry 3). Then the head of `icon` (vs_scratch.frontOt: the band's header, pc_info_box_emit, links there), when it is of
 * this range. */
static int box_entries(int kind, const u_long* table, int id, const u_long* icon, const void* first, const void* end,
    pc_classic_packet* out, int max)
{
    pc_classic_walker walker = pc_classic_guest();
    int n = 0, e, from = kind == PC_HUD_BOX_TEXT ? 3 : 1, to = kind == PC_HUD_BOX_TEXT ? 3 : 2;
    if (id < 0 || id > 7)
        return 0;
    for (e = from; e <= to; ++e)
        n += pc_classic_walk(&walker, (const unsigned*)&table[id * 4 + e], first, end, out + n, max - n);
    if (icon)
        n += pc_classic_walk(&walker, (const unsigned*)icon, first, end, out + n, max - n);
    return n;
}

static void parity(int kind, int element_anchor)
{
    static pc_classic_packet lua[PC_CLASSIC_CAPTURE] __attribute__((section(".data.rood_host")));
    const pc_hud_classic_cmd* cmds;
    const char* why = "no Lua";
    int count = pc_hud_classic_parity_draw ? pc_hud_classic_parity_draw(&cmds, &why) : -1, anchor, n = 0, i, j;
    void* start = packet_cursor();
    int items = pc_frame_count();
    pc_classic_walker walker = pc_classic_guest();
    if (count < 0) {
        pc_classic_parity_skip(kind, why);
        return;
    }
    anchor = pc_hud_classic_anchor && pc_hud_classic_anchor() >= 0 ? pc_hud_classic_anchor() : element_anchor;
    shadow_count = 0;
    shadow_run_count = 0;
    shadowing = 1;
    box_shadow_id = -1;
    if (&pc_hw_anchor_muted_as)
        pc_hw_anchor_muted_as = -1;
    for (i = 0; i < 34; ++i)
        box_shadow[i] = 0;
    for (i = 0; i < 8; ++i)
        menu_shadow[i] = 0;
    menu_shadowed = 0;
    classic_packets(cmds, count, anchor, kind, 1);
    shadowing = 0;
    lua_anchor = pc_frame_layer_recorded(classic_layer(anchor));
    if (&pc_hw_anchor_muted_as && pc_hw_anchor_muted_as >= 0)
        lua_anchor = pc_hw_anchor_muted_as; /* (a game routine anchored its own range, as it does the game's) */
    walker.anchor = shadow_anchor;
    { /* (the table's drawing order: the higher slot first. The runs placed at a slot are keyed by the slot's address: the slots are
       * not moved, the walk takes them in this order) */
        int order[SHADOW_SLOTS];
        for (i = 0; i < shadow_count; ++i)
            order[i] = i;
        for (i = 1; i < shadow_count; ++i)
            for (j = i; j > 0 && shadows[order[j]].offset > shadows[order[j - 1]].offset; --j) {
                int t = order[j];
                order[j] = order[j - 1], order[j - 1] = t;
            }
        for (i = 0; i < shadow_count; ++i)
            n += pc_classic_walk(&walker, (const unsigned*)&shadows[order[i]].head, start, packet_cursor(), lua + n,
                PC_CLASSIC_CAPTURE - n);
    }
    if (box_shadow_id >= 0) { /* (its own anchor: the walker's, as the game's capture) */
        pc_classic_walker box = pc_classic_guest();
        box.anchor = shadow_anchor;
        for (j = kind == PC_HUD_BOX_TEXT ? 3 : 1; j <= (kind == PC_HUD_BOX_TEXT ? 3 : 2); ++j)
            n += pc_classic_walk(&box, (const unsigned*)&box_shadow[box_shadow_id * 4 + j], start,
                packet_cursor(), lua + n, PC_CLASSIC_CAPTURE - n);
        if (kind == PC_HUD_TEXT_BAND)
            n += pc_classic_walk(&box, (const unsigned*)&band_icon_shadow, start, packet_cursor(), lua + n,
                PC_CLASSIC_CAPTURE - n);
    }
    for (i = 7; menu_shadowed && i >= 0; --i) /* (a menu row's: the higher slot first) */
        n += pc_classic_walk(&walker, (const unsigned*)&menu_shadow[i], start, packet_cursor(), lua + n,
            PC_CLASSIC_CAPTURE - n);
    n += pc_classic_walk_items(&walker, items, pc_frame_count(), lua + n, PC_CLASSIC_CAPTURE - n); /* (items alone) */
    pc_classic_parity_compare(kind, lua, n, pc_vsync_count ? pc_vsync_count() : 0);
    packet_cursor_set(start); /* (given back: nothing links to them) */
    pc_frame_rewind(items);
}

static int shown_first HUD_HOST, shown_end HUD_HOST; /* the items classic_finish's element ended up drawn as (the claim's, or the game's own) */
static pc_hud_classic_cmd* native_cmd HUD_HOST; /* classic_finish's one command made here (the claim's own draw of this element, as the claim would give it), no Lua: no phases */

/* The commands whose items are text the game's printers set and ui_text takes over (reports by the printers: the font's text, drawn from the tick's
 * reports): a phase list leaves them out, and the tick's items of them are drawn in every image (they hold the tick's value: pc_hud_classic_phased's
 * contract). tick_text: the item ranges of the last tick's classic draw's (a draw with shadowed 0). */
static int text_command(int type)
{
    return type == PC_HUD_CMD_VALUE || type == PC_HUD_CMD_DIGIT || type == PC_HUD_CMD_TEXT || type == PC_HUD_CMD_TEXT_RAW
        || type == PC_HUD_CMD_FONT_TEXT || type == PC_HUD_CMD_MENU_INT;
}
#define TICK_TEXT 32
static int tick_text[TICK_TEXT][2] __attribute__((section(".data.rood_host"))), tick_text_count __attribute__((section(".data.rood_host")));
static int phase_list __attribute__((section(".data.rood_host"))); /* a phase list is being made: its text is left to the tick's */
/* The phase lists (pc/docs/plans/2026-12-01-t2-display-rate.md, slice 1): an element whose claim has a time function (the claim's `at`) and that
 * changed since the game frame before is drawn by its own draw function again at each phase of the way between the two game frames (the claim's
 * draw is given the record at that moment), and each list's items are kept with the frame as host scratch (draw_items.h pc_frame_variants_begin):
 * built into a private arena of packets and an ordering table of their own (the shadowing the parity gate uses), taken out of the frame's list,
 * and the list rewound. Nothing is added to the game's frame, its packets, its markers or its memory; the tick's list is as it was. The
 * renderer draws, for each image, the one list its time is nearest. */
extern int pc_present_phases(void) __attribute__((weak));
extern int pc_dialogue_present_on(void) __attribute__((weak));
extern void pc_dialogue_retarget(int, int, int, int) __attribute__((weak));
extern int pc_frame_ui_add_ordered(const pc_ui_record*, int, int) __attribute__((weak));

static u_long modulate(unsigned rgb);
/* The pointing hand (a glide, ease-out) and the command title (a slide, a straight line): one sprite each, published with the tick and evaluated at each image. */
static int publish_menu_hand(const pc_hud_fields* f, const pc_hud_classic_cmd* cmd, int count, int linear)
{
    if (!pc_frame_ui_add_ordered || !&pc_hw_active || !pc_hw_active
        || pc_classic_parity_on() || pc_classic_capturing()
        || (pc_photo_hide_hud && pc_photo_hide_hud()))
        return 0;
    if (count != 1 || cmd->type != PC_HUD_CMD_SPRITE || cmd->align || (!linear && (!cmd->font || cmd->alpha < 0.99f)))
        return 0;
    int anchor = pc_hud_classic_anchor ? pc_hud_classic_anchor() : f->anchor;
    if (cmd->edge == PC_HUD_ANCHOR_LEFT || cmd->edge == PC_HUD_ANCHOR_RIGHT)
        anchor = cmd->edge;
    const pc_ui_record record = {
        .kind = PC_UI_MENU_HAND,
        .hand = {
            .screen = vs_battle_menuState.currentMenu,
            .layer = slot_offset(f->kind, cmd->layer),
            .anchor = anchor < 0 ? f->anchor : anchor,
            .linear = linear,
            .sprite = {
                .x = cmd->x, .y = cmd->y, .w = cmd->w, .h = cmd->h,
                .u = cmd->c, .v = cmd->d, .tex_w = cmd->w, .tex_h = cmd->h,
                .tpage = cmd->a, .clut = cmd->b, .bgr = cmd->font ? cmd->color & 0xffffff : (unsigned)modulate(cmd->color),
                .semi = cmd->alpha < 0.99f,
            },
        },
    };
    return pc_frame_ui_add_ordered(&record, shown_first, shown_end);
}

/* A menu row (the game's own emit of it: a gradient, a shadow, its glyphs) as a record: the cells of the items it made, slid by the presenter between
 * the ticks (the classic claim's rows), and its band's stops on the line between the two frames' (the claim's rows and
 * the game's own, `cmd` NULL). A row that holds its place and its band, or of anything else than flat or vertically shaded rectangles and sprites, keeps the
 * game's drawing. The band's stops are vs_battle_renderMenuItem's: its level (8 for a chosen row, else gradientState, which the emit steps down a level a
 * game frame) and colour index (backgroundWidth, which it steps up to 8), read from the row's record before the emit (f->menu_item). */
static void glyph_strings(pc_ui_cell* cell, int count); /* (below: the font glyphs' strings as their printers set them) */
enum { PC_MENU_ROW_KEYS = 56 }; /* the menu frame's rows (0..39), then the rows MENU9 draws itself (pc_menu_row_band) */
static int publish_menu_row(const pc_hud_fields* f, const pc_hud_classic_cmd* cmd, int first, int end)
{
    if (!pc_frame_ui_add_ordered || !&pc_hw_active || !pc_hw_active
        || pc_classic_parity_on() || pc_classic_capturing()
        || (pc_photo_hide_hud && pc_photo_hide_hud()))
        return 0;
    pc_ui_record record = { .kind = PC_UI_MENU_ROW };
    pc_ui_menu_row* row = &record.row;
    const vs_battle_menuItem_t* item = (const vs_battle_menuItem_t*)f->menu_item;
    const int level = (item->selected | item->invertGradient) && !item->unselectable ? 8 : item->gradientState, colour = item->backgroundWidth;
    int moved = 0, banded = 0, before_level = 0, before_colour = 0;
    row->key = f->menu_id;
    row->scroll = f->menu_scroll, row->first = f->menu_first, row->slots = f->menu_slots;
    row->x = f->x, row->y = f->y, row->scrollable = f->menu_item[5];
    {   /* The row at the game frame before (kept whatever the settings, as host state: the game's memory is the same either way). */
        static struct { unsigned serial; int x, y, scroll, level, colour; } last[PC_MENU_ROW_KEYS] HUD_HOST;
        const unsigned serial = pc_frame_serial();
        if (f->menu_id >= 0 && f->menu_id < PC_MENU_ROW_KEYS) {
            if (last[f->menu_id].serial && last[f->menu_id].serial + 1 == serial) {
                row->has_prev = 1, row->prev_x = last[f->menu_id].x, row->prev_y = last[f->menu_id].y, row->prev_scroll = last[f->menu_id].scroll;
                before_level = last[f->menu_id].level, before_colour = last[f->menu_id].colour;
                moved = row->prev_x != row->x || row->prev_y != row->y || row->prev_scroll != row->scroll;
                banded = before_level != level || before_colour != colour;
            }
            last[f->menu_id].serial = serial, last[f->menu_id].x = row->x, last[f->menu_id].y = row->y, last[f->menu_id].scroll = row->scroll;
            last[f->menu_id].level = level, last[f->menu_id].colour = colour;
        }
    }
    /* Every row is a record, at rest as in motion: its text is the typography's, drawn by the present pass (a row left to the game's own
     * items would be text drawn the PS1 way, quads at the game's rate). A row that moves is slid (the claim's rows: the game's own steps at its rate). */
    const int glide = moved && cmd;
    const int band = banded && (glide || !moved); /* (the game's own row moves at its rate, band and all) */
    if (!glide)
        row->prev_x = row->x, row->prev_y = row->y, row->prev_scroll = row->scroll;
    if (cmd) {
        int anchor = pc_hud_classic_anchor ? pc_hud_classic_anchor() : f->anchor;
        if (cmd->edge == PC_HUD_ANCHOR_LEFT || cmd->edge == PC_HUD_ANCHOR_RIGHT)
            anchor = cmd->edge;
        row->anchor = anchor < 0 ? f->anchor : anchor;
    } else { /* (the game's own items: the edge they are placed by) */
        int at = first;
        while (at < end && (pc_frame_item(at)->kind == PC_ITEM_NONE || pc_frame_item(at)->kind == PC_ITEM_MODE_SET))
            ++at;
        const pc_view_geometry edge = at < end ? pc_frame_item_placement(pc_frame_item(at)).geometry : PC_VIEW_UNPLACED;
        if (edge != PC_VIEW_LEFT && edge != PC_VIEW_RIGHT && edge != PC_VIEW_CENTER && edge != PC_VIEW_UNPLACED) /* (unplaced: the 2D's, about the middle) */
            return 0;
        row->anchor = edge == PC_VIEW_LEFT ? PC_HUD_ANCHOR_LEFT : edge == PC_VIEW_RIGHT ? PC_HUD_ANCHOR_RIGHT : PC_HUD_ANCHOR_CENTRE;
    }
    unsigned mode = 0;
    for (int i = first; i < end; ++i) {
        const pc_item* it = pc_frame_item(i);
        if (it->kind == PC_ITEM_NONE)
            continue;
        if (it->kind == PC_ITEM_MODE_SET) {
            mode = it->mode;
            continue;
        }
        if (row->count >= PC_UI_ROW_CELLS) return 0;
        if (it->has_sub) return 0;
        if (it->flags & PC_ITEM_WINDOW) return 0;
        if (it->flags & PC_ITEM_WIRE) return 0;
        const unsigned page = (it->mode == PC_ITEM_INHERIT ? mode : it->mode) & 0x9ff;
        const unsigned rgb = it->rgb[0][0] | it->rgb[0][1] << 8 | it->rgb[0][2] << 16;
        pc_ui_cell* c = &row->cell[row->count];
        if (it->kind == PC_ITEM_TILE) {
            *c = (pc_ui_cell) { .x = it->x[0], .y = it->y[0], .w = it->w, .h = it->h, .tpage = page, .bgr = rgb,
                .untextured = 1, .right_bgr = rgb, .bottom_bgr = rgb, .semi = (it->flags & PC_ITEM_SEMI) != 0 };
        } else if (it->kind == PC_ITEM_SPRITE) {
            *c = (pc_ui_cell) { .glyph = it->w == 12 && it->h == 12 && (it->clut & 0xffc0) == 0x3780, .x = it->x[0], .y = it->y[0], .w = it->w, .h = it->h, .u = it->u[0], .v = it->v[0],
                .tex_w = it->w, .tex_h = it->h, .tpage = page, .clut = it->clut, .bgr = rgb,
                .raw = (it->flags & PC_ITEM_RAW) ? 1 : 0, .semi = (it->flags & PC_ITEM_SEMI) != 0 };
            if (it->group && it->h == 10) /* (the raw printer's small capitals: a word the typography sets) */
                row->word[row->count] = (unsigned char)(1 + it->group % 250);
        } else if (it->kind == PC_ITEM_POLY && it->verts == 4 && !(it->flags & PC_ITEM_TEXTURED)
            && it->x[0] == it->x[2] && it->x[1] == it->x[3] && it->y[0] == it->y[1] && it->y[2] == it->y[3]) {
            const unsigned right = it->rgb[1][0] | it->rgb[1][1] << 8 | it->rgb[1][2] << 16;
            const unsigned low = it->rgb[2][0] | it->rgb[2][1] << 8 | it->rgb[2][2] << 16;
            const unsigned low_right = it->rgb[3][0] | it->rgb[3][1] << 8 | it->rgb[3][2] << 16;
            const int shaded = (it->flags & PC_ITEM_SHADED) != 0;
            if (shaded && low == rgb && low_right == right && (right != rgb || band)) { /* (left to right: a row's gradient, its band) */
                *c = (pc_ui_cell) { .x = it->x[0], .y = it->y[0], .w = it->x[1] - it->x[0], .h = it->y[2] - it->y[0], .tpage = page,
                    .bgr = rgb, .right_bgr = right, .untextured = 1, .semi = (it->flags & PC_ITEM_SEMI) != 0 };
                if (band && !row->band)
                    row->band = row->count + 1;
            } else if (!shaded || (right == rgb && low_right == low))
                *c = (pc_ui_cell) { .x = it->x[0], .y = it->y[0], .w = it->x[1] - it->x[0], .h = it->y[2] - it->y[0], .tpage = page,
                    .bgr = rgb, .right_bgr = rgb, .bottom_bgr = shaded ? low : rgb, .vertical = 1,
                    .untextured = 1, .semi = (it->flags & PC_ITEM_SEMI) != 0 };
            else return 0;
        } else {
            return 0;
        }
        c->opacity = (it->flags & PC_ITEM_OPACITY) ? it->opacity : 0;
        if (it->flags & PC_ITEM_FADE)
            c->has_fade = 1, c->fade_y[0] = it->fade_y[0], c->fade_y[1] = it->fade_y[1], c->fade_a[0] = it->fade_a[0] / 255.0f, c->fade_a[1] = it->fade_a[1] / 255.0f;
        ++row->count;
    }
    for (int i = 0, line = 0; i < row->count; ++i) { /* (a glyph's advance: to the next one's place on its line; the text runs: a new line or a step back) */
        pc_ui_cell* c = &row->cell[i];
        if (!c->glyph)
            continue;
        const pc_ui_cell* next = NULL;
        for (int j = i + 1; j < row->count && !next; ++j)
            next = row->cell[j].glyph ? &row->cell[j] : NULL;
        const int step = next && next->y == c->y ? (int)(next->x - c->x) : 0;
        const int id = (int)(c->v / 12) * 21 + (int)(c->u / 12); /* (the font's cell: the game's glyph + its bank's 189) */
        c->advance = id < 3 * 189 ? vs_battle_characterWidths[id] : 8; /* (its width: the gap to the next glyph, a space, is the layout's) */
        if (next && (next->y != c->y || step <= 0))
            ++line;
        c->line = line;
    }
    glyph_strings(row->cell, row->count);
    if (row->band) { /* (the stops the emit made at the frame before: its colours of the level and index then) */
        row->band_before[0] = (unsigned)vs_battle_uiGradientStop(8 - before_level, before_colour, 128) & 0xFFFFFF;
        row->band_before[1] = (unsigned)vs_battle_uiGradientStop(before_level, before_colour, 128) & 0xFFFFFF;
    }
    return row->count && pc_frame_ui_add_ordered(&record, first, end);
}

/* A row the game draws outside the menu frame's row site (MENU9's lists set item 0 again for each row): items `first` .. `end` of its emit and its record before
 * it (`item`), keyed 40.. by its place in the list; its band is published as the frame's rows' are, its place stays the game's. */
void pc_menu_row_band(int key, const void* item, int first, int end)
{
    static pc_hud_fields f HUD_HOST;
    const vs_battle_menuItem_t* row = item;
    if (key < 40 || key >= PC_MENU_ROW_KEYS)
        return;
    f = (pc_hud_fields) { 0 };
    f.menu_id = key, f.anchor = PC_HUD_ANCHOR_GAME;
    memcpy(f.menu_item, item, sizeof f.menu_item);
    f.x = row->x, f.y = row->y;
    publish_menu_row(&f, NULL, first, end);
}

/* ---- T2: battle HUD elements and targeting markers as records (ui_damage.h pc_ui_hud, pc_ui_leader) ----
 * The tick's draw (the classic claim's items, or the game's) stays what is drawn at a game frame; the record carries those cells and the
 * state that moves between two game frames, and the present pass draws the element at each image from them (gpu_hw.c draw_hud_cells). */
extern float pc_ui_glide_max; /* (project_settings.cpp ui_glide_max: the farthest a published place moves in a game frame and is followed) */
_Static_assert(PC_HUD_STATUS == 1 && PC_HUD_CHAIN == 2 && PC_HUD_BUFF == 3 && PC_HUD_BATTLE_MODE == 11 && PC_HUD_DAMAGE == 4 && PC_HUD_GAUGES == 8 && PC_HUD_FIGURE == 9 && PC_HUD_ACTOR_WORD == 13 && PC_HUD_STATUS_ICONS == 10 && PC_HUD_ABILITY_ICONS == 12 && PC_HUD_EMOTE == 15 && PC_HUD_TARGET_ROW == 20
        && PC_HUD_TARGET_LINE == PC_UI_LEADER_KIND && PC_HUD_TARGET_MARKER == 22 && PC_HUD_ITEMS_CATEGORY == 29
        && PC_HUD_ITEMS_STATUS_BUTTON == 30 && PC_HUD_EQUIP_STATS == 31 && PC_HUD_DP_PP_BARS == 32 && PC_HUD_STAT_PAGE == 34,
    "ui_damage.h pc_ui_record_hud and pc_ui_record_placed name hud.h's kinds by number");
static struct { int count, x, y, row_x, row_y, left, sweep[2]; } leader_drawn HUD_HOST; /* (the claim's sweeps of the element being drawn: pc_hud_target_line) */
static int hud_publishing(void)
{
    return pc_frame_ui_add_ordered && &pc_hw_active && pc_hw_active && !pc_classic_parity_on() && !pc_classic_capturing()
        && !(pc_photo_hide_hud && pc_photo_hide_hud());
}

/* The edge items first .. end are placed by (the 2D's, about the middle, when unplaced); 0 for another placement. */
static int hud_anchor(int first, int end, pc_ui_hud* h)
{
    int at = first;
    while (at < end && (pc_frame_item(at)->kind == PC_ITEM_NONE || pc_frame_item(at)->kind == PC_ITEM_MODE_SET))
        ++at;
    const pc_view_placement placed = at < end ? pc_frame_item_placement(pc_frame_item(at)) : (pc_view_placement){ .geometry = PC_VIEW_UNPLACED };
    const pc_view_geometry edge = placed.geometry;
    h->exact = placed.exact;
    if (edge != PC_VIEW_LEFT && edge != PC_VIEW_RIGHT && edge != PC_VIEW_CENTER && edge != PC_VIEW_UNPLACED)
        return 0;
    h->anchor = edge == PC_VIEW_LEFT ? PC_HUD_ANCHOR_LEFT : edge == PC_VIEW_RIGHT ? PC_HUD_ANCHOR_RIGHT : PC_HUD_ANCHOR_CENTRE;
    return 1;
}

/* A font glyph's string as its printer set it (ui_text.c pc_ui_text_piece_call: the printer's calls, keyed by the glyph's place and texels as
 * its packet's command word holds them): the string it belongs to and how the printer aligned it, as the game's own quad would be laid out
 * (a label and its value on one line are two strings; a value set to its right edge keeps it). Its `line` is that string's (past
 * PC_UI_CELL_STRING), its `align` and `advance` the printer's; a glyph no call is kept for keeps its run by place. */
extern int pc_ui_text_glyph_call(int x, int y, int u, int v, unsigned* string, float* advance, int* align) __attribute__((weak)); /* ui_text.c */
enum { PC_UI_CELL_STRING = 1 << 30 }; /* (a bit above any line number) */
static void glyph_call(pc_ui_cell* c)
{
    unsigned string = 0;
    float advance = 0;
    int align = 0;
    if (!pc_ui_text_glyph_call || !pc_ui_text_glyph_call((int)c->x, (int)c->y, c->u, c->v, &string, &advance, &align) || !string)
        return;
    c->line = PC_UI_CELL_STRING | (int)(string & 0x3fffffffu), c->align = align;
    if (advance > 0)
        c->advance = (int)(advance + 0.5f); /* (the printer's: its bank's width, which the cell's place alone does not name) */
}

/* The printers' strings of cells[0 .. count) (font glyphs whose runs by place are numbered in `line`): each glyph's (glyph_call), and a glyph
 * no call is kept for takes the string of the nearest glyph of its run by place that has one (one string is not cut in two). */
static void glyph_strings(pc_ui_cell* cell, int count)
{
    int run[PC_UI_ROW_CELLS > PC_UI_HUD_CELLS ? PC_UI_ROW_CELLS : PC_UI_HUD_CELLS];
    for (int i = 0; i < count; ++i)
        if (cell[i].glyph)
            run[i] = cell[i].line, glyph_call(&cell[i]);
    for (int i = 0; i < count; ++i) {
        if (!cell[i].glyph || cell[i].line >= PC_UI_CELL_STRING)
            continue;
        int best = -1;
        for (int d = 1; d < count && best < 0; ++d)
            for (int k = i - d; k <= i + d && best < 0; k += 2 * d)
                if (k >= 0 && k < count && cell[k].glyph && run[k] == run[i] && cell[k].line >= PC_UI_CELL_STRING)
                    best = k;
        if (best >= 0)
            cell[i].line = cell[best].line, cell[i].align = cell[best].align;
    }
}

/* The items first .. end as cells: sprites, tiles, flat or shaded rectangles, textured rectangles (a quad whose corners and texels make
 * one) and level or upright lines (a row or column of pixels, shaded end to end: a button's window, a stat page's gauge); 0 for anything else
 * (the element keeps the game's drawing).
 * A sprite of the raw printer's small capitals (a run of the printer, 10 high) is marked as a glyph of its word (h->word). `stop`: the items from the first sprite of that CLUT on (the raw
 * printer's text, which the typography sets from the game's packets) are left out of the cells and of the range (*end is cut there). */
/* Each font glyph's advance and its run (a string: the glyphs left to right on one line), as a menu row's (publish_menu_row). */
static void hud_glyph_runs(pc_ui_hud* h)
{
    for (int i = 0, line = 0; i < h->count; ++i) {
        pc_ui_cell* c = &h->cell[i];
        if (!c->glyph)
            continue;
        const pc_ui_cell* next = NULL;
        for (int j = i + 1; j < h->count && !next; ++j)
            next = h->cell[j].glyph ? &h->cell[j] : NULL;
        const int id = (int)(c->v / 12) * 21 + (int)(c->u / 12);
        c->advance = id < 3 * 189 ? vs_battle_characterWidths[id] : 8;
        if (next && (next->y != c->y || next->x - c->x <= 0))
            ++line;
        c->line = line;
    }
    glyph_strings(h->cell, h->count);
}
static unsigned hud_cells_mode; /* (the draw mode in effect at `first`: publish_window's records after its first) */
static int hud_cells(int first, int* end, unsigned stop, pc_ui_hud* h)
{
    unsigned mode = hud_cells_mode;
    h->count = 0;
    for (int i = first; i < *end; ++i) {
        const pc_item* it = pc_frame_item(i);
        if (it->kind == PC_ITEM_NONE)
            continue;
        if (it->kind == PC_ITEM_MODE_SET) {
            mode = it->mode;
            continue;
        }
        if (stop && it->kind == PC_ITEM_SPRITE && it->clut == stop) {
            *end = i;
            break;
        }
        if (h->count >= PC_UI_HUD_CELLS || it->has_sub || (it->flags & (PC_ITEM_WINDOW | PC_ITEM_WIRE | PC_ITEM_FADE)))
            return 0;
        const unsigned page = (it->mode == PC_ITEM_INHERIT ? mode : it->mode) & 0x9ff;
        const unsigned rgb = it->rgb[0][0] | it->rgb[0][1] << 8 | it->rgb[0][2] << 16;
        const int semi = (it->flags & PC_ITEM_SEMI) != 0, raw = (it->flags & PC_ITEM_RAW) != 0;
        pc_ui_cell* c = &h->cell[h->count];
        h->word[h->count] = 0;
        if (it->kind == PC_ITEM_TILE) {
            *c = (pc_ui_cell) { .x = it->x[0], .y = it->y[0], .w = it->w, .h = it->h, .tpage = page, .bgr = rgb, .untextured = 1,
                .right_bgr = rgb, .bottom_bgr = rgb, .semi = semi };
        } else if (it->kind == PC_ITEM_SPRITE) {
            *c = (pc_ui_cell) { .x = it->x[0], .y = it->y[0], .w = it->w, .h = it->h, .u = it->u[0], .v = it->v[0], .tex_w = it->w,
                .tex_h = it->h, .tpage = page, .clut = it->clut, .bgr = rgb, .raw = raw, .semi = semi };
            if (it->group && it->h == 10)
                h->word[h->count] = (unsigned char)(1 + it->group % 250);
            c->glyph = it->w == 12 && it->h == 12 && (it->clut & 0xffc0) == 0x3780; /* (the font's: the typography sets it, draw_hud_cells) */
        } else if (it->kind == PC_ITEM_LINE && (it->y[0] == it->y[1] || it->x[0] == it->x[1])) { /* (its pixels from end to end, both drawn) */
            const unsigned far = (it->flags & PC_ITEM_SHADED) ? (unsigned)(it->rgb[1][0] | it->rgb[1][1] << 8 | it->rgb[1][2] << 16) : rgb;
            if (it->y[0] == it->y[1]) {
                const int left = it->x[0] < it->x[1], x0 = left ? it->x[0] : it->x[1], x1 = left ? it->x[1] : it->x[0];
                *c = (pc_ui_cell) { .x = x0, .y = it->y[0], .w = x1 - x0 + 1, .h = 1, .tpage = page, .bgr = left ? rgb : far,
                    .right_bgr = left ? far : rgb, .untextured = 1, .semi = semi, .stroke = 1 };
            } else {
                const int down = it->y[0] < it->y[1], y0 = down ? it->y[0] : it->y[1], y1 = down ? it->y[1] : it->y[0];
                *c = (pc_ui_cell) { .x = it->x[0], .y = y0, .w = 1, .h = y1 - y0 + 1, .tpage = page, .bgr = down ? rgb : far,
                    .right_bgr = down ? rgb : far, .bottom_bgr = down ? far : rgb, .vertical = 1, .untextured = 1, .semi = semi, .stroke = 1 };
            }
        } else if (it->kind == PC_ITEM_POLY && it->verts == 4) {
            const int textured = (it->flags & PC_ITEM_TEXTURED) != 0, shaded = (it->flags & PC_ITEM_SHADED) != 0;
            unsigned corner_bgr[4];
            for (int k = 0; k < 4; ++k)
                corner_bgr[k] = shaded ? (unsigned)(it->rgb[k][0] | it->rgb[k][1] << 8 | it->rgb[k][2] << 16) : rgb;
            const unsigned right = corner_bgr[1], low = corner_bgr[2], low_right = corner_bgr[3];
            const int upright = it->x[0] == it->x[2] && it->x[1] == it->x[3] && it->y[0] == it->y[1] && it->y[2] == it->y[3];
            int x = it->x[0], y = it->y[0], w = it->x[1] - it->x[0], hh = it->y[2] - it->y[0];
            if (upright && textured && !shaded && it->u[0] == it->u[2] && it->u[1] == it->u[3] && it->v[0] == it->v[1] && it->v[2] == it->v[3]) {
                int u = it->u[0], v = it->v[0], tw = it->u[1] - it->u[0], th = it->v[2] - it->v[0];
                if (w < 0)
                    x += w, w = -w, u += tw, tw = -tw;
                if (hh < 0)
                    y += hh, hh = -hh, v += th, th = -th;
                *c = (pc_ui_cell) { .x = x, .y = y, .w = w, .h = hh, .u = u, .v = v, .tex_w = tw, .tex_h = th, .tpage = page,
                    .clut = it->clut, .bgr = rgb, .raw = raw, .semi = semi };
            } else if (upright && !textured && w > 0 && hh > 0 && shaded && low == rgb && low_right == right) /* (left to right: a plate's gradient) */
                *c = (pc_ui_cell) { .x = x, .y = y, .w = w, .h = hh, .tpage = page, .bgr = rgb, .right_bgr = right, .untextured = 1, .semi = semi };
            else if (upright && !textured && w > 0 && hh > 0 && (!shaded || (right == rgb && low_right == low)))
                *c = (pc_ui_cell) { .x = x, .y = y, .w = w, .h = hh, .tpage = page, .bgr = rgb, .right_bgr = rgb,
                    .bottom_bgr = shaded ? low : rgb, .vertical = 1, .untextured = 1, .semi = semi };
            else { /* (any other four corners: the quad as drawn) */
                int x0 = it->x[0], y0 = it->y[0], x1 = x0, y1 = y0;
                for (int k = 1; k < 4; ++k) {
                    x0 = it->x[k] < x0 ? it->x[k] : x0, x1 = it->x[k] > x1 ? it->x[k] : x1;
                    y0 = it->y[k] < y0 ? it->y[k] : y0, y1 = it->y[k] > y1 ? it->y[k] : y1;
                }
                *c = (pc_ui_cell) { .x = x0, .y = y0, .w = x1 - x0, .h = y1 - y0, .tpage = page, .clut = textured ? it->clut : 0, .bgr = rgb,
                    .raw = textured && raw, .semi = semi, .untextured = !textured, .quad = 1 };
                for (int k = 0; k < 4; ++k) {
                    c->corner[k][0] = it->x[k], c->corner[k][1] = it->y[k], c->corner_bgr[k] = corner_bgr[k];
                    c->texel[k][0] = textured ? it->u[k] : 0, c->texel[k][1] = textured ? it->v[k] : 0;
                }
            }
        } else
            return 0;
        c->opacity = (it->flags & PC_ITEM_OPACITY) ? it->opacity : 0;
        h->item[h->count++] = (unsigned char)(i - first);
        if (it->mode != PC_ITEM_INHERIT) /* (the draw mode it leaves set for the items after it) */
            mode = it->mode;
        if (it->flags & PC_ITEM_AFTER)
            mode = it->after;
    }
    hud_glyph_runs(h);
    return h->count && hud_anchor(first, *end, h);
}

/* The cells of an element at the game frame before (host state: the game's memory is the same either way), for its colours then. */
enum { HUD_KEEP = 48 };
static struct {
    unsigned serial;
    int kind;
    const void* key;
    int count;
    pc_ui_cell cell[PC_UI_HUD_CELLS];
} hud_keep[HUD_KEEP] HUD_HOST;

static int hud_keep_slot(int kind, const void* key, unsigned serial)
{
    int free = -1;
    for (int i = 0; i < HUD_KEEP; ++i) {
        if (hud_keep[i].serial && hud_keep[i].kind == kind && hud_keep[i].key == key)
            return i;
        if (free < 0 && (!hud_keep[i].serial || hud_keep[i].serial + 1 < serial))
            free = i;
    }
    return free;
}

/* Whether h's cells are the ones kept for (kind, key) at the game frame before with other colours: their colours then set as h's `before`.
 * h's cells are kept for the next game frame either way. */
static int hud_ramp(int kind, const void* key, pc_ui_hud* h)
{
    const unsigned serial = pc_frame_serial();
    const int slot = hud_keep_slot(kind, key, serial);
    int same = 0, changed = 0;
    if (slot >= 0 && hud_keep[slot].serial + 1 == serial && hud_keep[slot].count == h->count) {
        same = 1;
        for (int i = 0; i < h->count && same; ++i) {
            const pc_ui_cell *a = &hud_keep[slot].cell[i], *b = &h->cell[i];
            unsigned now[4];
            same = a->untextured == b->untextured && a->quad == b->quad && a->u == b->u && a->v == b->v && a->tex_w == b->tex_w
                && a->tex_h == b->tex_h && a->w == b->w && a->h == b->h;
            pc_ui_cell_colours(a, h->before[i]);
            pc_ui_cell_colours(b, now);
            changed |= memcmp(h->before[i], now, sizeof now) != 0;
        }
    }
    if (slot >= 0) {
        hud_keep[slot].serial = serial, hud_keep[slot].kind = kind, hud_keep[slot].key = key, hud_keep[slot].count = h->count;
        memcpy(hud_keep[slot].cell, h->cell, (size_t)h->count * sizeof h->cell[0]);
    }
    return same && changed;
}

/* The record of `ui` (its cells and lifts set by the caller) published over items first .. end, when anything of it moves between the
 * game frames: a lift (within ui_glide_max: a longer move is a jump) or, with `ramp`, a colour the cells had at the frame before. The
 * game's drawing stays the element's otherwise. */
static int hud_publish(pc_ui_record* ui, const void* key, int first, int end, int ramp)
{
    pc_ui_hud* h = &ui->hud;
    int moving = 0;
    const float max = pc_ui_glide_max;
    for (int i = 0; i < h->count; ++i) {
        const float dx = h->lift[i][0], dy = h->lift[i][1];
        if (dx * dx + dy * dy > max * max)
            h->lift[i][0] = h->lift[i][1] = 0;
        else
            moving |= dx != 0 || dy != 0;
    }
    h->ramp = hud_ramp(ui->kind, key, h) && ramp; /* (kept either way) */
    if (!moving && !h->ramp)
        return 0;
    return pc_frame_ui_add_ordered(ui, first, end);
}

/* An element's state at the game frame before: `now` (n ints) kept by (kind, key), `before` the frame before's when it was drawn then. */
enum { HUD_STATE = 48, HUD_STATE_INTS = 4 };
static int hud_state(int kind, const void* key, const int* now, int n, int* before)
{
    static struct { unsigned serial; int kind; const void* key; int v[HUD_STATE_INTS]; } keep[HUD_STATE] HUD_HOST;
    const unsigned serial = pc_frame_serial();
    int at = -1, free = -1, had = 0;
    for (int i = 0; i < HUD_STATE && at < 0; ++i) {
        if (keep[i].serial && keep[i].kind == kind && keep[i].key == key)
            at = i;
        else if (free < 0 && (!keep[i].serial || keep[i].serial + 1 < serial))
            free = i;
    }
    if (at >= 0 && keep[at].serial + 1 == serial) {
        memcpy(before, keep[at].v, (size_t)n * sizeof *before);
        had = 1;
    }
    if (at < 0)
        at = free;
    if (at >= 0 && keep[at].serial != serial) {
        keep[at].serial = serial, keep[at].kind = kind, keep[at].key = key;
        memcpy(keep[at].v, now, (size_t)n * sizeof *now);
    }
    return had;
}

/* The menu's background (58EC.c vs_mainMenu_renderScreen) as a published level (ui_damage.h pc_ui_menu_background): the fade's step this game
 * frame and the frame before, the picture's brightness, plain or the game's own fade, and the cells items first .. end drew (the claim's or
 * the game's), by role: a tile is the plain fade's black, a 15-bit sprite a piece of the frame behind (the game's own fade), any other sprite a
 * piece of the picture. A role this frame does not draw keeps the cells it last drew (the plain fade's picture comes in at its middle, and
 * the frame the fade ends draws nothing). Published every frame the game draws it: the present pass draws the background at each image's
 * step and brightness, at its place among the draws (the range's items). */
extern float pc_menu_fade_dip; /* project_settings.cpp menu_fade_dip */
void pc_ui_menu_background_publish(int first, int end, int step, int before, int brightness, int plain)
{
    static pc_ui_cell kept[PC_UI_BACKGROUND_ROLES][PC_UI_BACKGROUND_CELLS] HUD_HOST;
    static int kept_count[PC_UI_BACKGROUND_ROLES] HUD_HOST;
    static char key HUD_HOST;
    static pc_ui_record ui HUD_HOST;
    static pc_ui_hud cells HUD_HOST;
    pc_ui_cell drawn[PC_UI_BACKGROUND_ROLES][PC_UI_BACKGROUND_CELLS];
    int count[PC_UI_BACKGROUND_ROLES] = { 0 }, now[2] = { brightness, plain }, then[2] = { brightness, plain }, places = 0;
    int stop = end;
    hud_cells(first, &stop, 0, &cells); /* (the cells as drawn: their placement is the picture's own, not a HUD edge) */
    unsigned mode = 0;
    for (int i = first, k = 0; i < end; ++i) {
        const pc_item* it = pc_frame_item(i);
        if (!it || it->kind == PC_ITEM_NONE)
            continue;
        if (it->kind == PC_ITEM_MODE_SET) {
            mode = it->mode;
            continue;
        }
        ++places;
        const unsigned page = (it->mode == PC_ITEM_INHERIT ? mode : it->mode) & 0x9ff;
        if (it->mode != PC_ITEM_INHERIT)
            mode = it->mode;
        if (it->flags & PC_ITEM_AFTER)
            mode = it->after;
        while (k < cells.count && first + cells.item[k] < i)
            ++k;
        if (k == cells.count || first + cells.item[k] != i)
            continue;
        int role;
        if (it->kind == PC_ITEM_TILE && it->w > 0 && it->h > 0)
            role = PC_UI_BACKGROUND_TILE;
        else if (it->kind == PC_ITEM_SPRITE)
            role = ((page >> 7) & 3) >= 2 ? PC_UI_BACKGROUND_BEHIND : PC_UI_BACKGROUND_PICTURE; /* (15-bit: the frame behind) */
        else
            continue;
        if (count[role] == PC_UI_BACKGROUND_CELLS)
            continue;
        drawn[role][count[role]] = cells.cell[k];
        drawn[role][count[role]++].opacity = 0; /* (the record's level is the step's: drawn at each image's) */
    }
    for (int r = 0; r < PC_UI_BACKGROUND_ROLES; ++r)
        if (count[r]) {
            memcpy(kept[r], drawn[r], sizeof kept[r]);
            kept_count[r] = count[r];
        }
    /* (the brightness and the way the fade is drawn at the frame before; the frame the fade starts has none: as now. A change of the way
     * between two frames is not one fade: nothing in between) */
    const int had = hud_state(PC_UI_MENU_BACKGROUND, &key, now, 2, then);
    if (!hud_publishing() || !places || (had && then[1] != plain))
        return;
    memset(&ui, 0, sizeof ui);
    ui.kind = PC_UI_MENU_BACKGROUND;
    pc_ui_menu_background* b = &ui.background;
    b->step = step, b->before = before, b->brightness = brightness, b->brightness_before = then[0], b->plain = plain;
    b->cut = pc_menu_fade_dip < 0.05f ? 0.05f : pc_menu_fade_dip > 0.95f ? 0.95f : pc_menu_fade_dip;
    memcpy(b->count, kept_count, sizeof b->count);
    memcpy(b->cell, kept, sizeof b->cell);
    pc_frame_ui_add_ordered(&ui, first, end);
}

/* Lines whose ends follow a moving point (ui_damage.h pc_ui_follow_lines): the line items first .. end drew (the Status screen's limb leaders,
 * `key` the limb) with their ends the game frame before, published for the present pass to draw at each image's moment. A line whose end moved
 * farther than ui_glide_max between the frames (or that is new) is drawn where it is. */
void pc_ui_follow_lines_publish(int first, int end, int key)
{
    static char keys[16][PC_UI_FOLLOW_MAX] HUD_HOST;
    static pc_ui_record ui HUD_HOST;
    if (!hud_publishing() || key < 0 || key >= 16 || first >= end)
        return;
    memset(&ui, 0, sizeof ui);
    ui.kind = PC_UI_FOLLOW_LINES;
    pc_ui_follow_lines* f = &ui.follow;
    unsigned mode = 0;
    f->has_before = 1;
    for (int i = first; i < end; ++i) {
        const pc_item* it = pc_frame_item(i);
        if (!it || it->kind == PC_ITEM_NONE)
            continue;
        if (it->kind == PC_ITEM_MODE_SET) {
            mode = it->mode;
            continue;
        }
        if (it->kind != PC_ITEM_LINE || f->count == PC_UI_FOLLOW_MAX)
            return; /* (something else, or more: the game's drawing) */
        const unsigned blend = ((it->mode == PC_ITEM_INHERIT ? mode : it->mode) >> 5) & 3;
        if (it->mode != PC_ITEM_INHERIT)
            mode = it->mode;
        int now[4] = { it->x[0], it->y[0], it->x[1], it->y[1] }, before[4];
        typeof(f->line[0])* l = &f->line[f->count];
        const int had = hud_state(PC_UI_FOLLOW_LINES, &keys[key][f->count], now, 4, before);
        for (int e = 0; e < 2; ++e) {
            l->x[e] = (short)now[e * 2], l->y[e] = (short)now[e * 2 + 1];
            l->x_before[e] = (short)(had ? before[e * 2] : now[e * 2]), l->y_before[e] = (short)(had ? before[e * 2 + 1] : now[e * 2 + 1]);
            const float dx = (float)(l->x[e] - l->x_before[e]), dy = (float)(l->y[e] - l->y_before[e]);
            if (!had || dx * dx + dy * dy > pc_ui_glide_max * pc_ui_glide_max)
                f->has_before = 0;
        }
        memcpy(l->rgb, it->rgb[0], sizeof l->rgb);
        l->semi = (it->flags & PC_ITEM_SEMI) != 0;
        l->blend = (unsigned char)blend;
        ++f->count;
    }
    if (f->count)
        pc_frame_ui_add_ordered(&ui, first, end);
}

/* The battle's words drawn as text at the display's rate (the timing words and the chain count: the raw printer's small capitals, set as
 * a word in the status style; the equipment stat change and the battle-mode word: pictures of words set as a line of the labels style,
 * pc_ui_hud line): the record of the element's cells over items first .. end, always (they are never the game's quads), lifted by
 * (dx, dy) between the frames (a slide within ui_glide_max; a longer move is a jump), with `ramp` its colours from the frame before's
 * (the battle-mode word's pulse). `text`: the words of the element's pictures (NULL: none); `kind` says which pieces they are. A status
 * word's `rest_dx` (its place at rest less its place now: laid out at rest) and `typeset` (a classic draw's, NULL: the defaults). */
#define BATTLE_MODE_WORDS "BATTLE MODE" /* (vs_battle_drawBattleHud's picture: page 448, 0, 64, 0, 73 x 10) */
#define STAT_CHANGE_CLUT 14325u /* (vs_battle_drawEquipmentStatChange's words and sign: setClut(848, 223)) */
static int publish_hud_text(int kind, const void* key, int first, int end, float dx, float dy, int ramp, const char* text, int rest_dx,
    const pc_text_typeset* typeset)
{
    static pc_ui_record ui HUD_HOST;
    if (!hud_publishing() || first >= end)
        return 0;
    memset(&ui, 0, sizeof ui);
    ui.kind = kind;
    pc_ui_hud* h = &ui.hud;
    if (!hud_cells(first, &end, 0, h))
        return 0;
    if (dx * dx + dy * dy > pc_ui_glide_max * pc_ui_glide_max)
        dx = dy = 0;
    for (int i = 0; i < h->count; ++i)
        h->lift[i][0] = dx, h->lift[i][1] = dy;
    h->ramp = hud_ramp(kind, key, h) && ramp;
    h->style = kind == PC_HUD_STATUS || kind == PC_HUD_CHAIN ? PC_UI_HUD_STATUS_STYLE : 0;
    h->rest_dx = rest_dx;
    if (typeset)
        h->typeset = *typeset;
    pc_ui_word_line* line = &h->line;
    const pc_ui_cell* c = h->cell;
    if (text && *text && strlen(text) < sizeof line->text) {
        /* The stat change: its slot's and stat's words (one row of pictures, measured), its sign and digits set with them, centred on
         * all four. The battle-mode word: its one picture. */
        const int stat_change = kind == PC_HUD_BUFF && h->count >= 4 && c[0].clut == STAT_CHANGE_CLUT && c[1].clut == STAT_CHANGE_CLUT
            && !c[0].untextured && !c[1].untextured && c[0].h == c[1].h && c[0].y == c[1].y && c[1].x > c[0].x;
        const int mode_word = kind == PC_HUD_BATTLE_MODE && h->count == 1 && !c[0].untextured && !c[0].quad;
        if (stat_change || mode_word) {
            strcpy(line->text, text);
            line->count = stat_change ? 2 : 1;
            line->cells = h->count;
            line->h = (int)c[0].h;
            float right = c[0].x + c[0].w;
            for (int i = 0; i < line->count; ++i) {
                line->piece[i][0] = (int)(c[i].x - c[0].x), line->piece[i][1] = c[i].u, line->piece[i][2] = c[i].v;
                line->piece[i][3] = c[i].tex_w;
            }
            for (int i = 0; i < h->count; ++i)
                right = c[i].x + c[i].w > right ? c[i].x + c[i].w : right;
            if (stat_change)
                line->span[0] = 0, line->span[1] = right - c[0].x;
        }
    }
    return pc_frame_ui_add_ordered(&ui, first, end);
}

/* A timing word's, chain count's or stat change's place this game frame from the game's (vs_battle_drawAbilityTimingResult: slid left by
 * 64, 16, 4, 1 over its first four frames and its last four, 42..45; vs_battle_drawChainCount: the first chain's first four, every
 * count's last four, 87..90; vs_battle_drawEquipmentStatChange: raised by the stat changes after it, scaleY), published as text. */
static pc_text_typeset status_typeset HUD_HOST; /* (the typeset of the classic draw's status word just emitted: emit_command_packets) */
static int status_typeset_set HUD_HOST;
static void publish_battle_word(int kind, const D_800F1BAC_t* p, const char* text)
{
    static const int slide[4] = { 64, 16, 4, 1 };
    const int frame = p->frame;
    int now[2] = { 0, 0 }, before[2];
    if (kind == PC_HUD_STATUS)
        now[0] = frame >= 0 && frame < 4 ? -slide[frame] : frame >= 42 && frame <= 45 ? -slide[45 - frame] : 0;
    else if (kind == PC_HUD_CHAIN)
        now[0] = frame >= 0 && frame < 4 && p->value == 1 ? -slide[frame] : frame >= 87 && frame <= 90 ? -slide[90 - frame] : 0;
    else
        now[1] = -p->scaleY;
    const int had = hud_state(kind, p, now, 2, before);
    publish_hud_text(kind, p, shown_first, shown_end, had ? (float)(before[0] - now[0]) : 0, had ? (float)(before[1] - now[1]) : 0, 0,
        kind == PC_HUD_BUFF ? text : NULL, -now[0], status_typeset_set ? &status_typeset : NULL);
}

/* A window of the classic menus (a panel the game slides as one: the status view's stat page, its equipment's stats, the DP and PP gauges) over
 * items first .. end, lifted by (dx, dy) between the frames: in records of at most PC_UI_HUD_CELLS cells, each cut where a run of the printer
 * ends (a word is one record's) and where the items' screen edge changes (a record holds one), keyed by the window and the record's place in
 * it. `mirrored`: the items that hold the left edge slide the other way (Rename's commands go out left as its grid goes out right). */
static void publish_window_sides(int kind, const void* key, int first, int end, float dx, float dy, int mirrored)
{
    static pc_ui_record ui HUD_HOST;
    unsigned mode = 0;
    if (!hud_publishing() || first >= end)
        return;
    for (int part = 0, from = first; from < end; ++part) {
        int to = from, cells = 0, cut = from, edge = -1;
        unsigned group = 0;
        for (; to < end; ++to) {
            const pc_item* it = pc_frame_item(to);
            if (it->kind == PC_ITEM_NONE || it->kind == PC_ITEM_MODE_SET)
                continue;
            const int at = (int)pc_frame_item_placement(it).geometry;
            if (edge >= 0 && at != edge)
                break; /* (the next record holds the other edge) */
            edge = at;
            if (!it->group || it->group != group)
                cut = to; /* (a place a record may end: not inside a run) */
            group = it->group;
            if (++cells > PC_UI_HUD_CELLS)
                break;
        }
        if (to < end && cells > PC_UI_HUD_CELLS)
            to = cut > from ? cut : to;
        memset(&ui, 0, sizeof ui);
        ui.kind = kind;
        int stop = to;
        hud_cells_mode = mode;
        const int made = hud_cells(from, &stop, 0, &ui.hud);
        hud_cells_mode = 0;
        for (int i = from; i < to; ++i) { /* (the mode the next record starts in) */
            const pc_item* it = pc_frame_item(i);
            if (it->kind == PC_ITEM_MODE_SET || (it->kind != PC_ITEM_NONE && it->mode != PC_ITEM_INHERIT))
                mode = it->mode;
            if (it->kind != PC_ITEM_NONE && it->kind != PC_ITEM_MODE_SET && (it->flags & PC_ITEM_AFTER))
                mode = it->after;
        }
        if (made) {
            const float side = mirrored && ui.hud.anchor == PC_HUD_ANCHOR_LEFT ? -1.0f : 1.0f;
            for (int i = 0; i < ui.hud.count; ++i)
                ui.hud.lift[i][0] = dx * side, ui.hud.lift[i][1] = dy;
            ui.hud.window = (int)((unsigned long long)key >> 2 & 0x3fffffff) | 1, ui.hud.part = part;
            hud_publish(&ui, (const char*)key + part, from, stop, 0);
        }
        from = to;
    }
}

static void publish_window(int kind, const void* key, int first, int end, float dx, float dy)
{
    publish_window_sides(kind, key, first, end, dx, dy, 0);
}

static void publish_slide(int kind, const void* key, int first, int end, int x, int y, const int* from);
void pc_ui_window_at(const void* key, int first, int end, int x, int y)
{
    publish_slide(PC_UI_WINDOW, key, first, end, x, y, NULL);
}

void pc_ui_window_moved(const void* key, int first, int end, int dx, int dy)
{
    if (dx || dy)
        publish_window(PC_UI_WINDOW, key, first, end, (float)-dx, (float)-dy);
}

/* A window drawn at once (DrawPrim's screens, which have no ordering table: the file menu's panels, MENU7's and the title's copy): between
 * pc_ui_window_now_begin and _end, each draw at once (draw_items.c pc_frame_immediate, pc_frame_immediate_run) is taken as cells of the window,
 * in the order the draws came, and kept for the game frame after (now_keep: each draw's cells, their size, texels and colours). While the
 * window moves (lifted from where the game had it the game frame before) every draw whose items are cells is left out of the hardware picture
 * (drawn into the game's own, as ever) and published at once at its place among the draws, in records of at most PC_UI_HUD_CELLS cells (a new
 * one where the edge the draws hold changes). At rest only a draw whose cells are the frame before's with other colours is (a panel's colour
 * ramp: the gradient as the panel is chosen or left, the picture's fade): the rest stay the game's drawing. Each published cell's colours run
 * on the line from the frame before's (h->before, ramp). A textured draw is a record of its own, sent before the game's draw: the CLUT the
 * game uploads around it (a location's picture) is read as it drew it (gpu_hw.c pins the palette the record found). A window just come up is
 * the game's drawing alone. */
enum { NOW_KEEP = 24, NOW_KEEP_DRAWS = 160, NOW_KEEP_CELLS = 320 };
typedef struct {
    short u, v, w, h, tex_w, tex_h;
    unsigned char untextured, quad;
    unsigned colour[4];
} now_cell;
typedef struct {
    unsigned serial;
    const void* key;
    int draws, cells, full; /* full: more draws or cells than are kept (the frame after takes no colours from it) */
    unsigned short draw_end[NOW_KEEP_DRAWS];
    now_cell cell[NOW_KEEP_CELLS];
} now_drawn;
static now_drawn now_keep[NOW_KEEP] HUD_HOST;

static struct {
    int open, moving, anchor, part, was, keep;
    const void* key;
    float dx, dy;
    unsigned mode;
    pc_ui_record ui;
} now_window HUD_HOST;

static now_cell now_cell_of(const pc_ui_cell* c)
{
    now_cell k = { (short)c->u, (short)c->v, (short)c->w, (short)c->h, (short)c->tex_w, (short)c->tex_h, (unsigned char)c->untextured,
        (unsigned char)c->quad, { 0 } };
    pc_ui_cell_colours(c, k.colour);
    return k;
}

static void now_window_out(void)
{
    pc_ui_hud* h = &now_window.ui.hud;
    if (!h->count)
        return;
    for (int i = 0; i < h->count; ++i)
        h->lift[i][0] = now_window.dx, h->lift[i][1] = now_window.dy;
    h->anchor = now_window.anchor;
    h->pin = 1;
    hud_glyph_runs(h);
    now_window.ui.kind = PC_UI_WINDOW;
    now_window.ui.hud.part = now_window.part++;
    pc_frame_ui_now(&now_window.ui);
    memset(&now_window.ui, 0, sizeof now_window.ui);
}

void pc_ui_window_now_begin(const void* key, int x, int y)
{
    const int now[2] = { x, y };
    int before[2];
    const unsigned serial = pc_frame_serial();
    now_window.open = 0;
    if (!hud_publishing())
        return;
    const int had = hud_state(PC_UI_WINDOW, key, now, 2, before);
    float dx = had ? (float)(before[0] - x) : 0, dy = had ? (float)(before[1] - y) : 0;
    if (dx * dx + dy * dy > pc_ui_glide_max * pc_ui_glide_max) /* (a jump) */
        dx = dy = 0;
    int was = -1, keep = -1;
    for (int i = 0; i < NOW_KEEP; ++i) { /* (the frame before's draws, and this frame's: drawn again, or a slot not kept for the frame after) */
        if (now_keep[i].key == key && now_keep[i].serial + 1 == serial && !now_keep[i].full)
            was = i;
        if (now_keep[i].key == key && now_keep[i].serial == serial)
            keep = i;
    }
    for (int i = 0; i < NOW_KEEP && keep < 0; ++i)
        if (i != was && (!now_keep[i].serial || now_keep[i].serial + 1 < serial))
            keep = i;
    if (keep >= 0)
        now_keep[keep].serial = serial, now_keep[keep].key = key, now_keep[keep].draws = now_keep[keep].cells = now_keep[keep].full = 0;
    memset(&now_window.ui, 0, sizeof now_window.ui);
    now_window.open = 1, now_window.moving = dx != 0 || dy != 0, now_window.key = key, now_window.part = 0, now_window.was = was;
    now_window.keep = keep, now_window.dx = dx, now_window.dy = dy, now_window.mode = 0, now_window.anchor = -1;
}

/* `run`: the items are drawn as a run (pc_frame_immediate_run: in pc_frame_order's order), else in the order they were made. */
int pc_ui_window_now_items(int first, int end, int run)
{
    if (!now_window.open || first >= end || pc_classic_immediate_held()) /* (held back: not drawn) */
        return 0;
    static pc_ui_hud piece HUD_HOST;
    int stop = end;
    hud_cells_mode = now_window.mode;
    const int made = hud_cells(first, &stop, 0, &piece) && stop == end;
    hud_cells_mode = 0;
    for (int i = first; i < end; ++i) { /* (the mode the GPU is left in: the next draw's) */
        const pc_item* it = pc_frame_item(i);
        if (it->kind == PC_ITEM_MODE_SET || (it->kind != PC_ITEM_NONE && it->mode != PC_ITEM_INHERIT))
            now_window.mode = it->mode;
        if (it->kind != PC_ITEM_NONE && it->kind != PC_ITEM_MODE_SET && (it->flags & PC_ITEM_AFTER))
            now_window.mode = it->after;
    }
    int at[PC_UI_HUD_CELLS];
    const int count = made ? piece.count : 0;
    for (int k = 0; k < count; ++k)
        at[k] = k;
    if (run && count) { /* (in the order the run draws them: pc_frame_order's, by depth and the last made first) */
        static int order[PC_FRAME_ITEMS] HUD_HOST;
        static unsigned short rank[PC_FRAME_ITEMS] HUD_HOST;
        const int n = pc_frame_order(first, end - first, 0, order, PC_FRAME_ITEMS);
        for (int k = 0; k < n; ++k)
            rank[order[k] - first] = (unsigned short)k;
        for (int k = 1; k < count; ++k)
            for (int j = k; j > 0 && rank[piece.item[at[j - 1]]] > rank[piece.item[at[j]]]; --j) {
                const int t = at[j];
                at[j] = at[j - 1], at[j - 1] = t;
            }
    }
    /* The draw's cells at the frame before (the same draw of the window, with the same cells): their colours. */
    unsigned before[PC_UI_HUD_CELLS][4];
    int changed = 0, textured = 0;
    const int draw = now_window.keep >= 0 ? now_keep[now_window.keep].draws : -1;
    const int was = now_window.was;
    const int from = was >= 0 && draw >= 0 && draw < now_keep[was].draws ? (draw ? now_keep[was].draw_end[draw - 1] : 0) : -1;
    const int same = from >= 0 && now_keep[was].draw_end[draw] - from == count;
    for (int k = 0; k < count; ++k) {
        const pc_ui_cell* c = &piece.cell[at[k]];
        const now_cell now = now_cell_of(c);
        const now_cell* then = same ? &now_keep[was].cell[from + k] : NULL;
        const int match = then && then->u == now.u && then->v == now.v && then->w == now.w && then->h == now.h && then->tex_w == now.tex_w
            && then->tex_h == now.tex_h && then->untextured == now.untextured && then->quad == now.quad;
        memcpy(before[k], match ? then->colour : now.colour, sizeof before[k]);
        changed |= match && memcmp(then->colour, now.colour, sizeof now.colour) != 0;
        textured |= !c->untextured && !c->glyph && !piece.word[at[k]];
    }
    if (now_window.keep >= 0) { /* (kept for the frame after) */
        now_drawn* k = &now_keep[now_window.keep];
        if (k->draws >= NOW_KEEP_DRAWS || k->cells + count > NOW_KEEP_CELLS)
            k->full = 1;
        else {
            for (int i = 0; i < count; ++i)
                k->cell[k->cells++] = now_cell_of(&piece.cell[at[i]]);
            k->draw_end[k->draws++] = (unsigned short)k->cells;
        }
    }
    pc_ui_hud* h = &now_window.ui.hud;
    if (!count || !(now_window.moving || changed)) { /* (the game's drawing: what was taken before it goes out first, in the order drawn) */
        now_window_out();
        return 0;
    }
    const pc_view_geometry edge = pc_frame_immediate_placement().geometry;
    const int anchor = edge == PC_VIEW_LEFT ? PC_HUD_ANCHOR_LEFT : edge == PC_VIEW_RIGHT ? PC_HUD_ANCHOR_RIGHT : PC_HUD_ANCHOR_CENTRE;
    if (h->count && (anchor != now_window.anchor || h->count + count > PC_UI_HUD_CELLS || textured))
        now_window_out();
    now_window.anchor = anchor;
    for (int k = 0; k < count; ++k) {
        const int i = at[k];
        h->cell[h->count] = piece.cell[i], h->word[h->count] = piece.word[i], h->item[h->count] = piece.item[i];
        memcpy(h->before[h->count], before[k], sizeof before[k]);
        ++h->count;
    }
    h->ramp |= changed;
    if (textured) /* (now, before the game's draw: the CLUT as it draws with it) */
        now_window_out();
    for (int i = first; i < end; ++i)
        pc_frame_item(i)->flags |= PC_ITEM_HW_HIDDEN;
    return 1;
}

/* The game's text that no other presenter holds (draw_items.c sweep_text: a run of items first .. end, each a glyph of the font or of the raw
 * printer's small capitals, one screen edge, not inside another record's range; `mode` the draw mode in effect at `first`): one record of it,
 * drawn by the present pass as a HUD element's cells are (gpu_hw.c draw_hud_cells: the font's glyphs through the typography's layout, the raw
 * printer's words set as words), where the game put it (lifted by dx, dy at the game frame before: a run that slides). Text at rest and text that moves are both the typography's: no glyph of the game's
 * printers is drawn as the game's own quad. 0 when the items are not cells of a record (the game's drawing stays). */
int pc_ui_text_run(int first, int end, unsigned mode, float dx, float dy)
{
    static pc_ui_record ui HUD_HOST;
    if (!hud_publishing() || first >= end)
        return 0;
    memset(&ui, 0, sizeof ui);
    ui.kind = PC_UI_TEXT;
    int stop = end;
    hud_cells_mode = mode;
    const int made = hud_cells(first, &stop, 0, &ui.hud) && stop == end;
    hud_cells_mode = 0;
    if (dx * dx + dy * dy > pc_ui_glide_max * pc_ui_glide_max) /* (a jump) */
        dx = dy = 0;
    for (int i = 0; made && i < ui.hud.count; ++i)
        ui.hud.lift[i][0] = dx, ui.hud.lift[i][1] = dy;
    return made && pc_frame_ui_add_ordered(&ui, first, end);
}

void pc_ui_window_now_end(void)
{
    if (now_window.open)
        now_window_out();
    now_window.open = 0;
}

/* A window the game slides by an offset it steps each game frame (Storage's buttons and counts, Loot's capacities, Rename's grid and boxes): its
 * cells lifted from the offset at the game frame before to now's (x, y). A window that has just come up starts at `from` when it has one (the
 * place it comes in from), else where the game drew it. */
static void publish_slide(int kind, const void* key, int first, int end, int x, int y, const int* from)
{
    const int now[2] = { x, y };
    int before[2];
    if (!hud_state(kind, key, now, 2, before)) {
        if (!from)
            return;
        before[0] = from[0], before[1] = from[1];
    }
    if (before[0] != now[0] || before[1] != now[1])
        publish_window(PC_UI_WINDOW, key, first, end, (float)(before[0] - now[0]), (float)(before[1] - now[1]));
}

/* An element of cells that moves as one: lifted by (dx, dy) between the frames. */
static int publish_hud_moved(int kind, const void* key, int first, int end, float dx, float dy, int ramp, unsigned stop)
{
    static pc_ui_record ui HUD_HOST;
    if (!hud_publishing() || first >= end)
        return 0;
    memset(&ui, 0, sizeof ui);
    ui.kind = kind;
    if (!hud_cells(first, &end, stop, &ui.hud))
        return 0;
    for (int i = 0; i < ui.hud.count; ++i)
        ui.hud.lift[i][0] = dx, ui.hud.lift[i][1] = dy;
    return hud_publish(&ui, key, first, end, ramp);
}

static int phase_kind_on(int kind)
{
    if ((kind == PC_HUD_TEXT_BAND || kind == PC_HUD_TEXT_FRAME || kind == PC_HUD_BOX_TEXT) && pc_dialogue_present_on && pc_dialogue_present_on())
        return 0;
    return kind != PC_HUD_DAMAGE;
}
static void classic_phases(int kind, int anchor, int box_id)
{
    /* (a phase list's markers, 4 words each: the frame holds at most PC_FRAME_ITEMS; a map of every room made 1228 of them, more than a 4096-word arena held, and the rest
     * overwrote the statics after it) */
    static u_long arena[4 * PC_FRAME_ITEMS] __attribute__((section(".data.rood_host")));
    int phases = pc_present_phases ? pc_present_phases() : 0, k, t, element;
    unsigned long long cost;
    short prev[3], now[3];
    if (phases < 2 || !pc_hud_classic_phased || !pc_hud_classic_phased() || shown_end <= shown_first)
        return;
    if (!phase_kind_on(kind)) /* (the kind's own switch) */
        return;
    cost = pc_frame_variants_cost_begin();
    element = pc_frame_variants_begin(shown_first, shown_end, phases);
    if (!element)
        return;
    for (t = 0; t < tick_text_count; ++t) /* (the tick's text holds: drawn in every image) */
        pc_frame_variants_hold(tick_text[t][0], tick_text[t][1]);
    if (pc_hud_classic_phase_world(prev, now)) /* (over an actor: followed through the 3D in-between) */
        pc_frame_variants_world(element, prev, now);
    for (k = 1; k < phases; ++k) {
        const pc_hud_classic_cmd* cmds;
        int count = pc_hud_classic_phase(k, phases, &cmds), items, placed = emit_placed, a, kept;
        u_long* cursor = packet_cursor();
        if (count < 0) { /* (a phase without a list would show nothing there: the element keeps its tick's list alone) */
            pc_frame_variants_cancel(element);
            break;
        }
        pc_frame_scratch_begin_keep(kind == PC_HUD_MAP_ROOMS || kind == PC_HUD_MINIMAP ? PC_FRAME_SCRATCH_MAP : 0); /* (the map's rooms are thousands of items a list, the others a few hundred at most) */
        items = pc_frame_count();
        packet_cursor_set(arena);
        emit_placed = 0;
        shadow_count = 0;
        shadowing = 1;
        box_shadow_id = -1;
        for (a = 0; a < 8; ++a) /* (a menu row's emit links into menu_shadow: the table that orders its pieces) */
            menu_shadow[a] = 0;
        menu_shadowed = 0;
        phase_list = 1;
        classic_packets(cmds, count, anchor, kind, 1);
        if (packet_cursor() > arena + sizeof arena / sizeof arena[0]) /* (past the arena it has written over the statics after it: nothing recovers) */
            __builtin_trap();
        phase_list = 0;
        shadowing = 0;
        a = pc_hud_classic_anchor && pc_hud_classic_anchor() >= 0 ? pc_hud_classic_anchor() : anchor;
        if (a != PC_HUD_ANCHOR_GAME) /* (placed by data, exactly: as the tick's list is) */
            pc_frame_view_layer(items, classic_layer(a));
        if (!(menu_shadowed ? pc_frame_variant_take_placed(element, k, items, shown_first, shown_end, menu_shadow, 8)
                            : pc_frame_variant_take(element, k, items, shown_first, shown_end))) { /* (the lists are full: this element has none) */
            pc_frame_scratch_end();
            packet_cursor_set(cursor);
            emit_placed = placed;
            pc_frame_variants_cancel(element);
            break;
        }
        kept = pc_frame_scratch_end();
        packet_cursor_set(cursor);
        emit_placed = placed;
        if (!kept) { /* (a list that overwrote more of the frame than is kept: given up) */
            pc_frame_variants_cancel(element);
            break;
        }
    }
    pc_frame_variants_cost_end(cost);
}

extern int pc_hud_classic_native_present(int kind) __attribute__((weak));
static int publish_native_ui(const pc_hud_fields* f, int first, int end);

/* After a hook's statement, its fields read: the capture (RPC packets, the gate), the record, then the
 * parity gate, the classic claim's draw (the game's packets suppressed) or the game's own drawing.
 * slots: the game's (bytes from vs_scratch.depthOt), drawing order sorted by the walk; enclosing: the
 * anchor a caller gives the range after the hook (the gauges' panel, 146C.c). Returns pc_hud_record's. */
static int classic_finish(int kind, pc_hud_fields* f, void* first, void* end, const int* slots, int nslots,
    int enclosing)
{
    int amount, items_first, items_end, packets = first != end;
    pc_classic_site_items(&items_first, &items_end);
    shown_first = shown_end = 0;
    /* The claim's draws are items, whatever the game's own were: placed in the ordering table by markers when the game's drawing
     * here was (or was packets, or nothing: the table is there), else a frame of items alone, drawn by their order. */
    emit_items = 1;
    emit_placed = items_end > items_first ? pc_frame_is_placed(items_first) : 1;
    if (pc_classic_capturing()) { /* (RPC packets, the parity gate) */
        static pc_classic_packet game[PC_CLASSIC_CAPTURE] __attribute__((section(".data.rood_host"))), scanned[PC_CLASSIC_CAPTURE] __attribute__((section(".data.rood_host")));
        int count = 0;
        if (!packets) {
            /* (items alone: nothing is linked into a table) */
        } else if (kind == PC_HUD_TEXT_FRAME || kind == PC_HUD_TEXT_BAND || kind == PC_HUD_BOX_TEXT) /* (the text boxes'
                                                                                                * own table) */
            count = box_entries(kind, vs_menu_activeTextBoxOrderingTable, f->box_id, kind == PC_HUD_TEXT_BAND ? vs_scratch.frontOt : NULL, first,
                end, game, PC_CLASSIC_CAPTURE);
        else
            count = pc_classic_walk_slots(slots, nslots, kind == PC_HUD_ABILITY_ICONS, enclosing, first, end, game,
                PC_CLASSIC_CAPTURE);
        pc_classic_walker guest = pc_classic_guest();
        int allocated = packets ? pc_classic_scan(&guest, first, end, scanned, PC_CLASSIC_CAPTURE) : 0;
        count += pc_classic_walk_items(&guest, items_first, items_end, game + count, PC_CLASSIC_CAPTURE - count);
        allocated += pc_classic_walk_items(&guest, items_first, items_end, scanned + allocated, PC_CLASSIC_CAPTURE - allocated);
        pc_classic_capture_game(kind, game, count, pc_vsync_count ? pc_vsync_count() : 0, f->text);
        pc_classic_capture_allocated(kind, allocated);
    }
    amount = pc_hud_record(f);
    if (pc_classic_parity_on() && !amount) {
        parity(kind, f->anchor);
        emit_items = emit_placed = 0;
        return 0;
    }
    if (amount == 2) { /* the classic flavour: the claim draws now, into packets of the game's kinds */
        const pc_hud_classic_cmd* cmds;
        int count = native_cmd ? (cmds = native_cmd, 1) : pc_hud_classic_draw ? pc_hud_classic_draw(&cmds) : -1;
        if (count < 0) {
            emit_items = emit_placed = 0;
            return 0; /* it failed: the game's own drawing */
        }
        pc_classic_suppress(first, end); /* (emit-only: the game's call ran, its packets are no-ops) */
        pc_frame_suppress(items_first, items_end); /* (and its items not drawn) */
        if (packets) { /* (and by the slots' links: an empty stat bar's 3-word tile in 14 words ends the allocation walk) */
            char* base = vs_scratch.depthOt;
            int i;
            for (i = 0; i < nslots; ++i)
                pc_classic_suppress_linked((const unsigned*)(base + slots[i]), first, end);
            if (kind == PC_HUD_ABILITY_ICONS)
                pc_classic_suppress_linked((const unsigned*)vs_scratch.frontOt, first, end);
        }
        shown_first = pc_frame_count();
        classic_packets(cmds, count, f->anchor, kind, 0);
        shown_end = pc_frame_count();
        if ((kind == PC_HUD_TEXT_FRAME || kind == PC_HUD_TEXT_BAND || kind == PC_HUD_BOX_TEXT)
            && pc_dialogue_retarget)
            pc_dialogue_retarget(items_first, items_end, shown_first, shown_end);
        const int published = kind != PC_HUD_DAMAGE && pc_hud_classic_native_present && pc_hud_classic_native_present(kind)
            && (kind == PC_HUD_MENU_ROW ? publish_menu_row(f, cmds, shown_first, shown_end)
                : kind == PC_HUD_MENU_CURSOR || kind == PC_HUD_MENU_COMMAND ? publish_menu_hand(f, cmds, count, kind == PC_HUD_MENU_COMMAND)
                                           : publish_native_ui(f, shown_first, shown_end));
        if (!published && !native_cmd)
            classic_phases(kind, f->anchor, f->box_id);
    } else {
        shown_first = items_first, shown_end = items_end;
        if (amount == 0 && (kind == PC_HUD_GAUGES || kind == PC_HUD_ACTOR_WORD))
            pc_frame_text_leave(items_first, items_end); /* (the game's own gauges and words over the actors: rood.classic's draw of them is
                                                          * a native presenter's record, which holds their glyphs; drawn by the game they
                                                          * look as that, not as the text sweep's typography) */
        if (kind == PC_HUD_MENU_ROW && amount == 0) /* (the game's own row: its band at the display's rate too) */
            publish_menu_row(f, NULL, items_first, items_end);
    }
    emit_items = emit_placed = 0;
    return amount;
}

/* The gauges (hud.h PC_HUD_GAUGES): 5BF94.c's PC_CLASSIC around vs_battle_drawBattleHud's _renderStatBar calls and
 * RISK ZERO; record the HUD record (vs_battle_actor2: currentHP .. risk). */
extern int vs_battle_hudSlideOffset; /* the status display's slide (5BF94.c) */
void pc_hud_gauges(void* record, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    vs_battle_actor2* actor = record;
    if (!actor || site_empty(first, end))
        return;
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_GAUGES;
    f.key = &f;
    f.hp = actor->currentHP, f.max_hp = actor->maxHP;
    f.mp = actor->currentMP, f.max_mp = actor->maxMP;
    f.risk = actor->risk;
    f.slide = vs_battle_hudSlideOffset;
    append(number(append(number(append(f.text, f.text + sizeof f.text, "HP "), f.text + sizeof f.text, f.hp),
                      f.text + sizeof f.text, " MP "),
               f.text + sizeof f.text, f.mp),
        f.text + sizeof f.text, f.risk ? " RISK" : " RISK ZERO");
    f.x = 50, f.y = 18, f.w = 140, f.h = 20; /* (the gauges' box, the panel's top-left) */
    f.rgb = 0xFFFFFF;
    f.anchor = PC_HUD_ANCHOR_LEFT;
    classic_finish(PC_HUD_GAUGES, &f, first, end, gauge_slots, 2, 1 /* the panel's left edge, 146C.c */);
}

/* Each group excludes pc_weapon_slots_label's own packets/side effects. Nine stable keys. */
void pc_hud_ability_icons(void* record, void* first, void* end)
{
    static pc_hud_fields fields[9] HUD_HOST;
    const pc_classic_ability_icons* icons = record;
    pc_hud_fields* f = &fields[icons->group];
    *f = (pc_hud_fields) { 0 };
    f->kind = PC_HUD_ABILITY_ICONS;
    f->key = f;
    f->ability_animation = icons->animation;
    f->ability_offset = icons->offset;
    f->ability_group = icons->group;
    f->ability_availability = icons->availability;
    f->anchor = PC_HUD_ANCHOR_CENTRE;
    classic_finish(PC_HUD_ABILITY_ICONS, f, first, end, NULL, 0, 0);
    /* (the slide: the left groups (4..7, the cross) sit at the offset, the right ones (0..3) at 160 less it: vs_battle_rowAnimationSteps a game frame) */
    int before;
    if (hud_state(PC_HUD_ABILITY_ICONS, f, &icons->offset, 1, &before))
        publish_hud_moved(PC_HUD_ABILITY_ICONS, f, shown_first, shown_end, (float)((icons->group < 4 ? -1 : 1) * (before - icons->offset)), 0, 0, 0);
}

/* A word over an actor (2842C.c's label loop): which draw the game chose and its inputs, copied at the call;
 * x, y the place the loop gave it. One element per label record. */
static void label_world(pc_hud_fields* f, int x, int y);
void pc_hud_actor_word(void* record, int x, int y, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    static const int slots[] = { -20 };
    const pc_classic_actor_word* word = record;
    if (!word || site_empty(first, end))
        return; /* nothing drawn (no pieces, off the screen) */
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_ACTOR_WORD;
    f.key = word->label;
    f.age = word->age;
    f.call_x = x, f.call_y = y;
    f.x = (float)x, f.y = (float)y;
    f.word_miss = word->miss;
    f.word_label = word->miss ? 0 : word->index;
    f.word_lowered = !word->miss && word->lowered;
    append(f.text, f.text + sizeof f.text, word->miss ? "MISS" : "");
    if (!word->miss)
        number(append(f.text, f.text + sizeof f.text, "label "), f.text + sizeof f.text, f.word_label);
    f.life = DAMAGE_LIFE;
    f.anchor = PC_HUD_ANCHOR_CENTRE;
    label_world(&f, x, y);
    classic_finish(PC_HUD_ACTOR_WORD, &f, first, end, slots, 1, 0);
}

/* An image (vs_render_drawGimLayer): which, its drawer, CLUT word and slot, as the game called the drawer; one element per
 * image. Only the tiled drawer (vs_render_gimLayerDrawRoutines[0]: the opening's cards) is the classic layer's: the others (the
 * credits' wipes, ...) stay the game's until a scene the gate plays shows them. */
void pc_hud_image(void* record, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    static char keys[3];
    const pc_classic_image* image = record;
    if (!image || site_empty(first, end) || image->image < 0 || image->image > 2 || image->mode != 0)
        return;
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_IMAGE;
    f.key = &keys[image->image];
    f.image_index = image->image, f.image_mode = image->mode, f.image_clut = image->clut;
    f.anchor = PC_HUD_ANCHOR_CENTRE;
    append(f.text, f.text + sizeof f.text, "image");
    element_slot = image->slot;
    image_records[image->image] = image->gim;
    classic_finish(PC_HUD_IMAGE, &f, first, end, &image->slot, 1, 0);
}

static int target_motion_index HUD_HOST = -1, target_motion_from_x HUD_HOST;
void pc_hud_target_row_motion(int index, int from_x)
{
    target_motion_index = index;
    target_motion_from_x = from_x;
}


/* A target row (58578.c vs_battle_drawSphereTargetLabel): its name (copied), place, selected, the plate's fade (before the game steps
 * it) and colour bank, and the slot it linked into. One element per row. */
enum { TARGET_NAME_CLUT = 0x37F6 }; /* (the raw printer's info style: render_text_raw_color.zig) */
void pc_hud_target_row(void* record, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    const pc_classic_target_row* row = record;
    if (!row || site_empty(first, end))
        return;
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_TARGET_ROW;
    f.key = row->row;
    if (row->text)
        append(f.text, f.text + sizeof f.text, row->text);
    f.row_selected = row->selected != 0, f.row_fade = row->fade, f.row_bank = row->bank;
    f.call_x = row->x, f.call_y = row->y;
    f.x = (float)row->x + 36, f.y = (float)row->y + 4, f.w = 72, f.h = 8; /* (the plate's box) */
    f.anchor = PC_HUD_ANCHOR_CENTRE;
    element_slot = row->slot;
    classic_finish(PC_HUD_TARGET_ROW, &f, first, end, &row->slot, 1, 0);
    if (target_motion_index >= 0 && target_motion_index < 24) {
        /* (the name: the game's text record, lifted as the plate is) */
        pc_frame_text_lift(shown_first, shown_end, target_motion_from_x - row->x, 0);
        /* (the plate and its shadow, drawn under the name (their items after its glyphs): a record, slid with the row and its gradient on the
         * line from the frame before's as the game fades it, a step a game frame; the name stays the raw printer's, which the typography sets) */
        int plate = shown_first;
        while (plate < shown_end && pc_frame_item(plate)->kind == PC_ITEM_SPRITE) /* (the name's glyphs: the plate has no sprite) */
            ++plate;
        publish_hud_moved(PC_HUD_TARGET_ROW, row->row, plate, shown_end, (float)(target_motion_from_x - row->x), 0, 1, TARGET_NAME_CLUT);
    }
}

/* The claim's leader as a record (ui_damage.h pc_ui_leader), with the game frame before's: the present pass draws it at each image. The claim
 * draws the second sweep (from age 18) first, then the first. Not when the game drew it (no claim) or it drew something else. */
static void publish_leader(const void* key)
{
    static pc_ui_record ui HUD_HOST;
    if (leader_drawn.count < 1 || leader_drawn.count > 2 || !hud_publishing() || shown_first >= shown_end)
        return;
    memset(&ui, 0, sizeof ui);
    ui.kind = PC_UI_LEADER_KIND;
    pc_ui_leader* l = &ui.leader;
    l->x = leader_drawn.x, l->y = leader_drawn.y, l->row_x = leader_drawn.row_x, l->row_y = leader_drawn.row_y, l->left = leader_drawn.left;
    l->count[0] = leader_drawn.sweep[leader_drawn.count - 1];
    l->count[1] = leader_drawn.count == 2 ? leader_drawn.sweep[0] : PC_UI_LEADER_NONE;
    const int now[4] = { l->x | l->y << 16, l->row_x | l->row_y << 16, l->count[0], l->count[1] };
    int before[4];
    if (hud_state(PC_UI_LEADER_KIND, key, now, 4, before)) {
        l->has_before = 1;
        l->x_before = (short)before[0], l->y_before = before[0] >> 16, l->row_x_before = (short)before[1], l->row_y_before = before[1] >> 16;
        l->count_before[0] = before[2], l->count_before[1] = before[3];
        const float dx = (float)(l->x - l->x_before), dy = (float)(l->y - l->y_before);
        if (dx * dx + dy * dy > pc_ui_glide_max * pc_ui_glide_max)
            l->has_before = 0;
    }
    if (!l->has_before)
        l->x_before = l->x, l->y_before = l->y, l->row_x_before = l->row_x, l->row_y_before = l->row_y,
        l->count_before[0] = l->count[0], l->count_before[1] = l->count[1];
    int end = shown_end;
    pc_ui_hud anchor; /* (the edge the line items are placed by) */
    l->anchor = hud_anchor(shown_first, end, &anchor) ? anchor.anchor : PC_HUD_ANCHOR_CENTRE;
    pc_frame_ui_add_ordered(&ui, shown_first, end);
}

/* A selected row's leader lines (vs_battle_drawSphereTargetLabel): their start, the row's place and their age. One element per row. */
void pc_hud_target_line(void* record, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    const pc_classic_target_line* line = record;
    int slot;
    if (!line || site_empty(first, end))
        return;
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_TARGET_LINE;
    f.key = line->row;
    f.call_x = line->x, f.call_y = line->y;
    f.row_x = line->row_x, f.row_y = line->row_y;
    f.age = line->age;
    f.x = (float)line->x, f.y = (float)line->y;
    f.anchor = PC_HUD_ANCHOR_CENTRE;
    append(f.text, f.text + sizeof f.text, "line");
    slot = (int)((char*)vs_scratch.frontOt - (char*)vs_scratch.depthOt);
    leader_drawn.count = 0;
    classic_finish(PC_HUD_TARGET_LINE, &f, first, end, &slot, 1, 0);
    publish_leader(line->row);
}

/* The area target's marker (vs_battle_drawSpherePositionCursor): its place, lock and brightness step. */
void pc_hud_target_marker(void* record, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    static const int slots[] = { -4 };
    const pc_classic_target_marker* marker = record;
    if (!marker || site_empty(first, end))
        return;
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_TARGET_MARKER;
    f.key = &f;
    f.call_x = marker->x, f.call_y = marker->y;
    f.marker_lock = marker->lock, f.marker_step = marker->step;
    f.x = (float)marker->x, f.y = (float)marker->y;
    f.anchor = PC_HUD_ANCHOR_CENTRE;
    append(f.text, f.text + sizeof f.text, "marker");
    classic_finish(PC_HUD_TARGET_MARKER, &f, first, end, slots, 1, 0);
    /* (the marker hangs from the target point projected, and one of its sprites pulses a step a game frame) */
    static const char key;
    const int now[3] = { marker->x, marker->y, marker->lock }, *was = now;
    int before[3];
    if (hud_state(PC_HUD_TARGET_MARKER, &key, now, 3, before) && before[2] == marker->lock)
        was = before;
    publish_hud_moved(PC_HUD_TARGET_MARKER, &key, shown_first, shown_end, (float)(was[0] - marker->x), (float)(was[1] - marker->y), 1, 0);
}

/* MAINMENU's shared frame (58EC.c's PC_CLASSIC sites, classic_hook.h): each piece as the game drew it, with what
 * it drew it from. A row is one element per row (0..39); the others one each. The game's packets are walked from
 * its slots: the background's own, vs_scratch.frontOt (a row's: unk8 - 4 .. + 12). */
/* The screens toured (vs_battle_menuState.currentMenu & 0x3F, a bit each; menu_model.c SCREENS): 1 Magic (MENU0),
 * 2 Break Arts (MENU1), 3 Battle Abilities (MENU2), 4 Items (MENU3), 5 Status (MENU4), 6 the Map (MENU5), 7 Data
 * (MENU7), 8 the Option screen (MENU8), 9 Score (MENU9), 10 the Quick Manual (MENUE), 12 Loot (MENUB), 13 Setup
 * (MENUC), 14 Storage (MENUD). Not here: 15 (MENUF: its own kinds,
 * menuf and menuf_load, pc_hud_menuf and the immediate site; it draws none of these; 11 unused). */
#define MENU_TOURED_SCREENS 0x77FEu /* bits 1..10, 12..14 */
/* The screens each of the Items screen's own panels is claimed on (bits as above, by kind from PC_HUD_ITEMS_CATEGORY),
 * each where a tour covers it: 4 Items (MENU3) all six; 5 Status (MENU4), 13 Setup (MENUC) and 14 Storage (MENUD) the
 * C48.c panels (stats, DP / PP bars, table); 12 Loot (MENUB's Organize inventory: items0.h's icons, items1.h's status
 * views, its own copy of the STATUS strip, 260.c) all six; MENUD's own copy of the gem slots (234.c _gripNavigation)
 * and of the category icons (234.c vs_menu_containerDrawCategoryIcons); a misc item's discard amount (items1.h on Items and Loot's Organize inventory, MENUD's copy). The other screens' own: the OK mark on 13 Setup (MENUC _drawOk) and
 * 14 Storage (its top menu), Storage's button strip and counts (14), Loot's capacities strip (12); the rename grid and its
 * highlight boxes on 8 (MENU8's _renderRenameMenu: from Setup's Rename, currentMenu 8). */
#define PANEL_C48 (1u << 4 | 1u << 5 | 1u << 12 | 1u << 13 | 1u << 14)
/* The screens BATTLE's hand (5BF94.c vs_battle_drawCursor, drawn as menu_cursor) is claimed on: 12 Loot (MENUB's Yes / No
 * and row menus), 13 Setup (MENUC's Yes / No), 8 the rename grid's Yes / No (MENU8 _confirmationScreen: the Option
 * screen's own menus draw no BATTLE hand), 7 MENU7's container prompts (_promptYesNo: before Storage, and its warning
 * after; the Data screen's file menu draws its own hand, by DrawPrim), 3 Battle Abilities (MENU2's learned list).
 * Not: the battle command list (the menu closed): no MAINMENU screen. */
/* The field's command list (MAGIC .. QUICK MANUAL, currentMenu 0: vs_menu_frameworkUpdateMainMenuSelection, BATTLE's hand): only its hand is a
 * claim (the T2 glide); its rows and title are the game's own. */
#define COMMAND_LIST_SCREEN 1u
#define CLOSING_LIST_SCREEN (1u << 31) /* currentMenu 0x1F: the command list slides out and the framework (vs_menu_frameworkUpdateMenuOverlay) draws its rows */
#define BATTLE_CURSOR_SCREENS (COMMAND_LIST_SCREEN | 1u << 3 | 1u << 7 | 1u << 8 | 1u << 12 | 1u << 13)
static const unsigned short PANEL_SCREENS[PC_HUD_KINDS - PC_HUD_ITEMS_CATEGORY] = {
    [PC_HUD_ITEMS_CATEGORY - PC_HUD_ITEMS_CATEGORY] = 1u << 4 | 1u << 12 | 1u << 14, /* (14: MENUD's copy, 234.c) */
    [PC_HUD_ITEMS_STATUS_BUTTON - PC_HUD_ITEMS_CATEGORY] = 1u << 4 | 1u << 12,
    [PC_HUD_EQUIP_STATS - PC_HUD_ITEMS_CATEGORY] = PANEL_C48,
    [PC_HUD_DP_PP_BARS - PC_HUD_ITEMS_CATEGORY] = PANEL_C48,
    [PC_HUD_GEM_SLOTS - PC_HUD_ITEMS_CATEGORY] = 1u << 4 | 1u << 12 | 1u << 14,
    [PC_HUD_STAT_PAGE - PC_HUD_ITEMS_CATEGORY] = PANEL_C48,
    [PC_HUD_OK_MARK - PC_HUD_ITEMS_CATEGORY] = 1u << 13 | 1u << 14,     /* MENUC's _drawOk, MENUD's top menu */
    [PC_HUD_STORAGE_BUTTONS - PC_HUD_ITEMS_CATEGORY] = 1u << 14,
    [PC_HUD_STORAGE_COUNTS - PC_HUD_ITEMS_CATEGORY] = 1u << 14,
    [PC_HUD_LOOT_CAPACITIES - PC_HUD_ITEMS_CATEGORY] = 1u << 12,
    [PC_HUD_DISCARD_COUNT - PC_HUD_ITEMS_CATEGORY] = 1u << 4 | 1u << 12 | 1u << 14, /* items1.h on Items and Loot's
                                                                                    * Organize inventory, MENUD's copy */
    [PC_HUD_RENAME_GRID - PC_HUD_ITEMS_CATEGORY] = 1u << 8, /* MENU8 _renderRenameMenu */
    [PC_HUD_RENAME_BOX - PC_HUD_ITEMS_CATEGORY] = 1u << 8,  /* MENU8 _highlightSelection */
};
static unsigned char menu_row_item[PC_CLASSIC_MENU_ITEM_BYTES] HUD_HOST;
_Static_assert(sizeof(vs_battle_menuItem_t) == PC_CLASSIC_MENU_ITEM_BYTES, "menu item record");
_Static_assert(sizeof(((pc_hud_fields*)0)->menu_item) == PC_CLASSIC_MENU_ITEM_BYTES, "hud.h menu_item"); /* the row the element just recorded drew: d.menu_row's copy */
/* The Items screen's category icons and STATUS button (MENU3, items0.h _renderItemCategory, 16C.c): their cells moved from where the game had them at the
 * game frame before. The icons sit at the step's height (8 a game frame as the row comes down or goes up), save the chosen one when it is raised to the
 * list's head (it holds at its place); the button, its window and its word sit `row` left of their places (vs_battle_rowAnimationSteps as it comes in,
 * 32 a game frame as it goes). */
static void publish_items_panel(int kind, const pc_hud_fields* f)
{
    static pc_ui_record ui HUD_HOST;
    const int now = f->items_step;
    int before, end = shown_end;
    if (!hud_state(kind, f, &now, 1, &before) || before == now || !hud_publishing() || shown_first >= shown_end)
        return;
    memset(&ui, 0, sizeof ui);
    ui.kind = kind;
    if (!hud_cells(shown_first, &end, 0, &ui.hud))
        return;
    for (int i = 0; i < ui.hud.count; ++i) {
        const pc_ui_cell* c = &ui.hud.cell[i];
        if (kind == PC_HUD_ITEMS_STATUS_BUTTON)
            ui.hud.lift[i][0] = (float)(now - before);
        else if (!(f->items_highlight == 1 && f->items_on_row != f->items_selected && c->u == 120 + f->items_selected * 16))
            ui.hud.lift[i][1] = (float)(before - now);
    }
    hud_publish(&ui, f, shown_first, end, 0);
}

void pc_hud_menu(int kind, void* record, void* first, void* end)
{
    static pc_hud_fields rows[40] HUD_HOST, one[5] HUD_HOST;
    pc_hud_fields* f;
    int slots[5], nslots = 1, unk8 = (int)((char*)vs_scratch.frontOt - (char*)vs_scratch.depthOt);
    if (!record)
        return;
    if (site_empty(first, end))
        return;
    /* Only the screens the gate tours (MENU_TOURED_SCREENS): every other MAINMENU screen keeps the game's own
     * drawing (no element, no claim) until its tour is green (the Quick Manual crashed with Lua's rows). */
    unsigned screens = MENU_TOURED_SCREENS;
    if (kind == PC_HUD_MENU_CURSOR || kind == PC_HUD_MENU_BACKGROUND || kind == PC_HUD_MENU_ROW || kind == PC_HUD_MENU_COMMAND)
        screens |= COMMAND_LIST_SCREEN;
    if (kind == PC_HUD_MENU_ROW || kind == PC_HUD_MENU_COMMAND)
        screens |= CLOSING_LIST_SCREEN;
    unsigned screen = vs_battle_menuState.currentMenu & 0x3F;
    const int closing = screen == 0x3F && (kind == PC_HUD_MENU_ROW || kind == PC_HUD_MENU_COMMAND); /* (the list's last ticks as it leaves) */
    if (!closing && (screen > 31 || !(screens & (1u << screen))))
        return;
    /* The Items screen's own panels (piece 2): each on the screens whose tour covers it in every state (PANEL_SCREENS);
     * elsewhere the game draws it (items0.h / items1.h are MENUB's too; C48.c's panels are MENU4's, MENUC's, MENUD's). */
    if (kind >= PC_HUD_ITEMS_CATEGORY && kind < PC_HUD_KINDS
        && !(PANEL_SCREENS[kind - PC_HUD_ITEMS_CATEGORY] & (1u << (vs_battle_menuState.currentMenu & 0x3F))))
        return;
    /* BATTLE's hand (vs_battle_drawCursor) as menu_cursor: on the screens whose tours walk its menus only. */
    if (kind == PC_HUD_MENU_CURSOR && ((const pc_classic_menu_cursor*)record)->battle
        && !(BATTLE_CURSOR_SCREENS & (1u << (vs_battle_menuState.currentMenu & 0x3F))))
        return;
    if (kind == PC_HUD_STAT_PAGE) {
        static pc_hud_fields page HUD_HOST;
        const pc_classic_stat_page* p = record;
        typedef char pc_hud_stat_page_agrees[sizeof page.stat_page == sizeof *p ? 1 : -1];
        f = &page;
        *f = (pc_hud_fields) { 0 };
        f->key = f;
        memcpy(&f->stat_page, p, sizeof f->stat_page);
        f->x = p->x_offset + 16, f->y = 46, f->w = 160, f->h = 128;
        slots[0] = -12, slots[1] = -16;
        nslots = 2;
    } else if (kind == PC_HUD_EQUIP_STATS || kind == PC_HUD_DP_PP_BARS || kind == PC_HUD_GEM_SLOTS) {
        static pc_hud_fields panels[3] HUD_HOST;
        f = &panels[kind - PC_HUD_EQUIP_STATS];
        *f = (pc_hud_fields) { 0 };
        f->key = f;
        if (kind == PC_HUD_EQUIP_STATS) {
            const pc_classic_equip_stats* q = record;
            typedef char pc_hud_equip_agrees[sizeof f->equip == sizeof *q ? 1 : -1];
            memcpy(&f->equip, q, sizeof f->equip);
            f->x = (short)f->equip.position, f->y = f->equip.position >> 16, f->w = 72, f->h = 60;
            slots[0] = -24;
        } else if (kind == PC_HUD_DP_PP_BARS) {
            const pc_classic_dp_pp_bars* b = record;
            typedef char pc_hud_bars_agree[sizeof f->bars == sizeof *b ? 1 : -1];
            memcpy(&f->bars, b, sizeof f->bars);
            f->x = 10, f->y = f->bars.step * 8 - 8, f->w = 136, f->h = 16;
            slots[0] = -12;
        } else {
            f->gem_count = ((const pc_classic_gem_slots*)record)->count;
            f->x = 256, f->y = 32, f->w = 56, f->h = 16;
            slots[0] = unk8 + 4, slots[1] = unk8;
            nslots = 2;
        }
    } else if (kind == PC_HUD_ITEMS_CATEGORY || kind == PC_HUD_ITEMS_STATUS_BUTTON) {
        static pc_hud_fields items[2] HUD_HOST;
        f = &items[kind - PC_HUD_ITEMS_CATEGORY];
        *f = (pc_hud_fields) { 0 };
        f->key = f;
        if (kind == PC_HUD_ITEMS_CATEGORY) {
            const pc_classic_items_category* c = record;
            f->items_step = c->step, f->items_highlight = c->highlight, f->items_selected = c->selected;
            f->items_on_row = c->on_row, f->items_slot = c->slot;
            f->x = 32, f->y = c->step, f->w = 128, f->h = 16;
            slots[0] = c->slot, slots[1] = unk8;
            nslots = 2;
        } else {
            const pc_classic_items_status_button* b = record;
            f->items_step = b->row, f->items_highlight = b->state;
            f->x = 8 - b->row, f->y = 36, f->w = 96, f->h = 16;
            slots[0] = -12, slots[1] = unk8;
            nslots = 2;
        }
    } else if (kind >= PC_HUD_OK_MARK && kind <= PC_HUD_DISCARD_COUNT) { /* Setup's, Storage's and Loot's own */
        static pc_hud_fields own[PC_HUD_DISCARD_COUNT - PC_HUD_OK_MARK + 1] HUD_HOST;
        f = &own[kind - PC_HUD_OK_MARK];
        *f = (pc_hud_fields) { 0 };
        f->key = f;
        slots[0] = unk8, slots[1] = -12;
        nslots = 2;
        if (kind == PC_HUD_OK_MARK) {
            const pc_classic_ok_mark* o = record;
            typedef char pc_hud_ok_agrees[sizeof f->ok == sizeof *o ? 1 : -1];
            memcpy(&f->ok, o, sizeof f->ok);
            f->x = o->x, f->y = o->y, f->w = 16, f->h = 8;
            slots[0] = -12;
            nslots = 1;
        } else if (kind == PC_HUD_DISCARD_COUNT) {
            const pc_classic_discard_count* q = record;
            typedef char pc_hud_discard_agrees[sizeof f->discard == sizeof *q ? 1 : -1];
            memcpy(&f->discard, q, sizeof f->discard);
            f->x = q->x - 12, f->y = q->y, f->w = 18, f->h = 12;
            nslots = 1;
        } else if (kind == PC_HUD_STORAGE_BUTTONS) {
            const pc_classic_storage_buttons* b = record;
            typedef char pc_hud_storage_buttons_agree[sizeof f->storage_buttons == sizeof *b ? 1 : -1];
            memcpy(&f->storage_buttons, b, sizeof f->storage_buttons);
            f->x = b->x - 8, f->y = 36, f->w = 152, f->h = 28;
        } else if (kind == PC_HUD_STORAGE_COUNTS) {
            const pc_classic_storage_counts* c = record;
            typedef char pc_hud_storage_counts_agree[sizeof f->storage_counts == sizeof *c ? 1 : -1];
            memcpy(&f->storage_counts, c, sizeof f->storage_counts);
            f->x = c->layout ? 32 : c->x, f->y = c->layout ? 88 : 76, f->w = c->layout ? 224 : 136, f->h = 96;
            nslots = 1;
        } else {
            const pc_classic_loot_capacities* l = record;
            typedef char pc_hud_loot_agrees[sizeof f->loot == sizeof *l ? 1 : -1];
            memcpy(&f->loot, l, sizeof f->loot);
            f->x = l->x + 176, f->y = 12, f->w = 136, f->h = 128;
        }
    } else if (kind == PC_HUD_RENAME_GRID) { /* MENU8's rename grid */
        static pc_hud_fields grid HUD_HOST;
        const pc_classic_rename_grid* r = record;
        typedef char pc_hud_rename_agrees[sizeof grid.rename == sizeof *r ? 1 : -1];
        f = &grid;
        *f = (pc_hud_fields) { 0 };
        f->key = f;
        memcpy(&f->rename, r, sizeof f->rename);
        f->x = 0, f->y = 30, f->w = 320, f->h = 194;
        slots[0] = -4, slots[1] = -8, slots[2] = unk8, slots[3] = unk8 + 4;
        nslots = 4;
    } else if (kind == PC_HUD_RENAME_BOX) { /* a highlight box on it: the character's (10 wide), the name's pen */
        static pc_hud_fields boxes[2] HUD_HOST;
        const pc_classic_rename_box* b = record;
        typedef char pc_hud_rename_box_agrees[sizeof boxes[0].rename_box == sizeof *b ? 1 : -1];
        f = &boxes[b->w == 10 ? 0 : 1];
        *f = (pc_hud_fields) { 0 };
        f->key = f;
        memcpy(&f->rename_box, b, sizeof f->rename_box);
        f->x = b->x, f->y = b->y, f->w = b->w, f->h = b->h;
        slots[0] = unk8;
        nslots = 1;
    } else if (kind == PC_HUD_OPTION_VALUE) { /* our Option pages' value column (classic_options.c) */
        static pc_hud_fields values[16] HUD_HOST;
        const pc_classic_option_value* v = record;
        f = &values[v->row % 16];
        *f = (pc_hud_fields) { 0 };
        f->key = (const void*)(values + v->row % 16);
        f->opt_row = v->row, f->opt_kind = v->kind, f->opt_enabled = v->enabled, f->opt_focused = v->focused;
        f->opt_index = v->index, f->opt_right = v->right, f->opt_lit = v->lit, f->opt_other = v->other;
        f->opt_gap = v->gap, f->opt_bar_colour = v->bar_colour, f->opt_bar_width = v->bar_width, f->opt_fill = v->fill;
        f->opt_link = v->link, f->opt_upper = v->upper, f->opt_window_x = v->window_x, f->opt_edge = v->edge;
        f->call_x = v->x, f->call_y = v->y;
        f->x = v->x, f->y = v->y, f->w = v->right - v->x, f->h = 12;
        append(f->opt_value, f->opt_value + sizeof f->opt_value, v->value ? v->value : "");
        append(f->opt_on, f->opt_on + sizeof f->opt_on, v->on ? v->on : "");
        append(f->opt_off, f->opt_off + sizeof f->opt_off, v->off ? v->off : "");
        append(f->opt_label, f->opt_label + sizeof f->opt_label, v->label ? v->label : "");
        slots[0] = unk8 - 4, slots[1] = unk8 + 8;
        nslots = 2;
    } else if (kind == PC_HUD_MENU_ROW) {
        const pc_classic_menu_row* row = record;
        f = &rows[row->id % 40];
        *f = (pc_hud_fields) { 0 };
        f->key = row->row;
        f->menu_id = row->id;
        f->menu_scroll = row->scroll, f->menu_first = row->first, f->menu_slots = row->slots;
        memcpy(f->menu_item, row->item, sizeof f->menu_item);
        memcpy(menu_row_item, row->item, sizeof menu_row_item);
        {
            const vs_battle_menuItem_t* item = (const vs_battle_menuItem_t*)row->item;
            f->x = item->x, f->y = item->y, f->w = item->w, f->h = 12;
            f->call_x = item->x, f->call_y = item->y;
        }
        slots[0] = unk8 - 4, slots[1] = unk8, slots[2] = unk8 + 4, slots[3] = unk8 + 8, slots[4] = unk8 + 12;
        nslots = 5;
    } else {
        f = &one[kind - PC_HUD_MENU_BACKGROUND];
        *f = (pc_hud_fields) { 0 };
        f->key = f;
        slots[0] = unk8;
        if (kind == PC_HUD_MENU_BACKGROUND) {
            const pc_classic_menu_background* b = record;
            f->menu_fade = b->fade, f->menu_brightness = b->brightness, f->menu_slot = b->slot * 4;
            f->menu_frame = b->frame, f->menu_dim = b->dim, f->menu_open = b->open;
            slots[0] = element_slot = b->slot * 4;
        } else if (kind == PC_HUD_MENU_COMMAND) {
            const pc_classic_menu_command* c = record;
            f->menu_action = c->action, f->call_y = c->y;
        } else if (kind == PC_HUD_MENU_CURSOR) {
            const pc_classic_menu_cursor* c = record;
            f->menu_step = c->step, f->menu_color = c->color;
            f->call_x = (short)c->xy, f->call_y = c->xy >> 16;
        } else {
            const pc_classic_menu_tabs* t = record;
            f->menu_mode = t->mode, f->menu_step = t->step, f->menu_lit = t->lit;
        }
    }
    f->kind = kind;
    f->anchor = PC_HUD_ANCHOR_GAME;
    append(f->text, f->text + sizeof f->text, pc_classic_kind_name(kind));
    classic_finish(kind, f, first, end, slots, nslots, 0);
    if (kind == PC_HUD_STAT_PAGE || kind == PC_HUD_EQUIP_STATS || kind == PC_HUD_DP_PP_BARS) {
        /* (the status view's windows: the stat page slides by its x offset, the equipment's stats by its place, the gauges by their step) */
        const int now[2] = { (int)f->x, (int)f->y };
        int before[2];
        if (hud_state(kind, f, now, 2, before) && (before[0] != now[0] || before[1] != now[1]))
            publish_window(kind, f, shown_first, shown_end, (float)(before[0] - now[0]), (float)(before[1] - now[1]));
    }
    if (kind == PC_HUD_ITEMS_CATEGORY || kind == PC_HUD_ITEMS_STATUS_BUTTON)
        publish_items_panel(kind, f);
    if (kind == PC_HUD_OK_MARK && f->ok.level >= 0 && f->ok.level <= 255) /* (Setup's or Storage's: the screens it is claimed on) */
        pc_frame_screen_art(shown_first, shown_end, screen == 13 ? PC_UI_ART_WORKSHOP_OK : PC_UI_ART_CONTAINER_OK, f->ok.level, 0, 0);
    if (kind == PC_HUD_STORAGE_BUTTONS || (kind == PC_HUD_STORAGE_COUNTS && f->storage_counts.layout == 0)) { /* (in from the left) */
        static const int left[2] = { -144, 0 };
        publish_slide(kind, f, shown_first, shown_end, (int)f->x, 0, left);
    }
    if (kind == PC_HUD_LOOT_CAPACITIES) { /* (in from the right) */
        static const int right[2] = { 320, 0 };
        publish_slide(kind, f, shown_first, shown_end, (int)f->x, 0, right);
    }
    if (kind == PC_HUD_RENAME_GRID) { /* (the grid comes in from the right as the commands come in from the left: x_offset each way) */
        const int now = f->rename.x_offset;
        int before;
        if (hud_state(kind, f, &now, 1, &before) && before != now)
            publish_window_sides(PC_UI_WINDOW, f, shown_first, shown_end, (float)(before - now), 0, 1);
    }
    if (kind == PC_HUD_RENAME_BOX) /* (the character's box from cell to cell, the name's pen from letter to letter) */
        publish_slide(PC_UI_WINDOW, f, shown_first, shown_end, (int)f->x, (int)f->y, NULL);
}

/* MENUF's screens (3B8.c's PC_CLASSIC around _execMenu, currentMenu 15 only; and ENDING's MISSION COMPLETE screen, D4.c's
 * range around the same leaves: screen PC_CLASSIC_MENUF_ENDING): one element a frame, its record the
 * leaves' calls (pc_classic_menuf: copied out of the save state's sections for the Lua side, classic_parity.c). The
 * sprites, draw areas and the prompt's sprite link into vs_scratch.depthOt - 28, the prompt's words into unk8. A frame
 * with more calls than the record holds is the game's. */
void pc_hud_menuf(void* record, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    const pc_classic_menuf* m = record;
    int slots[2], unk8 = (int)((char*)vs_scratch.frontOt - (char*)vs_scratch.depthOt), items_first, items_end;
    pc_classic_site_items(&items_first, &items_end);
    if (!m || (first == end && items_first == items_end)
        || ((vs_battle_menuState.currentMenu & 0x3F) != 15 && m->screen != PC_CLASSIC_MENUF_ENDING) || m->count < 0
        || m->count > PC_CLASSIC_MENUF_CALLS)
        return;
    memcpy(pc_classic_menuf_calls(), m, sizeof *m);
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_MENUF;
    f.key = &f;
    f.menuf.screen = m->screen, f.menuf.count = m->count;
    memcpy(f.menuf.prompt, m->prompt, sizeof f.menuf.prompt);
    f.x = 0, f.y = 0, f.w = 320, f.h = 240;
    f.anchor = PC_HUD_ANCHOR_GAME;
    append(f.text, f.text + sizeof f.text, "menuf");
    slots[0] = -28, slots[1] = unk8;
    classic_finish(PC_HUD_MENUF, &f, first, end, slots, 2, 0);
}

extern int pc_ui_shapes_publish(int site, int first, int end, int place, int jumped, int near_px) __attribute__((weak)); /* ui_shapes.c */
/* The look's limits (hud.h pc_hud_shape_limits): the Map's rooms' and the minimap's, as the claims' draws last gave them. */
static int map_limits[4] HUD_HOST = { -1, -1, -1, -1 }, minimap_limits[4] HUD_HOST = { -1, -1, -1, -1 };
void pc_hud_shape_limits(int kind, const int limits[4])
{
    if (kind == PC_HUD_MAP_ROOMS || kind == PC_HUD_MINIMAP)
        memcpy(kind == PC_HUD_MAP_ROOMS ? map_limits : minimap_limits, limits, sizeof map_limits);
}
static int past(int step, int limit) { return limit >= 0 && (step > limit || step < -limit); }
/* The map's rooms (hud.h PC_HUD_MAP_ROOMS; MENU5 4D8.c _renderMap's room loop, drawn as items): one element, its record the camera
 * the rooms were projected from (yaw, pitch, distance, the screen pan, the epoch). The claim draws them again by d.map_rooms (the game's own
 * draw from that camera). */
void pc_hud_map_rooms(void* record, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    const pc_classic_map_rooms* m = record;
    if (!m || site_empty(first, end))
        return;
    typedef char pc_hud_map_rooms_agrees[sizeof f.map_rooms == sizeof *m ? 1 : -1];
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_MAP_ROOMS;
    f.key = &f;
    memcpy(&f.map_rooms, m, sizeof f.map_rooms);
    f.x = 0, f.y = 0, f.w = 320, f.h = 240;
    f.anchor = PC_HUD_ANCHOR_GAME;
    append(f.text, f.text + sizeof f.text, "map rooms");
    classic_finish(PC_HUD_MAP_ROOMS, &f, first, end, NULL, 0, 0);
    /* (drawn at the display's rate: the rooms as shapes, each image's on the line from the frame before's; a snap to a room or the scale, or a
     * step of the camera past the look's limits, has none between) */
    static pc_classic_map_rooms was HUD_HOST;
    const int* l = map_limits;
    const int jumped = m->epoch != was.epoch || past(((m->yaw - was.yaw + 2048) & 4095) - 2048, l[0]) || past(m->pitch - was.pitch, l[0])
        || past(m->distance - was.distance, l[1]) || past(m->gx - was.gx, l[2]) || past(m->gy - was.gy, l[2]);
    was = *m;
    if (hud_publishing() && pc_ui_shapes_publish)
        pc_ui_shapes_publish(PC_CLASSIC_SITE_MAP_ROOMS, shown_first, shown_end, 0, jumped, l[3]);
}

/* The field's area map (hud.h PC_HUD_MINIMAP; 146C.c vs_field_drawRoomScene, the rooms of the corner map, drawn as items placed at the ordering table's slots 4 and 5): one
 * element, its record the yaw it was drawn from and how far it has slid in. The claim draws it again by d.minimap (the game's own draw from a yaw) at the tick's own yaw;
 * the images between two ticks draw its shapes between theirs (ui_shapes.c). Its frame (the box) and drawing areas are the game's and stay the game's. */
void pc_hud_minimap(void* record, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    const pc_classic_minimap* m = record;
    static const int slots[2] = { 16, 20 }; /* (bytes from vs_scratch.depthOt: the markers' slot 4, the shapes' slot 5) */
    if (!m || site_empty(first, end))
        return;
    typedef char pc_hud_minimap_agrees[sizeof f.minimap == sizeof *m ? 1 : -1];
    /* A map that has not turned or slid since the game frame before: its draw is made here, the one command the claim's draw would give (the same packets, items
     * and memory as the claim's, whatever the host has seen before: a resumed state draws it by Lua once and the same), and no Lua runs. A frame that changes is
     * drawn by the claim. */
    static pc_hud_classic_cmd cmd HUD_HOST;
    static int have HUD_HOST, last_yaw HUD_HOST, last_slide HUD_HOST, turn_from HUD_HOST, slide_from HUD_HOST;
    static unsigned last_vsync HUD_HOST;
    unsigned now = pc_vsync_count ? pc_vsync_count() : 0;
    int same = have && now - last_vsync <= 6 && m->yaw == last_yaw && m->slide == last_slide;
    have = 1, last_yaw = m->yaw, last_slide = m->slide, last_vsync = now;
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_MINIMAP;
    f.key = &f;
    memcpy(&f.minimap, m, sizeof f.minimap);
    f.x = 0, f.y = 0, f.w = 320, f.h = 240;
    f.anchor = PC_HUD_ANCHOR_GAME;
    append(f.text, f.text + sizeof f.text, "minimap");
    if (same) {
        cmd = (pc_hud_classic_cmd) { 0 };
        cmd.type = PC_HUD_CMD_MINIMAP, cmd.a = m->yaw, cmd.b = m->slide, cmd.alpha = 1, cmd.layer = PC_HUD_LAYER_KIND, cmd.edge = -1;
        native_cmd = &cmd;
    }
    classic_finish(PC_HUD_MINIMAP, &f, first, end, slots, 2, 0);
    native_cmd = NULL;
    /* (drawn at the display's rate: the rooms as shapes held to the right edge, each image's on the line from the frame before's as the view
     * turns; a slide in or out, whose box steps with the game, or a cut of the camera has none between) */
    const int turn = ((m->yaw - turn_from + 2048) & 4095) - 2048;
    const int jumped = m->slide != slide_from || past(turn, minimap_limits[0]);
    turn_from = m->yaw, slide_from = m->slide;
    if (hud_publishing() && pc_ui_shapes_publish)
        pc_ui_shapes_publish(PC_CLASSIC_SITE_MINIMAP, shown_first, shown_end, PC_HUD_ANCHOR_RIGHT + 1, jumped, minimap_limits[3]);
}

/* The field's area map by the game's own draw (scene_submit.zig) from a yaw and a slide, into the items being made: a phase list's into the menu shadow's table
 * (the shapes' slot 5 and the markers' slot 4 are its words), as a menu row's are. */
void pc_field_minimap_draw(int yaw, int slide);
static void minimap_packets(const pc_hud_classic_cmd* c, int shadowed)
{
    char** base = &vs_scratch.depthOt;
    char* table = *base;
    if (shadowed) {
        *base = (char*)menu_shadow;
        menu_shadowed = 1;
    }
    pc_field_minimap_draw(c->a, c->b);
    *base = table;
}

/* A menu row by the game's own emit on a copy of the row just recorded (x, y, w as the command sets them). */
void pc_mainmenu_render_row(vs_battle_menuItem_t* copy); /* 58EC.c */
/* The map's rooms by MENU5's own draw (4D8.c) from a camera the command gives, into the items being made. */
void pc_menu5_map_rooms(int yaw, int pitch, int distance, int gx, int gy);
int vs_encode(const char* utf8, unsigned char* out, int cap, int* bad); /* (the menu charset) */
/* The information box's words by the game's own routine (58EC.c vs_mainmenu_setInformationMessage: 96 glyph bytes, 0xE8 a new line, 0xE7 the end),
 * set when they change (the box types them out again for each set). */
void vs_mainmenu_setInformationMessage(char* message);
static void information_message(const pc_hud_classic_cmd* c)
{
    static unsigned char last[96] HUD_HOST;
    static unsigned seen HUD_HOST;
    unsigned char glyphs[96], line[100];
    char utf8[100];
    int len = c->length < (int)sizeof utf8 - 1 ? c->length : (int)sizeof utf8 - 1, n = 0, at = 0;
    memcpy(utf8, c->text, (size_t)len);
    utf8[len] = 0;
    memset(glyphs, 0xE7, sizeof glyphs);
    for (char* part = utf8; at < 94 && part; ) {
        char* next = strchr(part, '\n');
        if (next)
            *next = 0;
        n = vs_encode(part, line, sizeof line, NULL) - 1;
        for (int i = 0; i < n && at < 94; ++i)
            glyphs[at++] = line[i];
        part = next ? next + 1 : NULL;
        if (part && at < 94)
            glyphs[at++] = 0xE8;
    }
    /* (the box is set again when this call was not made in the last frames: the game's own words, or none, were there meanwhile) */
    unsigned now = pc_vsync_count ? pc_vsync_count() : 0;
    int fresh = now - seen > 2;
    seen = now;
    if (!fresh && memcmp(glyphs, last, sizeof last) == 0)
        return;
    memcpy(last, glyphs, sizeof last);
    vs_mainmenu_setInformationMessage((char*)glyphs);
}

static void menu_row_packets(const pc_hud_classic_cmd* c, int shadowed)
{
    vs_battle_menuItem_t item;
    void* slot = vs_scratch.frontOt;
    if (c->type == PC_HUD_CMD_MENU_ITEM) { /* d.menu_item: a row made from the fields (idle: its place is where it is drawn) */
        unsigned char glyphs[100];
        int n = 0;
        memset(&item, 0, sizeof item);
        if (c->text) {
            char utf8[100];
            int len = c->length < (int)sizeof utf8 - 1 ? c->length : (int)sizeof utf8 - 1;
            memcpy(utf8, c->text, (size_t)len);
            utf8[len] = 0;
            n = vs_encode(utf8, glyphs, sizeof glyphs, NULL) - 1; /* (without its 0xE7) */
            n = n < 0 ? 0 : n < (int)sizeof item.text - 1 ? n : (int)sizeof item.text - 1;
        }
        item.state = menuItemStateIdle;
        item.x = (short)c->x, item.y = (short)c->y, item.w = (u_char)c->w, item.backgroundWidth = (u_char)c->h;
        item.targetPosition0 = (short)c->x;
        item.rowIcon = (u_char)c->a, item.material = (u_char)(c->a >> 8), item.selected = (u_char)(c->a >> 16),
        item.gradientState = (u_char)(c->a >> 24);
        item.fontColor = (u_char)c->b, item.invertGradient = (u_char)(c->b >> 8), item.isScrollable = (u_char)(c->b >> 16),
        item.outsetIcon = (u_char)(c->b >> 24);
        item.count = (u_short)c->c, item.max = (u_short)c->d;
        item.unselectable = (u_char)c->color; /* (the dim words of an unavailable row: 58EC.c's glyph CLUT) */
        memcpy(item.text, glyphs, (size_t)n);
        item.text[n] = 0xFF; /* (a menu row's text ends in 0xFF) */
    } else {
        memcpy(&item, menu_row_item, sizeof item);
        if (c->a & 1)
            item.x = (short)c->x;
        if (c->a & 2)
            item.y = (short)c->y;
        if (c->a & 4)
            item.w = (u_char)c->w;
    }
    if (shadowed) {
        vs_scratch.frontOt = &menu_shadow[2];
        menu_shadowed = 1;
    }
    pc_mainmenu_render_row(&item);
    vs_scratch.frontOt = slot;
}

/* Our Option pages' value text and gauge by classic_options.c's own draws (the labels' slot: vs_scratch.frontOt + 8,
 * its glyphs at - 4), into the menu shadow for the parity gate. */
int pc_options_text_draw(const char* utf8, int upper, int room, int x, int y, int c); /* classic_options.c */
void pc_options_bar_draw(int colour, int fill, int x, int y);
static void option_packets(const pc_hud_classic_cmd* c, int shadowed)
{
    char text[128];
    void* slot = vs_scratch.frontOt;
    int n = c->length < (int)sizeof text - 1 ? c->length : (int)sizeof text - 1;
    if (shadowed) {
        vs_scratch.frontOt = &menu_shadow[2];
        menu_shadowed = 1;
    }
    if (c->type == PC_HUD_CMD_OPTION_BAR) {
        pc_options_bar_draw(c->a, c->b, c->x, c->y);
    } else {
        memcpy(text, c->text ? c->text : "", (size_t)n);
        text[n] = 0;
        pc_options_text_draw(text, c->a, c->w, c->x, c->y, (int)c->color);
    }
    vs_scratch.frontOt = slot;
}

int vs_mainMenu_renderIntColor(int value, int xy, int color, u_long* before); /* MAINMENU 58EC.c (d.menu_int) */
/* A button's window as MAINMENU's vs_mainmenu_renderButtonBackground builds it (58EC.c; its own copy: the game's
 * links at vs_scratch.depthOt - 12 always): h lines, each a draw mode (dithered), a shaded line (64, 56, 32 at x to
 * 16, 16, 8 at x + w - i) and a draw mode (semi-transparent, half), into ot. */
static void button_background_packets(u_long* ot, int x, int y, int w, int h)
{
    int i;
    for (i = 0; i < h; ++i) {
        /* a draw item: the shaded line drawn in the dithered mode, the semi-transparent half mode left set after it, placed at
         * `ot` by a marker (a frame of items alone: by its depth) */
        u_long* mark = packet_cursor();
        int first = pc_frame_count();
        pc_item* it = pc_frame_add(PC_ITEM_LINE, emit_depth);
        if (!it)
            return;
        it->flags = PC_ITEM_SHADED | PC_ITEM_AFTER;
        it->mode = (unsigned short)(vs_getTpage(0, 0, 0, 0, ditheringOn) & 0x3fff);
        it->after = (unsigned short)(vs_getTpage(0, 0, clut4Bit, semiTransparencyHalf, ditheringOff) & 0x3fff);
        it->x[0] = (short)x, it->y[0] = (short)(y + i), it->x[1] = (short)((x + w) - i), it->y[1] = (short)(y + i);
        it->rgb[0][0] = 64, it->rgb[0][1] = 56, it->rgb[0][2] = 32;
        it->rgb[1][0] = 16, it->rgb[1][1] = 16, it->rgb[1][2] = 8;
        packet_cursor_set(emit_placed ? (u_long*)pc_frame_place(first, pc_frame_count() - first, (unsigned*)ot, (unsigned*)mark) : mark);
    }
}

/* A text box's text (_printVariableWidthFont): the glyphs it set this frame (recorded as it set them); the box. */
void pc_hud_box_text(void* record, int id, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    static char keys[8];
    text_recording = 0;
    if (!record || site_empty(first, end) || id < 0 || id > 7)
        return; /* (nothing set: no glyph yet, spaces only) */
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_BOX_TEXT;
    f.key = &keys[id];
    f.box_id = id;
    f.value = text_glyph_count;
    f.anchor = PC_HUD_ANCHOR_CENTRE;
    append(f.text, f.text + sizeof f.text, "text");
    text_box_id = id;
    classic_finish(PC_HUD_BOX_TEXT, &f, first, end, NULL, 0, 0);
}

/* A text box's band (vs_menu_drawInformationBoxBackdrop): the box as the routine reads it (which edge, how far it has grown, its lines,
 * whether it has settled and its icon), copied after the call (the routine changes nothing of it). */
void pc_hud_text_band(void* record, int id, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    static char keys[8];
    const vs_battle_textBox* box = record;
    if (!box || site_empty(first, end) || id < 0 || id > 7)
        return;
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_TEXT_BAND;
    f.key = &keys[id];
    f.box_id = id;
    f.band_top = box->y == 0, f.band_edge = box->frameHeight, f.band_lines = box->lineCount;
    f.band_settled = box->state == box->animationDuration + 1, f.band_icon = box->flags.information.headerIcon;
    f.x = 160, f.y = f.band_top ? f.band_edge * 0.5f : 240 - f.band_edge * 0.5f;
    f.w = 320, f.h = (float)f.band_edge;
    f.anchor = PC_HUD_ANCHOR_CENTRE;
    append(f.text, f.text + sizeof f.text, "band");
    classic_finish(PC_HUD_TEXT_BAND, &f, first, end, NULL, 0, 0);
}

/* A text box's frame (vs_menu_drawTextBoxFrame): the box as the routine reads it (its place and size this frame, the
 * shape, the flip, the tail), copied after the call (the routine changes nothing of it). */
void pc_hud_text_frame(void* record, int id, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    static char keys[8];
    const vs_battle_textBox* box = record;
    if (!box || site_empty(first, end) || id < 0 || id > 7)
        return;
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_TEXT_FRAME;
    f.key = &keys[id];
    f.box_id = id;
    f.box_x = box->frameX, f.box_y = box->frameY, f.box_w = box->frameWidth, f.box_h = box->frameHeight;
    f.box_shape = box->flags.frame.frameShape, f.box_flip = box->flags.frame.alignment, f.box_tail = box->flags.frame.framePart;
    f.x = (float)f.box_x + f.box_w * 0.5f, f.y = (float)f.box_y + f.box_h * 0.5f;
    f.w = (float)f.box_w, f.h = (float)f.box_h;
    f.anchor = PC_HUD_ANCHOR_CENTRE;
    append(f.text, f.text + sizeof f.text, "frame");
    classic_finish(PC_HUD_TEXT_FRAME, &f, first, end, NULL, 0, 0);
}

/* What vs_battle_drawActorMarker (2842C.c) decided, as it decides it, for the classic layer; vs_battle_drawActorMarkers's port reads it
 * too. A host definition: the game's units only declare it. */
pc_classic_emote pc_emote_record;
/* An emote over an actor: what vs_battle_drawActorMarker decided (pc_classic_emote, set as it decided it), the slot it
 * linked into (the balloon and its marks: its depth, unk4 + z words; the off-screen arrow -16; a far actor's
 * sprite 0). One element per actor. */
void pc_hud_emote(void* record, int actor, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    static char keys[16];
    const pc_classic_emote* emote = record;
    int slot;
    if (!emote || !emote->draw || site_empty(first, end) || actor < 0 || actor >= 16)
        return;
    if (emote->draw == 3)
        return; /* a far actor's sprite stays the game's: no scene the gate plays shows one (vs_field_gimmickSubtype) */
    slot = emote->draw == 1 ? emote->z * 4 : emote->draw == 2 ? -16 : 0;
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_EMOTE;
    f.key = &keys[actor];
    f.emote_draw = emote->draw;
    f.emote_kind = emote->kind;
    f.emote_side = emote->side;
    f.emote_z = emote->z;
    f.emote_direction = emote->direction;
    f.emote_frame = emote->frame;
    f.call_x = emote->x, f.call_y = emote->y;
    f.x = (float)emote->x, f.y = (float)emote->y;
    f.value = actor;
    append(f.text, f.text + sizeof f.text, emote->draw == 1 ? "balloon" : emote->draw == 2 ? "arrow" : "far");
    f.anchor = PC_HUD_ANCHOR_CENTRE;
    element_slot = slot;
    classic_finish(PC_HUD_EMOTE, &f, first, end, &slot, 1, 0);
    /* (the balloon hangs from the actor's projected point: from where it was at the game frame before; the arrow at the screen's edge holds) */
    const int now[3] = { emote->x, emote->y, emote->draw }, *was = now;
    int before[3];
    if (hud_state(PC_HUD_EMOTE, f.key, now, 3, before) && before[2] == 1 && emote->draw == 1)
        was = before;
    if (emote->draw == 1)
        publish_hud_moved(PC_HUD_EMOTE, f.key, shown_first, shown_end, (float)(was[0] - emote->x), (float)(was[1] - emote->y), 0, 0);
}

/* The time attack's timer: the string _renderTimer composed (its digits the game's: 59:59:99 at most) and
 * the call's place. */
void pc_hud_timer(void* record, int x, int y, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    static const int slots[] = { -4 };
    const char* text = record;
    int i;
    if (!text || site_empty(first, end))
        return;
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_TIMER;
    f.key = &f;
    for (i = 0; i < PC_HUD_TEXT - 1 && text[i]; ++i)
        f.text[i] = text[i];
    f.text[i] = 0;
    if (i >= 8) /* (mm:ss:hh) */
        f.minutes = (text[0] - '0') * 10 + text[1] - '0', f.seconds = (text[3] - '0') * 10 + text[4] - '0',
        f.hundredths = (text[6] - '0') * 10 + text[7] - '0';
    f.call_x = x, f.call_y = y;
    f.x = (float)x, f.y = (float)y;
    f.rgb = 0xFFFFFF;
    f.anchor = PC_HUD_ANCHOR_CENTRE;
    classic_finish(PC_HUD_TIMER, &f, first, end, slots, 1, 0);
}

void pc_hud_battle_mode(void* record, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    static const int slots[] = { -12 };
    const pc_classic_battle_mode* notice = record;
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_BATTLE_MODE;
    f.key = &f;
    f.battle_step = notice->step;
    f.battle_pulse = notice->pulse;
    f.slide = notice->slide;
    f.anchor = PC_HUD_ANCHOR_RIGHT;
    if (classic_finish(PC_HUD_BATTLE_MODE, &f, first, end, slots, 1, 2) == 1)
        return;
    /* As text at the display's rate: lowered three pixels a step as it comes in (0xEC, step * 3 - 4), raised with the HUD's slide, its
     * pulse a colour ramp. */
    int now = notice->step * 3 - 4 - (notice->slide >> 16), before;
    const int had = hud_state(PC_HUD_BATTLE_MODE, &f, &now, 1, &before);
    publish_hud_text(PC_HUD_BATTLE_MODE, &f, shown_first, shown_end, 0, had ? (float)(before - now) : 0, 1, BATTLE_MODE_WORDS, 0, NULL);
}

/* The status carousel (5BF94.c vs_battle_drawSlidingStatusIcon, func_800C9CB4): two windows of a cell each (x 160 and 176, 16 wide) that
 * the icons slide through leftwards, two pixels a game frame (`offset`: -8 at rest, down to -14, then 0 with the icons a place on, back
 * to -8); its count (the dots or strip) slides with the HUD (`slide`, packed y). Each icon's cell (and a buff's stat glyph) is published
 * whole under its window's cut, moved from where the offset had it at the game frame before; the count's cells by the HUD's slide. */
enum { STATUS_WINDOW_X = 160, STATUS_WINDOW_W = 16 };
static void publish_status_icons(const pc_classic_status_icons* icons)
{
    static pc_ui_record ui HUD_HOST;
    static const char key;
    const int now[4] = { icons->offset, icons->slide, icons->current, icons->count };
    int before[4], end = shown_end;
    if (!hud_state(PC_HUD_STATUS_ICONS, &key, now, 4, before) || !hud_publishing() || shown_first >= shown_end)
        return;
    memset(&ui, 0, sizeof ui);
    ui.kind = PC_HUD_STATUS_ICONS;
    if (!hud_cells(shown_first, &end, 0, &ui.hud))
        return;
    /* (the icons a place on: the offset wrapped from -14 to 0; in this frame's places the icons were then a cell to the right) */
    int from = before[0];
    if (icons->offset > from && before[2] != icons->current)
        from += STATUS_WINDOW_W;
    const float dx = icons->offset == before[0] && before[2] == icons->current ? 0.0f : (float)(from - icons->offset);
    const float dy = -(float)((before[1] >> 16) - (icons->slide >> 16));
    for (int i = 0; i < ui.hud.count; ++i) {
        pc_ui_cell* c = &ui.hud.cell[i];
        if (c->untextured || c->h < 8) { /* (the count) */
            ui.hud.lift[i][1] = dy;
            continue;
        }
        const int x = (int)c->x, window = x < STATUS_WINDOW_X + STATUS_WINDOW_W ? STATUS_WINDOW_X : STATUS_WINDOW_X + STATUS_WINDOW_W;
        const int full = c->h >= STATUS_WINDOW_W ? STATUS_WINDOW_W : (int)c->h, w = (int)c->w;
        const int cut = x == window && w < full ? full - w : 0; /* (cut on the left: the window's edge holds its right part) */
        ui.hud.whole[i][0] = (short)(x - cut), ui.hud.whole[i][1] = (short)full, ui.hud.whole[i][2] = (short)(c->u - cut);
        ui.hud.clip[i][0] = (short)window, ui.hud.clip[i][1] = (short)(window + STATUS_WINDOW_W);
        ui.hud.lift[i][0] = dx;
    }
    hud_publish(&ui, &key, shown_first, end, 0);
}

/* A copy of the carousel's already-stepped inputs: no writes or decisions here. */
void pc_hud_status_icons(void* record, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    static const int slots[] = { -4, -8 };
    const pc_classic_status_icons* icons = record;
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_STATUS_ICONS;
    f.key = &f;
    f.icon_previous = icons->previous;
    f.icon_current = icons->current;
    f.icon_next = icons->next;
    f.icon_count = icons->count;
    f.icon_selected = icons->selected;
    f.icon_offset = icons->offset;
    f.slide = icons->slide;
    f.anchor = PC_HUD_ANCHOR_LEFT;
    classic_finish(PC_HUD_STATUS_ICONS, &f, first, end, slots, 2, 1);
    publish_status_icons(icons);
}

/* The figure as Ashley's model (hud_figure.c; hud_figure model, Vulkan): the five limb sprites' items (what the game, or the classic claim, drew) are taken by
 * a record the presenter draws in their place, at their order in the frame. The box is the sprites' own (the game's tables: place and size of each). */
extern u_int vs_battle_limbStatusColors[]; /* 5BF94.c */
extern int vs_battle_limbDisplaySpriteOffsets[], vs_battle_limbDisplaySpriteSizes[];
extern int pc_hud_figure_native(void);
extern void pc_hud_figure_prepare(void);
extern void pc_hud_figure_game_colors(const unsigned* words, int count);
static void publish_figure(const pc_hud_fields* f)
{
    if (!pc_hud_figure_native() || !pc_frame_ui_add || pc_classic_parity_on() || pc_classic_capturing()
        || (pc_photo_hide_hud && pc_photo_hide_hud()) || shown_end <= shown_first)
        return;
    int x0 = 1 << 30, y0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30);
    for (int i = 0; i < 5; ++i) {
        const int j = i + (f->stance & 1) * 5;
        const int at = 0xB80008 + vs_battle_limbDisplaySpriteOffsets[j], size = vs_battle_limbDisplaySpriteSizes[j];
        const int x = (short)at, y = at >> 16, w = (short)size, h = size >> 16;
        x0 = x < x0 ? x : x0, y0 = y < y0 ? y : y0, x1 = x + w > x1 ? x + w : x1, y1 = y + h > y1 ? y + h : y1;
    }
    pc_hud_figure_game_colors(vs_battle_limbStatusColors, 5);
    pc_hud_figure_prepare();
    pc_ui_record ui = { .kind = PC_HUD_FIGURE };
    for (int i = 0; i < 5; ++i)
        ui.figure.status[i] = (unsigned char)f->limb_status[i];
    ui.figure.stance = (unsigned char)f->stance;
    ui.figure.x = (short)x0, ui.figure.y = (short)y0, ui.figure.w = (short)(x1 - x0), ui.figure.h = (short)(y1 - y0);
    pc_frame_ui_add(&ui, shown_first, shown_end);
}

/* The figure's visibility and limb-condition decisions stay in the game. */
void pc_hud_figure(void* record, int stance, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST;
    static const int slots[] = { -4 };
    vs_battle_actor2* actor = record;
    if (!actor || site_empty(first, end))
        return;
    f = (pc_hud_fields) { 0 };
    f.kind = PC_HUD_FIGURE;
    f.key = &f;
    f.stance = stance;
    for (int i = 0; i < 5; ++i)
        f.limb_status[i] = vs_battle_getLimbStatus(&actor->limbs[i]);
    f.anchor = PC_HUD_ANCHOR_LEFT;
    classic_finish(PC_HUD_FIGURE, &f, first, end, slots, 1, 1);
    publish_figure(&f);
}

/* ---- the label over an actor: where in the world the label loop placed it ----
 * A damage number or MISS is placed over an actor by the label loop (vs_battle_updateAndDrawFloatingLabels.zig: the actor's point projected, clamped to the screen); its
 * element's phase lists (classic_phases) follow the actor through the 3D in-between from that point (present_path.h). The loop reports the point
 * for the label whose draw follows (host copy, nothing is written to the game); the label's record keeps it with its other fields. */
static int world_on HUD_HOST;
static short world_at[3] HUD_HOST, label_spread[3] HUD_HOST;
static int label_actor HUD_HOST;
void pc_hud_label_world(int on, int actor, int x, int y, int z, int dx, int dy, int dz)
{
    world_on = on;
    label_actor = actor;
    label_spread[0] = (short)dx, label_spread[1] = (short)dy, label_spread[2] = (short)dz;
    world_at[0] = (short)x, world_at[1] = (short)y, world_at[2] = (short)z;
}
static void label_world(pc_hud_fields* f, int x, int y)
{
    int clamped = x <= 32 || x >= 288 || y <= 48 || y >= 208; /* (the loop's clamps: the label is not where the world point says) */
    f->has_world = world_on && !clamped;
    memcpy(f->world, world_at, sizeof f->world);
}

/* Store per-tick UI data with the frame being built. The renderer's
 * switches choose which layer supplies pixels, so the saved tick's
 * drawing state is identical with either setting. */
static int publish_native_ui(const pc_hud_fields* f, int first, int end)
{
    if (!pc_frame_ui_add || pc_classic_parity_on() || pc_classic_capturing()
        || (pc_photo_hide_hud && pc_photo_hide_hud()))
        return 0;
    pc_ui_record ui = { .kind = f->kind };
    switch (f->kind) {
    case PC_HUD_GAUGES:
        ui.gauges = (pc_ui_gauges) { f->hp, f->max_hp, f->mp, f->max_mp, f->risk, f->slide };
        return pc_frame_ui_add(&ui, first, end);
    case PC_HUD_ACTOR_WORD:
        ui.word = (pc_ui_actor_word) { f->word_miss, f->word_label, f->word_lowered, f->age, f->call_x, f->call_y };
        break;
    case PC_HUD_DAMAGE:
        if (!&pc_hw_active || !pc_hw_active)
            return 0;
        ui.damage = (pc_ui_damage) { f->value, f->age, f->sign, f->pool, f->stat, f->call_x, f->call_y };
        break;
    default:
        return 0;
    }
    ui.actor = label_actor;
    ui.has_world = f->has_world;
    memcpy(ui.world, f->world, sizeof ui.world);
    memcpy(ui.spread, label_spread, sizeof ui.spread);
    return pc_frame_ui_add(&ui, first, end);
}

void pc_hud_element(int kind, void* record, int x, int y, void* first, void* end)
{
    static pc_hud_fields f HUD_HOST; /* (reused: no stack churn of a 200-byte record per label) */
    hud_quad q[MAX_QUADS];
    D_800F1BAC_t* p = record;
    int n, i, amount;
    char digits[8], *at, *text_end = f.text + sizeof f.text;
    if (!p || kind < PC_HUD_STATUS || kind > PC_HUD_DAMAGE)
        return;
    f = (pc_hud_fields) { 0 };
    f.kind = kind;
    f.key = p;
    f.age = p->frame;
    f.call_x = x, f.call_y = y;
    if (kind == PC_HUD_DAMAGE) {
        amount = p->value & 0xFFFF;
        f.value = amount & 0x7FFF;
        f.sign = amount & 0x8000 ? -1 : 1;
        i = p->colorFlags & 0x7F;
        f.pool = i >= 3 ? 2 : i & 1;
        f.stat = i >= 3 ? i - 3 : 0;
        number(f.text, text_end, f.value);
        f.life = DAMAGE_LIFE;
        f.anchor = PC_HUD_ANCHOR_CENTRE;
        label_world(&f, x, y);
    }

    n = quads(first, end, q);
    if (!n) {
        if (kind == PC_HUD_DAMAGE)
            publish_native_ui(&f, 0, 0);
        return;
    }
    f.rgb = q[0].rgb;
    box(&f, q, n);
    switch (kind) {
    case PC_HUD_STATUS:
        f.timing = p->value < 5 ? p->value : 0;
        f.variant = p->displayTextLen & 7;
        append(f.text, text_end, f.timing == 2 ? success_words[f.variant] : timing_words[f.timing]);
        f.life = STATUS_LIFE;
        f.anchor = PC_HUD_ANCHOR_LEFT;
        break;
    case PC_HUD_CHAIN:
        f.value = p->value;
        append(number(f.text, text_end, f.value), text_end, f.value == 1 ? " CHAIN" : " CHAINS");
        f.life = CHAIN_LIFE;
        f.anchor = PC_HUD_ANCHOR_LEFT;
        break;
    case PC_HUD_BUFF:
        f.slot = p->colorFlags >= 0 && p->colorFlags < 7 ? p->colorFlags : 0;
        f.stat = (u_char)p->limb < 13 ? (u_char)p->limb : 0;
        f.sign = p->value & 0x8000 ? -1 : 1;
        f.value = p->value & 0x7FFF;
        f.rise = p->scaleY;
        number(digits, digits + sizeof digits, f.value);
        at = append(append(append(f.text, text_end, slot_words[f.slot]), text_end, " "), text_end, stat_words[f.stat]);
        append(append(at, text_end, f.sign < 0 ? " -" : " +"), text_end, digits);
        f.life = BUFF_LIFE;
        f.anchor = PC_HUD_ANCHOR_LEFT;
        part(&f, q, 0, 1, slot_words[f.slot]);
        part(&f, q, 1, 2, stat_words[f.stat]);
        part(&f, q, 2, 3, f.sign < 0 ? "-" : "+");
        part(&f, q, 3, n, digits);
        break;
    case PC_HUD_DAMAGE:
        f.x = (float)x, f.y = (float)y;
        if (f.pool == 2) {
            /* its icon's word (vs_battle_drawValueLabelCaption's image: STR, INT, AGL, RISK, ...) */
            u_int* w = q[0].packet;
            const pc_item* icon = w ? NULL : pc_frame_item(q[0].item);
            int tpage = w ? (int)(w[5] >> 16) : icon ? icon->mode : 0;
            int u0 = w ? (int)(w[3] & 0xff) : icon ? icon->u[0] : 0, v0 = w ? (int)(w[3] >> 8 & 0xff) : icon ? icon->v[0] : 0;
            int u1 = w ? (int)(w[9] & 0xff) : icon ? icon->u[3] : 0, v1 = w ? (int)(w[9] >> 8 & 0xff) : icon ? icon->v[3] : 0;
            const char* word = pc_ui_text_label_at && (w ? (w[0] >> 24) == 9 : icon && icon->kind == PC_ITEM_POLY && icon->verts == 4)
                ? pc_ui_text_label_at((tpage & 15) * 64, (tpage >> 4 & 1) * 256, u0, v0, u1 - 1, v1 - 1)
                : NULL;
            f.bounce = (float)(f.sign > 0 ? -(p->frame >> 1) : p->frame >> 1); /* a drift */
            part(&f, q, 0, 1, word ? word : "");
            part(&f, q, 1, 2, f.sign < 0 ? "-" : "+");
            part(&f, q, 2, n, f.text);
        } else {
            int frame = p->frame < 16 ? p->frame : 15;
            f.bounce = (float)(f.sign > 0 ? bounce[frame] : bounce[frame + 4]);
            part(&f, q, 0, n, f.text);
        }
        f.rgb = q[n - 1].rgb; /* the digits' (a stat's icon is drawn in its own colours) */
        break;
    }
    status_typeset_set = 0;
    amount = classic_finish(kind, &f, first, end, &kind_slot[kind], 1, 0);
    if (amount != 1 && (kind == PC_HUD_STATUS || kind == PC_HUD_CHAIN || kind == PC_HUD_BUFF))
        publish_battle_word(kind, p, f.text);
    if (kind == PC_HUD_DAMAGE) {
        int begin, finish;
        pc_classic_site_items(&begin, &finish);
        if (shown_end > shown_first)
            begin = shown_first, finish = shown_end;
        publish_native_ui(&f, begin, finish);
    }
    if (amount == 1) /* the modern look: the claim draws over the picture */
        for (i = 0; i < n; ++i)
            q[i].packet ? (void)(q[i].packet[0] &= 0x00ffffff) : (void)pc_frame_suppress(q[i].item, q[i].item + 1);
}

int pc_hud_bridge_field(void) { return status_field(); }

/* The name window: the scene message's hook (5BF94.c), what it opened. */
static struct {
    unsigned serial, ours; /* each opening; the one a show opened */
    unsigned opened;       /* vsync */
    int message, action;
} name;
void pc_hud_name_window(int message, int action)
{
    ++name.serial;
    name.opened = pc_vsync_count ? pc_vsync_count() : 0;
    name.message = message;
    name.action = action;
}
static int name_open(void) { return status_field() && vs_menu_sceneNotificationBuffer != NULL && vs_battle_textBoxes[7].state > 0; }

int pc_hud_bridge_name_window(pc_hud_fields* f)
{
    vs_battle_textBox* box = &vs_battle_textBoxes[7];
    unsigned now = pc_vsync_count ? pc_vsync_count() : 0;
    int i;
    if (!name_open())
        return 0;
    for (i = 0; i < (int)sizeof *f; ++i)
        ((char*)f)[i] = 0;
    f->kind = PC_HUD_NAME_WINDOW;
    f->key = &name;
    pc_ui_text_decode((const unsigned char*)vs_menu_sceneNotificationBuffer, 112, f->text, sizeof f->text);
    if (box->flags.frame.kind == 4) { /* (the scene message's kind: vs_menu_drawInformationBoxBackdrop's band across the screen's bottom,
                                  * or its top when the box is at 0, unk2A rows high) */
        f->w = 320, f->h = (float)box->frameHeight;
        f->x = 160, f->y = box->y == 0 ? f->h * 0.5f : 240.0f - f->h * 0.5f;
    } else { /* a framed box: its rectangle as vs_menu_updateTextBoxes scales it */
        f->x = (float)box->frameX + (float)box->frameWidth * 0.5f, f->y = (float)box->frameY + (float)box->frameHeight * 0.5f;
        f->w = (float)box->frameWidth, f->h = (float)box->frameHeight;
    }
    f->rgb = 0xFFFFFF;
    f->variant = name.message;
    f->value = name.action;
    f->age = (int)(now - name.opened);
    f->anchor = PC_HUD_ANCHOR_CENTRE;
    return 1;
}

int pc_hud_bridge_spawn(int kind, const pc_hud_spawn* s)
{
    D_800F1BAC_t* p;
    if (kind == PC_HUD_NOTICE)
        return 0; /* the port's own: a show is a synthetic element */
    /* (a buff or a number the same as the one asked for ends at once: the new one is then the
     * one found, and none waits behind it in the actor's queue) */
    while ((kind == PC_HUD_BUFF || kind == PC_HUD_DAMAGE) && (p = find(kind, s)) != NULL) {
        p->frame = kind == PC_HUD_BUFF ? BUFF_LIFE : DAMAGE_LIFE;
        p->queueDelay = -1;
    }
    if (kind == PC_HUD_TRAVEL) {
        pc_fast_travel_force_prompt(1);
        return 1;
    }
    if (kind == PC_HUD_NAME_WINDOW) {
        if (!status_field())
            return 0;
        if (vs_menu_sceneNotificationBuffer != NULL)
            vs_menu_closeSceneMessage(); /* (the one up goes, as the game's next one replaces it) */
        vs_battle_displaySceneMessage(s->variant, s->value & 0xFF, 1);
        name.ours = name.serial;
        return 1;
    }
    if (!status_field() || vs_battle_floatingLabelCount >= 30) /* (the game's pool holds 32) */
        return 0;
    switch (kind) {
    case PC_HUD_STATUS:
        vs_battle_renderBattleAbilityTimingResult(s->timing);
        p = find(kind, NULL);
        if (!p)
            return 0;
        p->displayTextLen = (char)s->variant; /* (the spawner picks one at random) */
        return 1;
    case PC_HUD_CHAIN:
        vs_battle_queueChainCount(s->value);
        return find(kind, NULL) != NULL;
    case PC_HUD_BUFF: {
        /* (shown only with the game's option for that equipment on: on for the call) */
        int weapon = vs_main_settings.weaponStatChange, armor = vs_main_settings.armorStatChange;
        vs_main_settings.weaponStatChange = 1;
        vs_main_settings.armorStatChange = 1;
        vs_battle_queueEquipmentStatChangeLabel(slot_codes[s->slot], s->stat, (s->value & 0x7FFF) | (s->sign < 0 ? INT_MIN : 0));
        vs_main_settings.weaponStatChange = weapon;
        vs_main_settings.armorStatChange = armor;
        vs_battle_activateQueuedEquipmentStatLabels(); /* (as when the equipment menu closes) */
        p = find(kind, s);
        if (!p)
            return 0;
        p->queueDelay = -1; /* now, not after the ones queued before it */
        return 1;
    }
    case PC_HUD_DAMAGE: {
        int amount = (s->value & 0x7FFF) | (s->sign < 0 ? INT_MIN : 0);
        int type = s->pool == 2 ? 3 + s->stat : s->pool;
        /* on Ashley: his body's first part, else his centre */
        if (vs_battle_queueActorValueLabel(0, 0, amount, type) != 0 && vs_battle_queueActorValueLabel(0, -1, amount, type) != 0)
            return 0;
        return find(kind, s) != NULL;
    }
    }
    return 0;
}

int pc_hud_bridge_hold(int kind, const pc_hud_spawn* s)
{
    D_800F1BAC_t* p;
    if (kind == PC_HUD_NOTICE)
        return 0;
    if (kind == PC_HUD_TRAVEL)
        return pc_fast_travel_prompt_is_forced();
    if (kind == PC_HUD_NAME_WINDOW) {
        if (!name_open() || name.serial != name.ours)
            return 0;
        vs_menu_sceneNotificationTimer = 0x78; /* (a battle's countdown never runs out) */
        return 1;
    }
    p = find(kind, kind == PC_HUD_BUFF || kind == PC_HUD_DAMAGE ? s : NULL);
    if (!p)
        return 0;
    p->frame = (char)s->age;
    if (kind == PC_HUD_BUFF)
        p->queueDelay = -1;
    return 1;
}

void pc_hud_bridge_release(int kind, const pc_hud_spawn* s)
{
    D_800F1BAC_t* p;
    if (kind == PC_HUD_NOTICE)
        return;
    if (kind == PC_HUD_TRAVEL) {
        pc_fast_travel_force_prompt(0);
        return;
    }
    if (kind == PC_HUD_NAME_WINDOW) {
        if (status_field() && vs_menu_sceneNotificationBuffer != NULL && name.serial == name.ours)
            vs_menu_closeSceneMessage(); /* closed as the game closes it */
        name.ours = 0;
        return;
    }
    p = find(kind, kind == PC_HUD_BUFF || kind == PC_HUD_DAMAGE ? s : NULL);
    if (kind == PC_HUD_STATUS && p && p->frame < 42)
        p->frame = 42; /* its slide out */
    else if (kind == PC_HUD_CHAIN && p && p->frame < 87)
        p->frame = 87;
    /* (a buff or a number ages on from where it was held) */
}

/* ---- the classic flavour's packets (hud.h pc_hud_classic_cmd) ----
 *
 * Each command as packets of the kinds the game's own HUD builds, from the
 * packet pointer (vs_scratch.nextPrim), linked into the HUD labels' slot of the
 * ordering table (the status words' and digits': 4 entries before
 * vs_scratch.depthOt). A packet linked at a slot's head draws before what the
 * slot held, so the commands go in last first.
 *   text     the info style's capitals (vs_battle_renderTextRawColor, as the
 *            status words and labels: its '$' centres, '#' right-aligns;
 *            the status style's font restyled as SLOW! is, pc_text_status),
 *            or the menus' variable-width font (dialogue, menu: vs_encode, a
 *            sprite per glyph as vs_battle_printVariableWidthFontChar sets it
 *            in font style 4, reported to ui_text, pc_text_glyph)
 *   rect, gradient   a tile, a Gouraud quad (alpha below 1: half blending)
 *   glyph    the field UI page's 16 x 16 button sprites (768, 0), CLUT
 *            (944, 223): button_prompts.c and button_roles.c redraw them as
 *            they do the game's
 *   sprite   any VRAM rectangle (its page and CLUT words)
 *   quad     a textured four-point polygon (POLY_FT4) as the label loop builds its numbers and buffs
 *   window   the text boxes' window (vs_menu_drawTextBoxFrame for a rectangle): its
 *            shadow 2 pixels down and right, its body (page (448, 256), CLUT
 *            (992, 220), a 64-texel tile: texture window 0x318), its frame
 *            lines 0x303030
 *   cursor   vs_battle_drawCursor's hand at a place (brightness from
 *            vs_battle_cursorBrightnessAnimation)
 *   bar      vs_battle_renderStatBar (HP, MP, RISK) */
extern u_char vs_render_compactGlyphLeftTrim[172], vs_render_compactGlyphWidths[32]; /* the info capitals' kerning and widths (5BF94.c) */
extern void pc_text_status(const void* first, const void* end) __attribute__((weak)); /* ui_text.c */
extern void pc_text_status_typeset(const void* first, const void* end, const pc_text_typeset* typeset)
    __attribute__((weak));
extern void pc_text_glyph(void* const* commands, int count, int glyph, int x, int y, int next_x, int advance)
    __attribute__((weak));
extern void pc_text_align_hint(int hint) __attribute__((weak)); /* ui_text.c: PC_TEXT_ALIGN_LEFT 1, CENTRE 2, RIGHT 3 */

static int restyle HUD_HOST = 1; /* text reported to ui_text (not for the parity gate's shadow packets) */

/* 0xRRGGBB as a PS1 colour word (BGR): direct (tiles), or modulating a texture (0xFF -> 0x80). */
static u_long bgr(unsigned rgb) { return ((rgb >> 16) & 255) | (rgb & 0xFF00) | ((rgb & 255) << 16); }
static u_long modulate(unsigned rgb)
{
    unsigned r = ((rgb >> 16) & 255) + 1, g = ((rgb >> 8) & 255) + 1, b = (rgb & 255) + 1;
    return (r >> 1) | ((g >> 1) << 8) | ((b >> 1) << 16);
}
static u_long xy(int x, int y) { return (u_long)(x & 0xFFFF) | ((u_long)(y & 0xFFFF) << 16); }
static int semi(float alpha) { return alpha < 0.99f; }

/* The info capitals' advance of text (as vs_battle_renderTextRawColor's centring measures). */
static int info_width(const char* text, int length)
{
    int width = 0, i;
    for (i = 0; i < length; ++i) {
        u_int ch = (u_char)text[i] - 0x20;
        if (ch < 0x3C) {
            width += (vs_render_compactGlyphWidths[ch >> 1] >> ((ch << 2) & 4)) & 0xF;
            if (ch - 0x21 < 26 && i + 1 < length && (u_int)((u_char)text[i + 1] - 0x41) < 26) {
                u_int index = (u_char)text[i + 1] - 0x41 + (ch - 0x21) * 26;
                width -= (vs_render_compactGlyphLeftTrim[index >> 2] >> ((index & 3) * 2)) & 3;
            }
        }
    }
    return width;
}
static int menu_font(int font) { return font == 0 || font == 1; } /* PC_UI_TEXT_DIALOGUE, _MENU */
#define MENU_SPACE 0x8F

static int encode(const char* text, int length, u_char* out, int cap)
{
    char utf8[260];
    int n = length < (int)sizeof utf8 - 1 ? length : (int)sizeof utf8 - 1, i;
    for (i = 0; i < n; ++i)
        utf8[i] = text[i];
    utf8[n] = 0;
    return vs_encode(utf8, out, cap, NULL) - 1; /* (without its 0xE7) */
}
static int menu_width(const u_char* glyphs, int n)
{
    int w = 0, i;
    for (i = 0; i < n; ++i)
        w += glyphs[i] == MENU_SPACE ? 6 : glyphs[i] < 0xE7 ? vs_battle_characterWidths[glyphs[i]] : 0;
    return w;
}

void pc_hud_classic_measure(int font, const char* text, int length, int* w, int* h)
{
    if (menu_font(font)) {
        u_char glyphs[260];
        int n = encode(text, length, glyphs, sizeof glyphs);
        *w = menu_width(glyphs, n > 0 ? n : 0);
        *h = 12;
    } else {
        *w = info_width(text, length);
        *h = 10;
    }
}

/* The field UI page's button cells (PC_PROMPT_* order: L2, R2, L1, R1, triangle, circle, cross,
 * square; the rest have none): u, v. */
static const signed char button_cells[8][2] = { { 32, 16 }, { 48, 16 }, { 0, 16 }, { 16, 16 }, { 0, 0 }, { 32, 0 },
    { 48, 0 }, { 16, 0 } };
int pc_hud_classic_glyph(int button) { return button >= 0 && button < 8 ? 16 : 0; }

/* A sprite as the game's (vs_battle_spriteItem): its page word (semi-transparent: the page's blending; 0 inherits
 * the page), its place and size, texels and CLUT, colour. Returns the item. */
static int sprite(u_long* ot, int x, int y, int w, int h, u_long page, u_long uv_clut, unsigned rgb, float alpha)
{
    int item = vs_battle_spriteItem(ot, semi(alpha) ? 0x180 : 0x80, xy(x, y), xy(w, h), page ? (int)(VS_MODE_E1 | page) : 0,
        (int)uv_clut);
    return vs_battle_spriteColor(item, (int)modulate(rgb), semi(alpha));
}

static void text_packets(u_long* ot, const pc_hud_classic_cmd* c)
{
    int w, h, x = c->x, y = c->y, align = c->align;
    pc_hud_classic_measure(c->font, c->text, c->length, &w, &h);
    if (c->fit) { /* inside the box: across by the align, the middle on its middle */
        x = align == 1 ? c->x + c->w / 2 : align == 2 ? c->x + c->w : c->x;
        y = c->y + (c->h - h) / 2;
    } else {
        y -= c->anchor == 1 ? h / 2 : c->anchor == 2 ? h - 2 : c->anchor == 3 ? h : 0;
    }
    if (menu_font(c->font)) {
        u_char glyphs[260];
        const void* command[260];
        int n = encode(c->text, c->length, glyphs, sizeof glyphs), i, pen;
        if (n <= 0)
            return;
        x -= align == 1 ? w / 2 : align == 2 ? w : 0;
        /* linked last first (the slot draws them first to last), reported to ui_text first to last */
        for (i = n - 1, pen = x + w; i >= 0; --i) {
            u_int glyph = glyphs[i];
            pen -= glyph == MENU_SPACE ? 6 : glyph < 0xE7 ? vs_battle_characterWidths[glyph] : 0;
            command[i] = glyph < 0xE7 && glyph != MENU_SPACE
                ? vs_battle_spriteCommand(sprite(ot, pen, y, 12, 12, 0x2D, /* font style 4: CLUT (896, 222) */
                      ((glyph % 21) * 12) | ((glyph / 21) * 12 << 8) | 0x37B80000u, c->color, 0.5f))
                : NULL;
        }
        for (i = 0, pen = x; i < n && pc_text_glyph && restyle; ++i) {
            u_int glyph = glyphs[i];
            int advance = glyph == MENU_SPACE ? 6 : glyph < 0xE7 ? vs_battle_characterWidths[glyph] : 0;
            if (&pc_text_align_hint && (command[i] || glyph == MENU_SPACE)) /* the command's own alignment: left, centre, right */
                pc_text_align_hint(align == 1 ? 2 : align == 2 ? 3 : 1);
            if (command[i])
                pc_text_glyph((void* const*)&command[i], 1, (int)glyph, pen << 16, y << 16, (pen + advance) << 16,
                    advance);
            else if (glyph == MENU_SPACE)
                pc_text_glyph(NULL, 0, -1, pen << 16, y << 16, (pen + 6) << 16, 6);
            pen += advance;
        }
        return;
    }
    {
        char ascii[260];
        int n = 0, i;
        void* first = packet_cursor();
        if (align == 1 || align == 2)
            ascii[n++] = align == 1 ? '$' : '#';
        for (i = 0; i < c->length && n < (int)sizeof ascii - 1; ++i) {
            char ch = c->text[i];
            ascii[n++] = ch >= 'a' && ch <= 'z' ? (char)(ch - 32) : ch; /* (capitals only) */
        }
        ascii[n] = 0;
        vs_battle_renderTextRawColor(ascii, xy(x, y), (int)modulate(c->color), ot);
        if (c->font == 4 && pc_text_status && restyle) /* PC_UI_TEXT_STATUS: set as the status words are */
            pc_text_status(first, packet_cursor());
    }
}

/* ---- the commands that are only primitives (window, rectangle, gradient, textured quad, plate): items made directly ----
 * Each is a few units, in the order the game's code made its packets (the order DrawPrim draws them in); linked in an
 * ordering table the last made draws first, so a claim in a frame takes the units reversed. The draw mode and texture
 * window the words set between them are the run's state (draw_items.h pc_frame_run). */
static void vertex(pc_item* it, int i, int x, int y)
{
    if (it)
        it->x[i] = (short)x, it->y[i] = (short)y;
}
static void colour(pc_item* it, int i, u_long word)
{
    if (it)
        it->rgb[i][0] = (unsigned char)word, it->rgb[i][1] = (unsigned char)(word >> 8), it->rgb[i][2] = (unsigned char)(word >> 16);
}
static int window_pieces(const pc_hud_classic_cmd* c)
{
    int nx = c->w > 0 ? (c->w + 127) / 128 : 0, ny = c->h > 0 ? (c->h + 127) / 128 : 0;
    return nx * ny;
}
static int window_units(const pc_hud_classic_cmd* c) { return window_pieces(c) + 7; }
static void window_unit(pc_frame_run* run, const pc_hud_classic_cmd* c, int k)
{
    int x0 = c->x, y0 = c->y, x1 = c->x + c->w, y1 = c->y + c->h, ax = x0 & ~63, ay = y0 & ~63, pieces = window_pieces(c);
    int corners[4][2] = { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } };
    u_long grey = (u_long)(c->a < 0 ? 0 : c->a > 255 ? 255 : c->a);
    pc_item* it;
    grey |= grey << 8 | grey << 16;
    if (k < 4) { /* the frame: four lines, the last corner's first */
        int i = 3 - k;
        it = pc_frame_run_line(run, 0);
        vertex(it, 0, corners[i][0], corners[i][1]), vertex(it, 1, corners[(i + 1) & 3][0], corners[(i + 1) & 3][1]);
        colour(it, 0, 0x303030);
    } else if (k == 4) {
        pc_frame_run_state(run, -1, 0); /* the texture window back */
    } else if (k < 5 + pieces) { /* the body, in pieces the texels' 8 bits span (the tile repeats every 64) */
        int ny = (c->h + 127) / 128, n = k - 5, x = x0 + n / ny * 128, y = y0 + n % ny * 128;
        int xe = x + 128 < x1 ? x + 128 : x1, ye = y + 128 < y1 ? y + 128 : y1;
        int u0 = (x - ax) & 63, u1 = u0 + xe - x, v0 = (y - ay) & 63, v1 = v0 + ye - y;
        it = pc_frame_run_poly(run, 4, PC_ITEM_TEXTURED, 0x17, 0x373E);
        vertex(it, 0, x, y), vertex(it, 1, xe, y), vertex(it, 2, x, ye), vertex(it, 3, xe, ye);
        if (it) {
            it->u[0] = (unsigned char)u0, it->v[0] = (unsigned char)v0, it->u[1] = (unsigned char)u1, it->v[1] = (unsigned char)v0;
            it->u[2] = (unsigned char)u0, it->v[2] = (unsigned char)v1, it->u[3] = (unsigned char)u1, it->v[3] = (unsigned char)v1;
        }
        colour(it, 0, grey);
    } else if (k == 5 + pieces) {
        pc_frame_run_state(run, 0x17, 0x318); /* its 64-texel tile */
    } else { /* the shadow, 2 pixels down and right: filled, then outlined */
        int pt[5][2] = { { x0 + 2, y0 + 2 }, { x1 + 2, y0 + 2 }, { x1 + 2, y1 + 2 }, { x0 + 2, y1 + 2 }, { x0 + 2, y0 + 2 } }, i;
        it = pc_frame_run_poly(run, 4, 0, 0, 0);
        vertex(it, 0, x0 + 2, y0 + 2), vertex(it, 1, x1 + 2, y0 + 2), vertex(it, 2, x0 + 2, y1 + 2), vertex(it, 3, x1 + 2, y1 + 2);
        colour(it, 0, 0);
        for (i = 0; i < 4; ++i) {
            it = pc_frame_run_line(run, 0);
            vertex(it, 0, pt[i][0], pt[i][1]), vertex(it, 1, pt[i + 1][0], pt[i + 1][1]);
            colour(it, 0, 0);
        }
    }
}

/* A rectangle or gradient: a draw mode (half blending) before and after when semi-transparent ("(after it: the draw mode the HUD's
 * own packets set)"), and the primitive between. */
static int quad_units(const pc_hud_classic_cmd* c)
{
    return c->w <= 0 || c->h <= 0 ? 0 : semi(c->alpha) ? 3 : 1;
}
static void quad_unit(pc_frame_run* run, const pc_hud_classic_cmd* c, int k)
{
    int x1 = c->x + c->w, y1 = c->y + c->h;
    pc_item* it;
    if (semi(c->alpha) && k != 1) {
        pc_frame_run_state(run, 0, -1);
    } else if (c->type == PC_HUD_CMD_RECT) {
        it = pc_frame_run_tile(run, semi(c->alpha) ? PC_ITEM_SEMI : 0);
        if (it)
            it->x[0] = (short)c->x, it->y[0] = (short)c->y, it->w = (short)c->w, it->h = (short)c->h;
        colour(it, 0, bgr(c->color));
    } else {
        u_long a = bgr(c->color), b = bgr(c->color2);
        it = pc_frame_run_poly(run, 4, PC_ITEM_SHADED | (semi(c->alpha) ? PC_ITEM_SEMI : 0), 0, 0);
        vertex(it, 0, c->x, c->y), vertex(it, 1, x1, c->y), vertex(it, 2, c->x, y1), vertex(it, 3, x1, y1);
        colour(it, 0, a), colour(it, 1, c->a ? a : b), colour(it, 2, c->a ? b : a), colour(it, 3, b);
    }
}

/* A textured quad as vs_battle_drawActorValueLabel and vs_battle_drawEquipmentStatChange build theirs (setPolyFT4, setXY4, setUV4, setTPage, setClut, AddPrim): raw
 * (setShadeTex 1) and semi-transparent (setSemiTrans) as asked, the colour as given; the texels' u0 + w wrap as the game's bytes
 * do. */
static void quad_ft4(pc_frame_run* run, const pc_hud_classic_cmd* c)
{
    int x1 = c->x + c->w, y1 = c->y + c->h, i;
    unsigned u0 = (unsigned)c->c & 255, v0 = (unsigned)c->d & 255;
    unsigned u1 = (u0 + (unsigned)c->font) & 255, v1 = (v0 + (unsigned)c->align) & 255;
    pc_item* it = pc_frame_run_poly(run, 4, PC_ITEM_TEXTURED | (c->anchor ? PC_ITEM_RAW : 0) | (semi(c->alpha) ? PC_ITEM_SEMI : 0),
        c->a & 0xFFFF, c->b & 0xFFFF);
    if (!it)
        return;
    colour(it, 0, c->color & 0xFFFFFF);
    if (c->fit) { /* its corners and texels one by one (a mirrored balloon, a turned arrow) */
        for (i = 0; i < 4; ++i) {
            vertex(it, i, c->x + c->corner[2 * i], c->y + c->corner[2 * i + 1]);
            it->u[i] = (unsigned char)c->uv[2 * i], it->v[i] = (unsigned char)c->uv[2 * i + 1];
        }
        return;
    }
    vertex(it, 0, c->x, c->y), vertex(it, 1, x1, c->y), vertex(it, 2, c->x, y1), vertex(it, 3, x1, y1);
    it->u[0] = (unsigned char)u0, it->v[0] = (unsigned char)v0, it->u[1] = (unsigned char)u1, it->v[1] = (unsigned char)v0;
    it->u[2] = (unsigned char)u0, it->v[2] = (unsigned char)v1, it->u[3] = (unsigned char)u1, it->v[3] = (unsigned char)v1;
}

/* A target row's plate as vs_battle_drawSphereTargetLabel builds it: a black tile (its shadow), a draw mode (dithered), the gradient across (the left
 * colour, the right) and the draw mode back. */
static void plate_unit(pc_frame_run* run, const pc_hud_classic_cmd* c)
{
    pc_item* it = pc_frame_run_tile(run, 0);
    if (it)
        it->x[0] = (short)c->a, it->y[0] = (short)c->b, it->w = (short)c->c, it->h = (short)c->d;
    colour(it, 0, 0);
    pc_frame_run_state(run, 0x200, -1);
    it = pc_frame_run_poly(run, 4, PC_ITEM_SHADED, 0, 0);
    vertex(it, 0, c->x, c->y), vertex(it, 1, c->x + c->w, c->y), vertex(it, 2, c->x, c->y + c->h), vertex(it, 3, c->x + c->w, c->y + c->h);
    colour(it, 0, c->color & 0xFFFFFF), colour(it, 1, c->color2 & 0xFFFFFF), colour(it, 2, c->color & 0xFFFFFF),
        colour(it, 3, c->color2 & 0xFFFFFF);
    pc_frame_run_state(run, 0, -1);
}

static int primitive_command(int type)
{
    return type == PC_HUD_CMD_RECT || type == PC_HUD_CMD_GRADIENT || type == PC_HUD_CMD_QUAD || type == PC_HUD_CMD_WINDOW
        || type == PC_HUD_CMD_PLATE;
}
/* The command's items at the frame's end: the units in the order they were made (`creation`: the immediate draws, which draw as
 * they were made) or the last made first (a table's packets). Returns how many (0: none), from *first. */
static int primitive_items(const pc_hud_classic_cmd* c, int creation, int* first)
{
    pc_frame_run run;
    int units = c->type == PC_HUD_CMD_WINDOW ? window_units(c) : c->type == PC_HUD_CMD_RECT || c->type == PC_HUD_CMD_GRADIENT ? quad_units(c) : 1, j;
    pc_frame_run_begin(&run, emit_depth);
    for (j = 0; j < units; ++j) {
        int k = creation ? j : units - 1 - j;
        if (c->type == PC_HUD_CMD_WINDOW)
            window_unit(&run, c, k);
        else if (c->type == PC_HUD_CMD_QUAD)
            quad_ft4(&run, c);
        else if (c->type == PC_HUD_CMD_PLATE)
            plate_unit(&run, c);
        else
            quad_unit(&run, c, k);
    }
    return pc_frame_run_end(&run, first);
}

/* A target row's leader line by the game's own routine (vs_battle_drawRightTargetLabelLink, the left half's vs_battle_drawLeftTargetLabelLink) as
 * vs_battle_drawSphereTargetLabel calls it: it links into vs_scratch.frontOt, so that is the kind's slot (the shadow's, for the parity
 * gate) for the call and given back after. */
void vs_battle_drawRightTargetLabelLink(int x0, int x1, int count); /* 58578.c */
void vs_battle_drawLeftTargetLabelLink(int x0, int x1, int count);
static void leader_packets(u_long* ot, const pc_hud_classic_cmd* c)
{
    if (!phase_list && leader_drawn.count < 2) {
        if (leader_drawn.count && (leader_drawn.x != c->x || leader_drawn.y != c->y || leader_drawn.row_x != c->c || leader_drawn.row_y != c->d))
            leader_drawn.count = 3; /* (sweeps between other ends: not one leader) */
        else
            leader_drawn.x = c->x, leader_drawn.y = c->y, leader_drawn.row_x = c->c, leader_drawn.row_y = c->d, leader_drawn.left = c->b,
            leader_drawn.sweep[leader_drawn.count++] = c->a;
    }
    u_long* slot = vs_scratch.frontOt;
    vs_scratch.frontOt = ot;
    (c->b ? vs_battle_drawLeftTargetLabelLink : vs_battle_drawRightTargetLabelLink)((int)xy(c->x, c->y), (int)xy(c->c, c->d), c->a);
    vs_scratch.frontOt = slot;
}

/* A text box's frame by the game's own routine (vs_menu_drawTextBoxFrame) on a copy of the box: the box's place, size, shape,
 * flip and tail set for the call and given back after it (nothing else of the box is read); its packets link into
 * the box's entries of the text boxes' table, or of box_shadow for the parity gate (the vector bubbles,
 * ui_bubbles.c, told nothing of those). */
void vs_menu_drawTextBoxFrame(int index); /* 5BF94.c */
extern int pc_bubble_frame_muted __attribute__((weak));
static void frame_packets(const pc_hud_classic_cmd* c, int shadowed)
{
    int id = c->a & 7;
    vs_battle_textBox* box = &vs_battle_textBoxes[id];
    vs_battle_textBox_fields fields = box->flags;
    short place[4] = { box->frameX, box->frameY, box->frameWidth, box->frameHeight };
    u_long* table = vs_menu_activeTextBoxOrderingTable;
    box->frameX = (short)c->x, box->frameY = (short)c->y, box->frameWidth = (short)c->w, box->frameHeight = (short)c->h;
    box->flags.frame.frameShape = (u_int)c->b & 15, box->flags.frame.alignment = (u_int)c->c & 3, box->flags.frame.framePart = (u_int)c->d & 15;
    if (shadowed) {
        vs_menu_activeTextBoxOrderingTable = box_shadow;
        box_shadow_id = id;
        if (&pc_bubble_frame_muted)
            pc_bubble_frame_muted = 1;
    }
    vs_menu_drawTextBoxFrame(id);
    vs_menu_activeTextBoxOrderingTable = table;
    if (&pc_bubble_frame_muted)
        pc_bubble_frame_muted = 0;
    box->flags = fields;
    box->frameX = place[0], box->frameY = place[1], box->frameWidth = place[2], box->frameHeight = place[3];
}

/* A text box's band by the game's own routine (vs_menu_drawInformationBoxBackdrop) on a copy of the box: which edge it grows from, how
 * far (the whole rows, and the fraction of one past them: pc_info_box_set_fraction), the lines it holds and its icon set for the
 * call and given back after; its items link into the box's entry 1 (box_shadow's for the parity gate). */
void vs_menu_drawInformationBoxBackdrop(int id); /* 5BF94.c */
void pc_info_box_set_fraction(float fraction); /* battle_helpers.c */
static void band_packets(const pc_hud_classic_cmd* c, int shadowed)
{
    int id = c->a & 7;
    vs_battle_textBox* box = &vs_battle_textBoxes[id];
    vs_battle_textBox_fields fields = box->flags;
    short y = box->y, edge = box->frameHeight, state = box->state;
    char lines = box->lineCount;
    u_long* table = vs_menu_activeTextBoxOrderingTable;
    u_long* icon = vs_scratch.frontOt;
    box->y = c->b ? 0 : 1, box->frameHeight = (short)c->c, box->lineCount = (char)c->d;
    box->state = c->font ? box->animationDuration + 1 : 0;
    box->flags.information.headerIcon = (u_int)c->align & 15;
    if (shadowed) {
        vs_menu_activeTextBoxOrderingTable = box_shadow;
        box_shadow_id = id;
        band_icon_shadow = 0;
        vs_scratch.frontOt = &band_icon_shadow; /* (its icon's slot: setSpriteDefault reads it there) */
    }
    pc_info_box_set_fraction(c->sub[0]);
    vs_menu_drawInformationBoxBackdrop(id);
    vs_menu_activeTextBoxOrderingTable = table;
    vs_scratch.frontOt = icon;
    box->flags = fields;
    box->y = y, box->frameHeight = edge, box->state = state, box->lineCount = lines;
}

/* The text boxes' glyphs (_printVariableWidthFont): recorded as the printer sets them, between the site's begin
 * and its hook (5BF94.c pc_classic_text_begin, pc_classic_text_char): the code, the font state the printer reads
 * (its table, colour style, brightness) and the place; a classic draw sets them again by the same printer, in the
 * element's box (text_box_id), its font state set for each and given back after. */
#define BOX_GLYPHS 512
static int text_glyphs[BOX_GLYPHS][7] __attribute__((section(".data.rood_host"))); /* (host capture state: the claim and the game record it alike, and the state proofs compare the game's memory) */
extern char vs_battle_fontBank, vs_render_fontPaletteStyle;
extern int _fontBrightness;
int vs_battle_printVariableWidthFontChar(u_int glyphId, int x, int y, u_long* ot); /* 5BF94.c */
void pc_classic_text_begin(void) { text_recording = 1, text_glyph_count = 0; }
extern int pc_text_line_align_now(void) __attribute__((weak));
void pc_classic_text_char(int glyph, int x, int y)
{
    int* g;
    if (!text_recording || text_glyph_count >= BOX_GLYPHS)
        return;
    g = text_glyphs[text_glyph_count++];
    g[0] = glyph, g[1] = vs_battle_fontBank, g[2] = vs_render_fontPaletteStyle, g[3] = x, g[4] = y, g[5] = _fontBrightness, g[6] = &pc_text_line_align_now ? pc_text_line_align_now() : 0;
}
int pc_classic_text_muted(void) { return shadowing && !phase_list; } /* (the parity gate's copies: not ui_text's; a phase list's text is, so it is set as a string like the tick's) */
int pc_hud_box_text_glyphs(const int** out)
{
    *out = &text_glyphs[0][0];
    return text_glyph_count;
}
static void char_packets(const pc_hud_classic_cmd* c, int shadowed)
{
    char table = vs_battle_fontBank, style = vs_render_fontPaletteStyle;
    int brightness = _fontBrightness;
    if (shadowed)
        box_shadow_id = text_box_id;
    vs_battle_fontBank = (char)c->b, vs_render_fontPaletteStyle = (char)c->c, _fontBrightness = c->d;
    if (&pc_text_align_hint) /* its line's alignment as the printer said it (ui_text.h PC_TEXT_ALIGN_*; 0: nothing said) */
        pc_text_align_hint(c->align);
    vs_battle_printVariableWidthFontChar((u_int)c->a, c->x, c->y, (shadowed ? box_shadow : vs_menu_activeTextBoxOrderingTable) + text_box_id * 4);
    if (&pc_text_align_hint)
        pc_text_align_hint(0); /* (a hint no glyph took, as in a muted shadow's copy, is not the next one's) */
    vs_battle_fontBank = table, vs_render_fontPaletteStyle = style, _fontBrightness = brightness;
}

/* An image by the game's own drawer, as vs_render_drawGimLayer calls it (vs_render_gimBlendSelect cleared first: the drawers set it);
 * into the shadow, the drawers report their placement for parity capture. */
extern void (*vs_render_gimLayerDrawRoutines[])(void*, int, u_long*); /* 5BF94.c (gim_t* its first) */
extern char vs_render_gimBlendSelect;
static void image_packets(u_long* ot, const pc_hud_classic_cmd* c, int shadowed)
{
    if (c->a < 0 || c->a > 2 || c->b < 0 || c->b > 3 || !image_records[c->a])
        return;
    if (shadowed && &pc_hw_anchor_muted)
        pc_hw_anchor_muted = 1;
    vs_render_gimBlendSelect = 0;
    vs_render_gimLayerDrawRoutines[c->b](image_records[c->a], c->c, ot);
    if (&pc_hw_anchor_muted)
        pc_hw_anchor_muted = 0;
}

/* The commands as packets in the kind's slot (shadow: into that word instead, for the parity gate:
 * nothing reported to ui_text or widescreen), the range placed by the classic layer where
 * `anchor` says (PC_HUD_ANCHOR_*; d.anchor's, else the element's). */
extern void pc_vram_transfer(int x, int y, int w, int h, void* data, int write); /* boot_runtime.c */
/* The draw's own VRAM buffer (d.image_store, d.image_restore): the last rectangle read (classic_parity.c's: kept out
 * of this unit's statics, which a save state holds, so a claim's draw leaves the state as the game's does). */
static void image_store(const pc_hud_classic_cmd* c)
{
    int w = c->w, h = c->h, *rect;
    unsigned short* pixels = pc_classic_image_buffer(&rect);
    if (w < 0 || h < 0 || w * h > 1024)
        w = h = 0;
    rect[0] = c->x, rect[1] = c->y, rect[2] = w, rect[3] = h;
    if (w && h)
        pc_vram_transfer(c->x, c->y, w, h, pixels, 0);
}
/* An upload's pixels and rectangle: its own (text) or the buffer's (b 1). */
static const void* image_source(const pc_hud_classic_cmd* c, int* x, int* y, int* w, int* h)
{
    if (c->b == 1) {
        int* rect;
        const void* pixels = pc_classic_image_buffer(&rect);
        *x = rect[0], *y = rect[1], *w = rect[2], *h = rect[3];
        return pixels;
    }
    *x = c->x, *y = c->y, *w = c->w, *h = c->h;
    return c->text;
}
/* The commands whose packets can be turned into items after the game's own routine wrote them. The glyph and digit
 * printers add items themselves (and report their glyphs by the items' command words); the status words' reports are
 * held and made again by the items (pc_text_defer). The text boxes' frames keep their packets. */
extern void pc_text_defer(void) __attribute__((weak));
extern int pc_text_defer_items(int first, int count) __attribute__((weak));
extern void pc_text_defer_packets(void) __attribute__((weak));
static int bridged(int type)
{
    switch (type) {
    case PC_HUD_CMD_RECT: case PC_HUD_CMD_GRADIENT: case PC_HUD_CMD_GLYPH:
    case PC_HUD_CMD_SPRITE: case PC_HUD_CMD_QUAD: case PC_HUD_CMD_CURSOR: case PC_HUD_CMD_WINDOW:
    case PC_HUD_CMD_BAR: case PC_HUD_CMD_STAT_BAR: case PC_HUD_CMD_PLATE:
    case PC_HUD_CMD_TEXT: case PC_HUD_CMD_TEXT_RAW: case PC_HUD_CMD_FONT_TEXT: /* (ui_text's reports follow: below) */
        return 1;
    }
    return 0;
}
static void emit_command_packets(const pc_hud_classic_cmd* c, u_long* ot, int kind, int shadowed);
/* Whether the packets in [from, to) are all item markers (the command made items, no raw GP0 words). */
static int only_markers(const u_long* from, const u_long* to)
{
    const unsigned* p = (const unsigned*)from;
    while (p < (const unsigned*)to) {
        unsigned len = p[0] >> 24;
        if (len == 0 || p + 1 + len > (const unsigned*)to || p[1] != 0x00495449u)
            return 0;
        p += 1 + len;
    }
    return 1;
}
static int draw_run_items(const pc_hud_draw_run* draw, int depth, int immediate, int* first)
{
    pc_frame_run run;
    pc_frame_run_begin(&run, depth);
    if (draw->mode >= 0)
        pc_frame_run_state(&run, draw->mode, -1);
    for (int i = 0; i < draw->count; ++i) {
        pc_frame_run_append(&run, &draw->item[i]);
        if (immediate)
            run.mode = -1; /* later primitives inherit the mode already set in this immediate draw */
    }
    if (draw->after >= 0)
        pc_frame_run_state(&run, draw->after, -1);
    return pc_frame_run_end(&run, first);
}

static void emit_command_inner(const pc_hud_classic_cmd* c, u_long* ot, int kind, int shadowed)
{
    if (c->type == PC_HUD_CMD_DRAW_RUN) {
        int first, count = draw_run_items(c->run, emit_depth, 0, &first);
        pc_classic_items_note(count > 0, c->type);
        if (count > 0 && emit_placed)
            packet_cursor_set((u_long*)pc_frame_place(first, count, (unsigned*)ot, (unsigned*)packet_cursor()));
        return;
    }
    if (!emit_items || !bridged(c->type)) {
        u_long* from = packet_cursor();
        emit_command_packets(c, ot, kind, shadowed);
        if (pc_classic_force_items() && emit_items) /* (the test mode's log: a command no bridge takes) */
            pc_classic_items_note(only_markers(from, packet_cursor()), c->type);
        return;
    }
    if (primitive_command(c->type)) { /* only primitives: items made directly, the last made drawn first as a table's packets are */
        u_long* mark = packet_cursor();
        int first = -1, count = primitive_items(c, 0, &first), i;
        if ((c->type == PC_HUD_CMD_QUAD || c->type == PC_HUD_CMD_SPRITE) && (c->sub[0] != 0 || c->sub[1] != 0 || c->sub[2] != 0)) /* (a phase list's quad or sprite, placed finer than the pixel) */
            for (i = 0; i < count; ++i) {
                pc_item* it = pc_frame_item(first + i);
                if (it)
                    it->has_sub = 1, memcpy(it->sub, c->sub, sizeof it->sub);
            }
        pc_classic_items_note(count > 0, c->type);
        if (count > 0)
            packet_cursor_set(emit_placed ? (u_long*)pc_frame_place(first, count, (unsigned*)ot, (unsigned*)mark) : mark);
        return;
    }
    {
        /* (the printers make items and place them at `ot` by markers themselves; a frame of items alone has no table: the
         * markers link into a scratch head and are given back, the items stay, drawn by their order) */
        u_long head = 0, *mark = packet_cursor();
        emit_command_packets(c, emit_placed ? ot : &head, kind, shadowed);
        if (pc_classic_force_items())
            pc_classic_items_note(only_markers(mark, packet_cursor()), c->type); /* (the test mode's log: ROOD_CLASSIC_ITEMS) */
        if (!emit_placed)
            packet_cursor_set(mark);
    }
}
/* A command at an opacity (d.opacity): the items it made are drawn at it. */
static void emit_command(const pc_hud_classic_cmd* c, u_long* ot, int kind, int shadowed)
{
    int before = pc_frame_count();
    emit_command_inner(c, ot, kind, shadowed);
    if (c->opacity > 0 && c->opacity < 256 && pc_frame_count() > before)
        pc_frame_opacity(before, pc_frame_count(), c->opacity << 8);
    if (c->fade_on && pc_frame_count() > before)
        pc_frame_fade(before, pc_frame_count(), c->fade_y0, c->fade_a0, c->fade_y1, c->fade_a1);
}
static void emit_command_packets(const pc_hud_classic_cmd* c, u_long* ot, int kind, int shadowed)
{
        (void)kind;
        switch (c->type) {
        case PC_HUD_CMD_TEXT:
            text_packets(ot, c);
            break;
        case PC_HUD_CMD_VALUE:
            vs_battle_renderValue(c->a, (int)xy(c->x, c->y), c->b, ot);
            break;
        case PC_HUD_CMD_DIGIT:
            _renderDigit(c->a, (int)xy(c->x, c->y), c->b, ot);
            break;
        case PC_HUD_CMD_TEXT_RAW: { /* as the game calls it (vs_battle_drawAbilityTimingResult: its string, place, colour word) */
            void* first = packet_cursor();
            vs_battle_renderTextRawColor(c->text, (int)xy(c->x, c->y), c->a, ot);
            if (c->font == 4 && restyle && pc_text_status_typeset)
                pc_text_status_typeset(first, packet_cursor(), &c->typeset);
            if (c->font == 4 && restyle) /* (and the record's: publish_battle_word) */
                status_typeset = c->typeset, status_typeset_set = 1;
            break;
        }
        case PC_HUD_CMD_GLYPH:
            if (c->a >= 0 && c->a < 8)
                sprite(ot, c->x, c->y - 8, 16, 16, 0x0C,
                    (u_long)button_cells[c->a][0] | ((u_long)(128 + button_cells[c->a][1]) << 8) | 0x37FB0000u, c->color,
                    c->alpha);
            break;
        case PC_HUD_CMD_SPRITE: {
            /* descriptor.set_page=false (align): the sprite inherits the page */
            int item = sprite(ot, c->x, c->y, c->w, c->h, c->align ? 0 : (u_long)c->a,
                (u_long)(c->c & 255) | ((u_long)(c->d & 255) << 8)
                | ((u_long)(c->b & 0xFFFF) << 16), c->color, c->alpha);
            if (c->font) /* descriptor.bgr: exact GPU modulation, not RGB UI colour */
                vs_battle_spriteColor(item, (int)(c->color & 0xFFFFFF), semi(c->alpha));
            break;
        }
        case PC_HUD_CMD_INFORMATION:
            if (!shadowed)
                information_message(c);
            break;
        case PC_HUD_CMD_MENU_ROW:
        case PC_HUD_CMD_MENU_ITEM:
            menu_row_packets(c, shadowed);
            break;
        case PC_HUD_CMD_MINIMAP:
            minimap_packets(c, shadowed);
            break;
        case PC_HUD_CMD_MAP_ROOMS:
            pc_menu5_map_rooms(c->a, c->b, c->c, c->x, c->y);
            break;
        case PC_HUD_CMD_OPTION_TEXT:
        case PC_HUD_CMD_OPTION_BAR:
            option_packets(c, shadowed);
            break;
        case PC_HUD_CMD_BUTTON_BACKGROUND:
            button_background_packets(ot, c->x, c->y, c->w, c->h);
            break;
        case PC_HUD_CMD_FONT_TEXT: {
            char table = vs_battle_fontBank, style = vs_render_fontPaletteStyle;
            int brightness = _fontBrightness, k, x = c->x;
            vs_battle_setFontStyle(c->a);
            for (k = 0; k < c->length; ++k) /* (b: a fixed step, the pen moved by it whatever the glyph's width) */
                x = c->b ? (vs_battle_printVariableWidthFontChar((u_char)c->text[k], x, c->y, ot - 3), x + c->b)
                         : vs_battle_printVariableWidthFontChar((u_char)c->text[k], x, c->y, ot - 3);
            vs_battle_fontBank = table, vs_render_fontPaletteStyle = style, _fontBrightness = brightness;
            break;
        }
        case PC_HUD_CMD_MENU_INT:
            vs_mainMenu_renderIntColor(c->a, (int)xy(c->x, c->y), (int)c->color, ot);
            break;
        case PC_HUD_CMD_STAT_BAR:
            vs_battle_renderStatBar(c->a, c->b, ot, (int)xy(c->x, c->y));
            break;
        case PC_HUD_CMD_LEADER:
            leader_packets(ot, c);
            break;
        case PC_HUD_CMD_FRAME:
            frame_packets(c, shadowed);
            break;
        case PC_HUD_CMD_BAND:
            band_packets(c, shadowed);
            break;
        case PC_HUD_CMD_CHAR:
            char_packets(c, shadowed);
            break;
        case PC_HUD_CMD_IMAGE:
            image_packets(ot, c, shadowed);
            break;
        case PC_HUD_CMD_CURSOR: {
            int step = c->a >= 0 ? c->a : pc_vsync_count ? (int)(pc_vsync_count() >> 1) & 15 : 0;
            u_long brightness = (u_char)vs_battle_cursorBrightnessAnimation[step];
            vs_battle_spriteColor(
                sprite(ot, c->x, c->y, 16, 16, 0x0C, 0x37F83020u, 0xFFFFFF, 1), (int)(brightness * 0x010101u), 0);
            break;
        }
        case PC_HUD_CMD_BAR: {
            int fill = (int)(((long long)(c->a < c->b ? c->a : c->b) * 64 + c->b - 1) / c->b);
            vs_battle_renderStatBar(c->c, fill, ot, (int)xy(c->x, c->y));
            break;
        }
        case PC_HUD_CMD_IMAGE_STORE: /* (in an ordering table's draw: at once, before the table is drawn) */
            image_store(c);
            break;
        case PC_HUD_CMD_IMAGE_LOAD:
            if (!shadowed) {
                int x, y, w, h;
                const void* pixels = image_source(c, &x, &y, &w, &h);
                if (pixels && w > 0 && h > 0)
                    pc_vram_transfer(x, y, w, h, (void*)pixels, 1);
            }
            break;
        case PC_HUD_CMD_TEXT_GLYPH: /* (immediate draws only: immediate_packets) */
            break;
        }
}
/* Place a classic edge run. Shadow capture keeps the packet and item bounds until it has walked the shadow. */
static void classic_edge_range(void* from, void* to, int items, int items_end, int marker, int edge, int shadowed)
{
    pc_view_layer layer = classic_layer(edge);
    if (shadowed) { /* (the parity mode: noted for the walk of the shadow, which reads each packet's anchor) */
        if (shadow_run_count < 16) {
            shadow_runs[shadow_run_count].from = from, shadow_runs[shadow_run_count].to = to;
            shadow_runs[shadow_run_count].item_from = items_end > items && pc_frame_packet ? pc_frame_packet(items) : NULL;
            shadow_runs[shadow_run_count].item_to = items_end > items && pc_frame_packet ? pc_frame_packet(items_end - 1) : NULL;
            shadow_runs[shadow_run_count++].anchor = pc_frame_layer_recorded(layer);
        }
        return;
    }
    if (emit_placed)
        pc_frame_view_layer_markers(marker, layer);
    pc_frame_view_layer_range(items, items_end, layer);
}
static void classic_packets(const pc_hud_classic_cmd* cmds, int n, int anchor, int kind, int shadowed)
{
    void* start = packet_cursor();
    int items_start = pc_frame_count();
    int marker_start = pc_frame_marker_count(), run_marker = marker_start;
    int i, run_edge = -1, run_items = 0;
    void* run_start = start;
    restyle = !shadowed;
    if (!shadowed && pc_hud_classic_anchor && pc_hud_classic_anchor() >= 0)
        anchor = pc_hud_classic_anchor();
    if (!shadowed)
        tick_text_count = 0;
    for (i = n - 1; i >= 0; --i) {
        const pc_hud_classic_cmd* c = &cmds[i];
        int before, edge;
        if (c->alpha <= 0.01f && c->type != PC_HUD_CMD_WINDOW && c->type != PC_HUD_CMD_BAR && c->type != PC_HUD_CMD_CURSOR)
            continue;
        if (phase_list && text_command(c->type))
            continue;
        /* A piece of the draw that holds a screen edge of its own (d.edge: menu_edges): a run of such commands is a range of its own
         * inside the draw's (the innermost range places a packet). */
        edge = c->edge == PC_HUD_ANCHOR_LEFT || c->edge == PC_HUD_ANCHOR_RIGHT ? c->edge : -1;
        if (edge != run_edge) {
            if (run_edge >= 0)
                classic_edge_range(run_start, packet_cursor(), run_items, pc_frame_count(), run_marker, run_edge, shadowed);
            run_edge = edge, run_start = packet_cursor(), run_items = pc_frame_count();
            run_marker = pc_frame_marker_count();
        }
        emit_depth = slot_offset(kind, c->layer) / 4;
        before = pc_frame_count();
        emit_command(c, slot_for(kind, c->layer), kind, shadowed);
        if (!shadowed && text_command(c->type) && tick_text_count < TICK_TEXT && pc_frame_count() > before)
            tick_text[tick_text_count][0] = before, tick_text[tick_text_count++][1] = pc_frame_count();
    }
    if (run_edge >= 0)
        classic_edge_range(run_start, packet_cursor(), run_items, pc_frame_count(), run_marker, run_edge, shadowed);
    restyle = 1;
    emit_depth = 0; /* (a claim's scratch: the state proofs see none of it) */
    if (!shadowed && anchor != PC_HUD_ANCHOR_GAME) {
        pc_view_layer layer = classic_layer(anchor);
        if (emit_placed)
            pc_frame_view_layer_markers(marker_start, layer);
        pc_frame_view_layer(items_start, layer);
    }
}

/* ---- immediate draws (classic_hook.h PC_CLASSIC_IMMEDIATE: MENU7's file menu) ----
 * A claim's commands made in their order (not last to first: nothing links them into a table), each packet drawn at
 * once as it is made (DrawPrim's way; draw 0, the parity mode: only normalised), the image commands done (a read
 * always; an upload only when drawing) and each entry kept as the recorder keeps the game's (classic_parity.h). The
 * packets go to the draw's arena past the frame's (vs_scratch.nextPrim), linked to no table, and it is given back after.
 * A d.text_glyph before a packet reports it to ui_text as a printer's glyph (pc_text_glyph: its line layout and the
 * button roles' glyph, as MENU7's printer does). */
extern void pc_text_glyph(void* const* commands, int count, int glyph, int x, int y, int next_x, int advance)
    __attribute__((weak));
extern void pc_draw_packet(void* data, int chain); /* boot_runtime.c */
static int immediate_packets(const pc_hud_classic_cmd* cmds, int n, int kind, int draw, pc_classic_packet* out, int max)
{
    u_long head = 0;
    void* start = packet_cursor();
    const pc_hud_classic_cmd* glyph = NULL;
    pc_classic_walker walker = pc_classic_guest();
    int count = 0, i;
    restyle = draw;
    packet_cursor_set((u_long*)pc_classic_immediate_arena()); /* (classic_parity.c's: not the game's) */
    for (i = 0; i < n; ++i) {
        const pc_hud_classic_cmd* c = &cmds[i];
        u_long *from, *to, *p;
        if (draw) /* (a screen's piece that holds a screen edge: d.anchor, as the commands that follow it) */
            pc_frame_hold_layer(c->edge == PC_HUD_ANCHOR_LEFT || c->edge == PC_HUD_ANCHOR_RIGHT
                    ? classic_layer(c->edge) : PC_LAYER_DEFAULT);
        if (c->type == PC_HUD_CMD_TEXT_GLYPH) {
            if (c->a >= 0)
                glyph = c;
            else if (pc_text_glyph && draw) /* (a space: the pen moved, no packet) */
                pc_text_glyph(NULL, 0, -1, c->x << 16, c->y << 16, (c->x + c->b) << 16, c->b);
            continue;
        }
        if (c->type == PC_HUD_CMD_IMAGE_STORE) {
            image_store(c);
            if (count < max)
                pc_classic_immediate_read_entry(&out[count++], c->x, c->y, c->w, c->h);
            continue;
        }
        if (c->type == PC_HUD_CMD_IMAGE_LOAD) {
            int x, y, w, h;
            const void* pixels = image_source(c, &x, &y, &w, &h);
            if (count < max)
                pc_classic_immediate_upload_entry(&out[count++], x, y, w, h, pixels);
            if (draw && pixels && w > 0 && h > 0)
                pc_vram_transfer(x, y, w, h, (void*)pixels, 1);
            continue;
        }
        if (c->alpha <= 0.01f && c->type != PC_HUD_CMD_WINDOW && c->type != PC_HUD_CMD_BAR && c->type != PC_HUD_CMD_CURSOR)
            continue;
        if (primitive_command(c->type)) { /* only primitives: items, drawn at once in the order they were made */
            int first = -1, made = primitive_items(c, 1, &first);
            if (made > 0) {
                if (count < max)
                    count += pc_classic_walk_items(&walker, first, first + made, out + count, max - count);
                if (draw)
                    pc_frame_immediate_run(first);
                else
                    pc_frame_rewind(first);
            }
            continue;
        }
        if (c->type == PC_HUD_CMD_DRAW_RUN) {
            int first, made = draw_run_items(c->run, 0, 1, &first);
            if (made == 1 && glyph && pc_text_glyph && draw) {
                /* (a printer's glyph drawn as an item, d.draw_run: the file menu's characters: the packet it will be drawn as) */
                const void* command = pc_frame_immediate_command(first);
                if (command)
                    pc_text_glyph((void* const[]) { (void*)command }, 1, glyph->a, glyph->x << 16, glyph->y << 16,
                        (glyph->x + glyph->b) << 16, glyph->b);
            }
            if (made > 0)
                glyph = NULL;
            if (made > 0 && count < max) {
                /* Keep the capture entry whole, as for other immediate tagged runs. */
                pc_classic_packet* entry = &out[count];
                memset(entry, 0, sizeof *entry);
                entry->at = (unsigned short)count;
                for (int index = first + made - 1; index >= first; --index) {
                    unsigned words[3][16];
                    int lengths[3], parts = pc_frame_lower(index, words, lengths);
                    for (int part = 0; part < parts; ++part) {
                        if (entry->words + lengths[part] >= PC_CLASSIC_PACKET_WORDS)
                            break;
                        memcpy(entry->w + entry->words, words[part], (size_t)lengths[part] * sizeof words[part][0]);
                        entry->words += lengths[part];
                    }
                }
                ++count;
            }
            if (draw && made > 0 && c->run->fade_on)
                pc_screen_fade_immediate(first, c->run->fade_level, c->run->fade_white);
            if (draw)
                pc_frame_immediate_run(first);
            else
                pc_frame_rewind(first);
            continue;
        }
        from = packet_cursor();
        emit_command(c, &head, kind, !draw);
        to = packet_cursor();
        for (p = from; p < to; p += 1 + (p[0] >> 24)) {
            int words = (int)(p[0] >> 24), k;
            if (!words)
                continue;
            if (glyph) { /* (its colour word: the sprite's code) */
                for (k = 1; k <= words && ((p[k] >> 24) & 0xE0) != 0x60; ++k)
                    ;
                if (k <= words && pc_text_glyph)
                    pc_text_glyph((void* const[]) { &p[k] }, 1, glyph->a, glyph->x << 16, glyph->y << 16,
                        (glyph->x + glyph->b) << 16, glyph->b);
                glyph = NULL;
            }
            if (count < max) {
                pc_classic_packet* q = &out[count];
                memset(q, 0, sizeof *q);
                q->words = (unsigned char)(words < PC_CLASSIC_PACKET_WORDS ? words : PC_CLASSIC_PACKET_WORDS - 1);
                q->at = (unsigned short)count;
                memcpy(q->w, p + 1, sizeof q->w[0] * q->words);
                ++count;
            }
            if (draw)
                pc_draw_packet(p, 0);
        }
    }
    if (draw)
        pc_frame_hold_layer(PC_LAYER_DEFAULT);
    packet_cursor_set(start); /* (given back: nothing links to them) */
    restyle = 1;
    return count;
}

/* The file menu: MENU7's on currentMenu 7 (the Data screen, the save list after Storage, the game over's LOAD), the
 * title's copy (TITLE 22C.c: LOAD, the clear-data save) while its ranges say so (pc_classic_immediate_screen; the
 * title runs with no menu state of BATTLE's to read). MENUF's uploads: on its screens (currentMenu 15). */
static int immediate_title HUD_HOST;
void pc_classic_immediate_screen(int title) { immediate_title = title; }
static int immediate_screen_of(int kind)
{
    if (kind == PC_HUD_MENUF_LOAD)
        return !immediate_title && (vs_battle_menuState.currentMenu & 0x3F) == 15;
    return immediate_title || (vs_battle_menuState.currentMenu & 0x3F) == 7;
}
void pc_classic_immediate_begin(int kind)
{
    pc_classic_immediate_open(!pc_classic_parity_on() && immediate_screen_of(kind) && pc_hud_honoured(kind)
        && pc_hud_classic_draw);
    if (kind == PC_HUD_MENUF_LOAD) /* (its pixels: the claim's d.image_load handles, in the parity mode too) */
        pc_classic_immediate_keep();
}
void pc_classic_immediate_site(int kind, void* record)
{
    static pc_hud_fields menu_parts[3] HUD_HOST, elements[10] HUD_HOST, menuf_load HUD_HOST;
    static pc_classic_packet lua[PC_CLASSIC_CAPTURE] __attribute__((section(".data.rood_host")));
    const pc_classic_packet* game;
    pc_hud_fields* f;
    int n = pc_classic_immediate_close(&game), amount;
    if (!record || !immediate_screen_of(kind)
        || (kind != PC_HUD_FILE_MENU && kind != PC_HUD_FILE_ELEMENT && kind != PC_HUD_MENUF_LOAD)) {
        pc_classic_immediate_release(1);
        return;
    }
    if (kind == PC_HUD_MENUF_LOAD) { /* MENUF's uploads: none this frame, no element */
        const pc_classic_menuf_load* l = record;
        int uploads = pc_classic_immediate_uploads();
        if (!uploads) {
            pc_classic_immediate_release(1);
            return;
        }
        f = &menuf_load;
        *f = (pc_hud_fields) { 0 };
        f->menuf_load.screen = l->screen, f->menuf_load.phase = l->phase, f->menuf_load.uploads = uploads;
        f->x = 0, f->y = 0, f->w = 320, f->h = 240;
    } else if (kind == PC_HUD_FILE_MENU) {
        const pc_classic_file_menu* m = record;
        typedef char pc_hud_file_menu_agrees[sizeof menu_parts[0].file_menu == sizeof *m ? 1 : -1];
        f = &menu_parts[(unsigned)m->part % 3];
        *f = (pc_hud_fields) { 0 };
        memcpy(&f->file_menu, m, sizeof f->file_menu);
        f->x = 0, f->y = m->part == 0 ? 176 : 0, f->w = 320, f->h = m->part == 0 ? 64 : m->part == 2 ? 176 : 240;
    } else {
        const pc_classic_file_element* e = record;
        typedef char pc_hud_file_element_agrees[sizeof elements[0].file == sizeof *e ? 1 : -1];
        f = &elements[(unsigned)e->id % 10];
        *f = (pc_hud_fields) { 0 };
        memcpy(&f->file, e, sizeof f->file);
        f->x = e->x, f->y = e->y, f->w = e->w, f->h = e->h;
    }
    f->key = f;
    f->kind = kind;
    f->anchor = PC_HUD_ANCHOR_GAME;
    append(f->text, f->text + sizeof f->text, pc_classic_kind_name(kind));
    if (pc_classic_capturing()) {
        pc_classic_capture_game(kind, game, n, pc_vsync_count ? pc_vsync_count() : 0, f->text);
        pc_classic_capture_allocated(kind, n);
    }
    amount = pc_hud_record(f);
    if (pc_classic_parity_on() && !amount) {
        const pc_hud_classic_cmd* cmds;
        const char* why = "no Lua";
        int count = pc_hud_classic_parity_draw ? pc_hud_classic_parity_draw(&cmds, &why) : -1;
        pc_classic_immediate_release(1);
        if (count < 0)
            pc_classic_parity_skip(kind, why);
        else
            pc_classic_parity_compare(kind, lua, immediate_packets(cmds, count, kind, 0, lua, PC_CLASSIC_CAPTURE),
                pc_vsync_count ? pc_vsync_count() : 0);
        return;
    }
    if (amount == 2 && pc_classic_immediate_held()) {
        const pc_hud_classic_cmd* cmds;
        int count = pc_hud_classic_draw ? pc_hud_classic_draw(&cmds) : -1;
        if (count >= 0) {
            pc_classic_immediate_release(0); /* (the game's held back: dropped) */
            immediate_packets(cmds, count, kind, 1, lua, 0); /* (nothing kept: this unit's statics are state) */
            return;
        }
    }
    pc_classic_immediate_release(1); /* the game's own drawing (held back: done now) */
}

/* The classic panels (rood.draw.panel with {classic = true}, the classic look): at the game's frame, just
 * before its ordering table is drawn, each panel's commands become packets in the menus' slot (unk4 - 12) of
 * the table, placed by their anchor (default the left edge: the game's 320 x 240, as the menus). Not a claim:
 * nothing of the game's is suppressed. Only where the table is the scene's (vs_scratch.depthOt below its top),
 * and not in a photo's render. */
extern int pc_photo_rendering __attribute__((weak));
static unsigned long long panel_first HUD_HOST, panel_last HUD_HOST; /* the last frame's panel packets (addresses), RPC hud stats */
void pc_hud_panel_range(unsigned long long* first, unsigned long long* last)
{
    *first = panel_first, *last = panel_last;
}
void pc_hud_panels_classic(void* otag)
{
    const pc_hud_classic_cmd* cmds;
    int cursor = 0, anchor, count;
    unsigned long scene = (unsigned long)vs_scratch.depthOt, top = (unsigned long)otag;
    void* start = packet_cursor();
    if (!pc_hud_classic_panel || (&pc_photo_rendering && pc_photo_rendering))
        return;
    if (!(scene <= top && top - scene < 0x4000u))
        return;
    while ((count = pc_hud_classic_panel(&cursor, &cmds, &anchor)) >= 0)
        if (count > 0) {
            emit_items = emit_placed = 1; /* draw items, placed in the menus' slot by markers (the table is the scene's) */
            classic_packets(cmds, count, anchor, PC_HUD_STATUS, 0);
            emit_items = emit_placed = 0;
        }
    panel_first = panel_last = 0;
    if (packet_cursor() != start) {
        panel_first = (__UINTPTR_TYPE__)start;
        panel_last = (__UINTPTR_TYPE__)packet_cursor();
    }
}
