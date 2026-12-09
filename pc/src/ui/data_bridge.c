/* Modern menus, the native Data screen: the game side (battle builds;
 * data_frame.h).
 *
 * The shell's System > Data row delivers command 7 as before: MAINMENU runs
 * MENU7 (vs_menu7_dataMenu) and MENU7 stays the only state machine: its pad,
 * decisions, sounds, card I/O, cursor memories and every write to the game's
 * settings are the original's. With ui_menus modern and the overlay up the
 * run is framed (260.c, ROOD_PC):
 *   - MENU7 draws nothing (its GPU and text output gated, its logic running);
 *   - its Save / Load chooser (states 5 and 6, a MAINMENU row list) is this
 *     file's list (pc_ui_data_frame_op, in getSelectedRow() + 1's protocol);
 *   - the frame's clicks are goals (ui_data.cpp's mailbox) the planner
 *     (data_plan.c) walks with one pad press a frame while the real pad is
 *     idle (pc_ui_data_frame_inject);
 *   - MENU7's statics are published after every call (menu7_publish, through
 *     260.c's table of pointers, data_menu7.h) into the
 *     model the frame draws (ui_data_draw.cpp).
 *
 * Lifecycle (data_frame.h's model):
 *   off      nothing armed or framed
 *   armed    menu_bridge.c deliver(7): the shell hid for Data; the frame
 *            draws "Reading memory card" until MENU7's first stamp (30
 *            vsyncs at most); MAINMENU keeps the DATA title off screen
 *   framed   vs_menu7_dataMenu state 3 latched this run; the frame draws
 *            while its stamp is at most 8 vsyncs old
 *   end      Back (MENU7 returns 1 from state 13): func_800FAA5C reopens the
 *            top level, pc_ui_menu_open calls pc_ui_data_end (a pending tab
 *            from a tab click or L1 / R1 goes back to the shell); Close
 *            (state 14): currentMenu 7 then 0x7F, pc_ui_menu_heartbeat ends
 *            it; a load: 260.c finishes the frame before the loading screen
 *            (PC_UI_DATA_LOADED), pc_ui_menu_reset forgets it again.
 *
 * The frame writes no game RAM itself: what this file's chooser does is
 * MENU7's state 6's protocol, and the planner's presses are pad words MENU7
 * reads as the player's. Nothing here keeps a pointer into MENU7's heap
 * (MCMAN, the scanned files): the publish is decoded at once. */
#include "common.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/573B8.h"
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "../../../pc/src/game/SLUS_010.40/main.h"
#include "ui_shell.h"
#include "data_menu7.h"
#include "build/assets/MENU/MCMAN.BIN.h"
#include "data_plan.h"
#include <libetc.h>

extern unsigned pc_vsync_count(void) __attribute__((weak));
int pc_ui_text_decode(const unsigned char* text, int max_bytes, char* out, int out_size); /* ui_text.c */
unsigned pc_ui_map_buttons(unsigned pad); /* menu_bridge.c: libetc PAD bits to PC_UI_* */
int pc_ui_shell_step_tab(int dir);        /* ui_shell.cpp */
int pc_room_warp_blocks_saving(void) __attribute__((weak)); /* room_warp.c: the card refuses writes */

static int pending_tab = -1; /* a tab click (or L1 / R1): the shell reopens there */
static int ops_first;        /* the chooser's first frame: nothing taken from the pad */
static int ops_row_set;      /* the chooser's row was placed this run */
static int last_card;        /* the card rows' cursor last seen (1, 2) */
static int card_memory = 1;  /* where MENU7 starts its card rows (the auto-advance's target) */
static int call_input;       /* this call's pad (real or injected) was not idle: its publish settles */

static unsigned now(void) { return pc_vsync_count ? pc_vsync_count() : 0; }

static void zero(void* p, unsigned n)
{
    unsigned char* b = p;
    while (n--)
        *b++ = 0;
}

static void decode(const unsigned char* text, int max_bytes, char* out, int size)
{
    out[0] = 0;
    if (text)
        pc_ui_text_decode(text, max_bytes, out, size);
}

/* vs_battle_getMapCompletion (146C.c) on a copy: its roomFlags[1] fix-up
 * stays out of the game's RAM (as map_bridge.c's). */
static int completion(void)
{
    int flags[16];
    int i, j, value = 0;
    for (i = 0; i < 16; ++i)
        flags[i] = vs_main_mapStatus.roomFlags[i];
    if (flags[1] & 0x800000)
        flags[1] |= 0x400000;
    for (i = 0; i < 16; ++i)
        for (j = 0; j < 32; ++j)
            if (flags[i] & vs_battle_mapCompletionFlags[i] & (1 << j))
                ++value;
    return value * 100 / 361;
}

/* This journey (read only): what a save now would record. */
static void fill_journey(pc_ui_data_model* m)
{
    m->hp = vs_state_ashleySnapshot.stats.currentHP;
    m->hp_max = vs_state_ashleySnapshot.stats.maxHP;
    m->mp = vs_state_ashleySnapshot.stats.currentMP;
    m->mp_max = vs_state_ashleySnapshot.stats.maxMP;
    m->map = completion();
    m->saves = vs_main_settings.cumulativeSaveCount;
    m->play_h = vs_main_gametime.t.h;
    m->play_m = vs_main_gametime.t.m;
    m->play_s = vs_main_gametime.t.s;
    m->warp_blocked = pc_room_warp_blocks_saving && pc_room_warp_blocks_saving();
}

static void begin_model(pc_ui_data_model* m)
{
    zero(m, sizeof *m);
    m->card_status[0] = m->card_status[1] = -1;
    m->card = m->file = m->cancelled = -1;
    pending_tab = -1;
    ops_first = ops_row_set = last_card = 0;
    pc_ui_data_reset_mailbox();
}

/* menu_bridge.c deliver(7): the shell hid for Data. */
void pc_ui_data_arm(void)
{
    pc_ui_data_model* m = pc_ui_data_state();
    begin_model(m);
    m->armed = 1;
    m->armed_vsync = now();
    m->phase = PC_UI_DATA_PH_BUSY;
    fill_journey(m);
}

int pc_ui_data_armed(void) { return pc_ui_data_state()->armed; }

int pc_ui_data_on(void)
{
    pc_ui_data_model* m = pc_ui_data_state();
    return m->armed || m->framed;
}

int pc_ui_data_end(void)
{
    int t = pending_tab;
    pc_ui_data_model* m = pc_ui_data_state();
    if (!m->armed && !m->framed)
        return -1;
    begin_model(m);
    return t;
}

void pc_ui_data_forget(void) { pc_ui_data_end(); }

/* The Container's save list: MENU7's _showSaveMenu(2) in container_bridge.c's
 * framed run, on this model (framed, never armed: no chooser, no tabs). */
void pc_ui_data_container_begin(int run)
{
    pc_ui_data_model* m = pc_ui_data_state();
    begin_model(m);
    m->container = 1;
    m->framed = 1;
    m->run = run;
    m->stamped = 1;
    m->stamp = now();
    m->state = 8;
    m->op = 1;
    m->save_ok = m->at_point = 1;
    m->phase = PC_UI_DATA_PH_BUSY;
    fill_journey(m);
}

void pc_ui_data_container_end(void)
{
    pc_ui_data_model* m = pc_ui_data_state();
    if (m->container)
        begin_model(m);
}

int pc_ui_data_container_on(void) { return pc_ui_data_state()->container; }

int pc_ui_data_busy(void)
{
    pc_ui_data_model* m = pc_ui_data_state();
    return m->framed && !m->finished && m->state >= 7 && m->state <= 10 && m->phase == PC_UI_DATA_PH_BUSY;
}

int pc_ui_data_frame_begin(int run)
{
    pc_ui_data_model* m = pc_ui_data_state();
    if (!m->armed)
        return 0;
    m->armed = 0;
    m->framed = 1;
    m->run = run;
    m->stamped = 1;
    m->stamp = now();
    m->state = 3;
    m->phase = PC_UI_DATA_PH_BUSY;
    return 1;
}

int pc_ui_data_framed(int run)
{
    pc_ui_data_model* m = pc_ui_data_state();
    return m->framed && m->run == run;
}

void pc_ui_data_frame_stamp(int state)
{
    pc_ui_data_model* m = pc_ui_data_state();
    if (!m->framed || m->finished)
        return;
    m->stamped = 1;
    m->stamp = now();
    m->state = state;
}

void pc_ui_data_frame_finish(int code)
{
    pc_ui_data_model* m = pc_ui_data_state();
    if (!m->framed)
        return;
    if (code == PC_UI_DATA_LOADED) {
        /* the jump's loading screen comes next: nothing of the frame over it */
        begin_model(m);
        return;
    }
    m->finished = 1;
    m->finish_code = code;
    m->ops_open = 0;
    pc_ui_data_reset_mailbox();
}

static unsigned pad_bits(unsigned press)
{
    unsigned pad = 0;
    if (press & PC_UI_DATA_PRESS_UP)
        pad |= PADLup;
    if (press & PC_UI_DATA_PRESS_DOWN)
        pad |= PADLdown;
    if (press & PC_UI_DATA_PRESS_CIRCLE)
        pad |= PADRright;
    if (press & PC_UI_DATA_PRESS_CROSS)
        pad |= PADRdown;
    return pad;
}

void pc_ui_data_frame_inject(unsigned* pressed, int* repeat)
{
    pc_ui_data_model* m = pc_ui_data_state();
    pc_ui_data_goal* g = pc_ui_data_goal_slot();
    pc_ui_data_snap s;
    unsigned press = 0, real = pc_ui_map_buttons(*pressed);
    int r;
    if (!m->framed || m->finished)
        return;
    s.phase = m->published ? m->phase : PC_UI_DATA_PH_BUSY;
    s.card = m->card;
    s.file = m->file;
    s.cancelled = m->cancelled;
    s.real = *pressed != 0 || *repeat != 0;
    s.settling = m->settling;
    r = pc_ui_data_plan(&s, g, &press);
    if (r == PC_UI_DATA_PLAN_DROPPED && !s.real)
        ++m->expired;
    /* L1 / R1 in the card rows or the file list (MENU7 ignores them): back
     * out to the chooser, then that tab (the Container's save list has no tabs) */
    if (!m->container && (real & (PC_UI_TAB_PREV | PC_UI_TAB_NEXT))
        && (s.phase == PC_UI_DATA_PH_CARD || s.phase == PC_UI_DATA_PH_FILES)) {
        zero(g, sizeof *g);
        g->kind = PC_UI_DATA_GOAL_TAB;
        g->a = pc_ui_shell_step_tab(real & PC_UI_TAB_NEXT ? 1 : -1);
        g->cool = 1; /* this frame is the player's */
    }
    /* the card rows: MENU7 swaps them on Up / Down only; Left / Right swap
     * them too (4:3 draws the two cards side by side in the header) */
    if (s.phase == PC_UI_DATA_PH_CARD && !(*repeat & (PADLup | PADLdown)) && (*repeat & (PADLleft | PADLright)))
        *repeat |= PADLup;
    /* a Yes / No prompt: MENU7 toggles it on Up / Down only (260.c _promptConfirm);
     * the native dialog lays Yes and No side by side, so Left goes to Yes and
     * Right to No (one toggle when it moves the focus, nothing at the edge) */
    if (s.phase == PC_UI_DATA_PH_PROMPT && !(*repeat & (PADLup | PADLdown))
        && (*repeat & (PADLleft | PADLright))) {
        int to = (*repeat & PADLleft) ? 0 : 1; /* MENU7's cancelled: 0 Yes, 1 No */
        if (!(*repeat & PADLleft && *repeat & PADLright) && s.cancelled != to)
            *repeat |= PADLup;
    }
    if (r == PC_UI_DATA_PLAN_PRESS && !s.real) {
        *pressed = pad_bits(press);
        *repeat = (int)pad_bits(press);
        ++m->presses;
    }
    if (!s.real && g->kind)
        ++m->injected_frames;
    call_input = *pressed != 0 || *repeat != 0;
}

void pc_ui_data_frame_ops(int save_ok, int at_point, int in_battle)
{
    pc_ui_data_model* m = pc_ui_data_state();
    if (!m->framed)
        return;
    m->save_ok = save_ok;
    m->at_point = at_point;
    m->in_battle = in_battle;
    m->ops_open = 1;
    ops_first = 1;
    if (!ops_row_set) { /* a new run: Save when it can, else Load; back from a flow: the row it left */
        m->ops_row = save_ok && !m->warp_blocked ? 0 : 1;
        ops_row_set = 1;
    }
}

static int can_save(const pc_ui_data_model* m) { return m->save_ok && !m->warp_blocked; }

/* The goal for the card rows after a click on Save or Load: MENU7's own
 * start row (the auto-advance; a message or a prompt on the way stops it). */
static void advance(void)
{
    pc_ui_data_goal* g = pc_ui_data_goal_slot();
    zero(g, sizeof *g);
    g->kind = PC_UI_DATA_GOAL_CARD;
    g->a = card_memory;
    g->automatic = 1;
}

int pc_ui_data_frame_op(void)
{
    pc_ui_data_model* m = pc_ui_data_state();
    pc_ui_data_goal* g = pc_ui_data_goal_slot();
    unsigned pressed = pc_ui_map_buttons(vs_main_buttonsPressed.all);
    unsigned repeat = pc_ui_map_buttons(vs_main_buttonRepeat) | pressed;
    int row = m->ops_row;
    if (!m->framed || m->finished)
        return 0;
    m->ops_open = 1;
    if (ops_first) { /* the first pass: the player picks (a click already posted counts) */
        ops_first = 0;
        pressed = repeat = 0;
    }
    /* the frame's goal (the planner left it for this list) */
    if (g->kind == PC_UI_DATA_GOAL_OP || g->kind == PC_UI_DATA_GOAL_BACK || g->kind == PC_UI_DATA_GOAL_CLOSE
        || g->kind == PC_UI_DATA_GOAL_TAB) {
        int kind = g->kind, a = g->a;
        zero(g, sizeof *g);
        if (kind == PC_UI_DATA_GOAL_OP) {
            if (a != 1 && a != 2)
                return 0;
            m->ops_row = a - 1;
            if (a == 1 && !can_save(m)) {
                vs_battle_playInvalidSfx();
                return 0;
            }
            vs_battle_playMenuSelectSfx();
            m->ops_open = 0;
            advance();
            m->op = a;
            return a;
        }
        vs_battle_playMenuLeaveSfx();
        m->ops_open = 0;
        if (kind == PC_UI_DATA_GOAL_TAB) {
            pending_tab = a;
            return -1;
        }
        return kind == PC_UI_DATA_GOAL_CLOSE ? -2 : -1;
    }
    if (pressed & (PC_UI_TAB_PREV | PC_UI_TAB_NEXT)) {
        vs_battle_playMenuLeaveSfx();
        pending_tab = pc_ui_shell_step_tab(pressed & PC_UI_TAB_NEXT ? 1 : -1);
        m->ops_open = 0;
        return -1;
    }
    if (pressed & PC_UI_EXIT) { /* Triangle: the menu closes */
        vs_battle_playMenuLeaveSfx();
        m->ops_open = 0;
        return -2;
    }
    if (pressed & PC_UI_BACK) {
        vs_battle_playMenuLeaveSfx();
        m->ops_open = 0;
        return -1;
    }
    if (pressed & PC_UI_CONFIRM) {
        if (row == 0 && !can_save(m)) {
            vs_battle_playInvalidSfx();
            return 0;
        }
        vs_battle_playMenuSelectSfx();
        m->ops_open = 0;
        m->op = row + 1;
        return row + 1;
    }
    if (repeat & (PC_UI_UP | PC_UI_DOWN | PC_UI_LEFT | PC_UI_RIGHT)) {
        m->ops_row = 1 - row;
        vs_battle_playMenuChangeSfx();
    }
    return 0;
}

void pc_ui_data_frame_publish(const pc_ui_data_game* g)
{
    pc_ui_data_model* m = pc_ui_data_state();
    int i, saves;
    if (!m->framed || m->finished)
        return;
    m->published = 1;
    m->state = g->state;
    m->op = g->state == 7 || g->state == 8 ? 1 : g->state == 9 || g->state == 10 ? 2 : 0;
    m->data_not_saved = g->data_not_saved;
    m->container_empty = g->container_empty;
    m->cursor_xy = g->cursor_xy;
    m->elements_active = g->elements_active;
    m->list_up = g->list_up;
    m->page = g->list_up ? (72 - g->list_y0) / 40 : 0;
    /* handleInput lays elements 5..9 out from the page before it reads Up /
     * Down: a press that pages the list publishes the new cursor over the old
     * page. The planner waits this publish out (the file reads one behind). */
    m->settling = call_input;
    call_input = 0;
    pc_ui_data_decode(g->cursor_xy, g->list_y0, &m->card, &m->file, &m->cancelled);
    m->msg = g->msg;
    m->msg_off = g->msg_off;
    decode(g->msg_text, PC_UI_DATA_TEXT, m->msg_text, sizeof m->msg_text);
    m->progress_counter = g->progress_counter;
    m->progress_x = g->progress_x;
    m->progress_target = g->progress_target;
    m->fade = g->fade;
    m->phase = pc_ui_data_phase(g->state, g->elements_active, g->progress_counter, g->fade, g->cursor_xy, g->msg);
    m->prompt = m->phase == PC_UI_DATA_PH_PROMPT ? pc_ui_data_msg_prompt(g->msg) : PC_UI_DATA_PROMPT_NONE;
    m->gated += (unsigned)g->gated;
    card_memory = g->card_memory == 2 ? 2 : 1;
    m->location = g->location;
    decode(g->location_name, 64, m->location_name, sizeof m->location_name);
    if (g->state == 6)
        m->card_sel = 0;
    /* the card MENU7 checks: the card rows' cursor when "checking" shows */
    if (m->phase == PC_UI_DATA_PH_CARD) {
        last_card = m->card;
        m->card_sel = 0;
    }
    if (g->msg == PC_UI_DATA_MSG_CHECKING && last_card)
        m->card_sel = last_card;
    m->files_valid = g->files_valid;
    if (g->files_valid) {
        saves = 0;
        for (i = 0; i < PC_UI_DATA_FILES; ++i) {
            const pc_ui_data_file_game* s = &g->files[i];
            pc_ui_data_file* f = &m->files[i];
            f->state = s->state;
            f->generation = s->generation;
            f->h = s->h, f->m = s->m, f->s = s->s;
            f->saves = s->saves;
            f->hp = s->hp, f->hp_max = s->hp_max, f->mp = s->mp, f->mp_max = s->mp_max;
            f->location = s->location, f->clear = s->clear, f->map = s->map;
            f->current = g->current == i + 1;
            f->newest = s->state >= 3 && g->newest == i;
            decode(s->name, 64, f->name, sizeof f->name);
            saves += s->state >= 3;
        }
        m->current = g->current;
        m->newest = g->newest;
        if (m->card_sel)
            m->card_status[m->card_sel - 1] = saves;
    } else {
        zero(m->files, sizeof m->files);
        m->current = 0;
        m->newest = 0;
    }
    if (m->card_sel && g->msg == PC_UI_DATA_MSG_INSERT_ERROR)
        m->card_status[m->card_sel - 1] = -2;
    if (m->card_sel && g->msg == PC_UI_DATA_MSG_NO_DATA && !g->files_valid)
        m->card_status[m->card_sel - 1] = 0;
    if (g->state != 6)
        m->ops_open = 0;
    fill_journey(m);
}

/* ---- MENU7's statics (260.c _pcStatics, data_menu7.h) ---- */

static const pc_ui_data_menu7* m7; /* this call's table (set by every begin and every shared publish) */
static unsigned real_pressed;      /* the real pad over this call */
static int real_repeat;

/* MENU7's message (_memoryCardMessage) by its MCMAN offset. */
static int menu7_message(int offset)
{
    switch (offset) {
    case VS_MCMAN_BIN_OFFSET_selectSlot: return PC_UI_DATA_MSG_SELECT_SLOT;
    case VS_MCMAN_BIN_OFFSET_checking: return PC_UI_DATA_MSG_CHECKING;
    case VS_MCMAN_BIN_OFFSET_insertError: return PC_UI_DATA_MSG_INSERT_ERROR;
    case VS_MCMAN_BIN_OFFSET_emptyCard: return PC_UI_DATA_MSG_EMPTY_CARD;
    case VS_MCMAN_BIN_OFFSET_saveFailed: return PC_UI_DATA_MSG_SAVE_FAILED;
    case VS_MCMAN_BIN_OFFSET_loadfailed: return PC_UI_DATA_MSG_LOAD_FAILED;
    case VS_MCMAN_BIN_OFFSET_selectFile: return PC_UI_DATA_MSG_SELECT_FILE;
    case VS_MCMAN_BIN_OFFSET_fileCorruptDescription: return PC_UI_DATA_MSG_FILE_CORRUPT;
    case VS_MCMAN_BIN_OFFSET_saving: return PC_UI_DATA_MSG_SAVING;
    case VS_MCMAN_BIN_OFFSET_loading: return PC_UI_DATA_MSG_LOADING;
    case VS_MCMAN_BIN_OFFSET_saved: return PC_UI_DATA_MSG_SAVED;
    case VS_MCMAN_BIN_OFFSET_loaded: return PC_UI_DATA_MSG_LOADED;
    case VS_MCMAN_BIN_OFFSET_removed: return PC_UI_DATA_MSG_REMOVED;
    case VS_MCMAN_BIN_OFFSET_accessing0: return PC_UI_DATA_MSG_ACCESSING0;
    case VS_MCMAN_BIN_OFFSET_accessing1: return PC_UI_DATA_MSG_ACCESSING1;
    case VS_MCMAN_BIN_OFFSET_containerWarn: return PC_UI_DATA_MSG_CONTAINER_WARN;
    case VS_MCMAN_BIN_OFFSET_formatPrompt: return PC_UI_DATA_MSG_FORMAT_PROMPT;
    case VS_MCMAN_BIN_OFFSET_formatting: return PC_UI_DATA_MSG_FORMATTING;
    case VS_MCMAN_BIN_OFFSET_formatFailed: return PC_UI_DATA_MSG_FORMAT_FAILED;
    case VS_MCMAN_BIN_OFFSET_formatCancelled: return PC_UI_DATA_MSG_FORMAT_CANCELLED;
    case VS_MCMAN_BIN_OFFSET_overwritePrompt: return PC_UI_DATA_MSG_OVERWRITE_PROMPT;
    case VS_MCMAN_BIN_OFFSET_noData: return PC_UI_DATA_MSG_NO_DATA;
    case VS_MCMAN_BIN_OFFSET_cardFull: return PC_UI_DATA_MSG_CARD_FULL;
    case VS_MCMAN_BIN_OFFSET_containerWarnDataLoss: return PC_UI_DATA_MSG_CONTAINER_LOSS;
    default: return PC_UI_DATA_MSG_OTHER;
    }
}

/* A location's name (_drawFileMenuElement's indexing: the save points, then
 * the containers from 0x40), or none. */
static const unsigned char* menu7_location_name(const unsigned short* table, int location)
{
    if (location < 0 || location + VS_MCMAN_BIN_INDEX_saveLocations > VS_MCMAN_BIN_INDEX_containerLocations + 31)
        return NULL;
    return (const unsigned char*)&table[table[location + VS_MCMAN_BIN_INDEX_saveLocations]];
}

/* MENU7's statics after a framed call, by value (no writes). The heap-backed
 * ones (the text table, the scanned files) only while MCMAN is loaded (states
 * 5 to 14: _initMemcard done, _shutdownMemcard not yet); the flows' statics
 * (the cursor, the message, the elements, the progress) only inside a flow
 * (7 to 10: _initFileMenu ran for it). */
static void menu7_publish(int state);
void pc_ui_data_menu7_publish(const pc_ui_data_menu7* m, int state)
{
    m7 = m;
    menu7_publish(state);
}

static void menu7_publish(int state)
{
    const pc_ui_data_menu7_element* elements = (const pc_ui_data_menu7_element*)m7->elements;
    const unsigned short* table = *m7->text_table;
    const char* message = *m7->message;
    pc_ui_data_game g;
    int loaded = state >= 5 && state <= 14;
    int flow = state >= 7 && state <= 10;
    int i;

    zero(&g, sizeof g);
    g.state = state;
    g.data_not_saved = *m7->data_not_saved;
    g.container_empty = (*(int*)&vs_main_settings >> 4) & 1;
    g.msg_off = -1;
    g.card_memory = vs_main_settings.cursorMemory != 0 ? vs_menu_frameworkMenuMemory.optionsRow[3] + 1 : 1;
    g.gated = *m7->gated;
    *m7->gated = 0;
    if (loaded) {
        g.location = (u_char)vs_menu_saveLocationId;
        g.location_name = menu7_location_name(table, g.location);
    }
    if (flow) {
        int counter = *m7->progress_counter;
        int position = *m7->progress_position;
        g.cursor_xy = *m7->cursor_xy;
        g.elements_active = m7->elements_active();
        g.list_up = (state == 8 || state == 10) && elements[5].state != 0;
        g.list_y0 = elements[5].y;
        if (message != 0) {
            g.msg_off = (const unsigned short*)message - table;
            g.msg = menu7_message(g.msg_off);
            g.msg_text = (const unsigned char*)message;
        }
        g.progress_counter = counter;
        g.progress_target = *m7->progress_target;
        if (counter > 0) {
            g.progress_x = position
                + m7->progress_div(((counter - *m7->progress_previous)
                                       * ((*m7->error_offset * 20) - (position - 320))),
                    *m7->progress_target);
        }
        g.fade = *m7->fade;
        g.files_valid = g.list_up;
    }
    if (g.files_valid) {
        const pc_ui_data_menu7_file* files = *(const pc_ui_data_menu7_file* const*)m7->files;
        for (i = 0; i < PC_UI_DATA_FILES; ++i) {
            const pc_ui_data_menu7_file* info = &files[i];
            pc_ui_data_file_game* f = &g.files[i];
            f->state = info->slot_state;
            f->generation = info->generation;
            f->h = info->game_time.t.h;
            f->m = info->game_time.t.m;
            f->s = info->game_time.t.s;
            f->saves = info->saves;
            f->hp = info->hp;
            f->hp_max = info->hp_max;
            f->mp = info->mp;
            f->mp_max = info->mp_max;
            f->location = (u_char)info->location;
            f->clear = (u_char)info->clear;
            f->map = (u_char)info->map;
            f->name = f->state >= 3 ? menu7_location_name(table, f->location) : NULL; /* slotStateInUse */
        }
        g.current = m7->current_save();
        g.newest = (int)m7->newest_save();
    }
    pc_ui_data_frame_publish(&g);
}

void pc_ui_data_call_begin(const pc_ui_data_menu7* m, int entry)
{
    m7 = m;
    real_pressed = vs_main_buttonsPressed.all;
    real_repeat = vs_main_buttonRepeat;
    if (entry == 3)
        *m->framed = pc_ui_data_frame_begin(++*m->run);
    /* a save state that brings the latch back without the host's frame runs
     * the rest of the run original */
    if (*m->framed && !pc_ui_data_framed(*m->run))
        *m->framed = 0;
    *m->no_draw = *m->framed;
    if (*m->framed) {
        pc_ui_data_frame_stamp(entry);
        pc_ui_data_frame_inject(&vs_main_buttonsPressed.all, &vs_main_buttonRepeat);
    }
}

int pc_ui_data_call_end(int entry, int state, int r)
{
    vs_main_buttonsPressed.all = real_pressed;
    vs_main_buttonRepeat = real_repeat;
    if (*m7->framed) {
        menu7_publish(state);
        if (r != 0) {
            pc_ui_data_frame_finish(entry == 14 ? PC_UI_DATA_CLOSED : PC_UI_DATA_BACK);
            *m7->framed = 0;
        }
    }
    *m7->no_draw = 0;
    return r;
}

void pc_ui_data_call_loading(void)
{
    if (!m7)
        return;
    if (*m7->framed) {
        pc_ui_data_frame_finish(PC_UI_DATA_LOADED);
        *m7->framed = 0;
        vs_main_buttonsPressed.all = real_pressed;
        vs_main_buttonRepeat = real_repeat;
    }
    *m7->no_draw = 0;
}

int pc_ui_data_call(const pc_ui_data_menu7* t, unsigned char* state, pc_ui_menu7_fn menu)
{
    int entry = *state, r;
    pc_ui_data_call_begin(t, entry);
    r = menu(state);
    return pc_ui_data_call_end(entry, *state, r);
}
