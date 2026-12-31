/* Save state slots for players, as in an emulator, while the setting
 * save_states is on (off by default): the bound keys or gamepad buttons
 * (boot_controller.h PC_BIND_STATE_*: by default F5 saves the current slot,
 * F9 loads it, F6 / F7 choose the slot, 1-10) act on
 * pc/save/states/slot<N>.snap (ROOD_STATES_DIR: another folder, a test's own; snapshot.c's format). A state loads in the
 * build that made it only (snapshot.c: the code key), so an update of the
 * game makes older states unloadable; the memory cards are not part of a
 * state.
 *
 * A host unit (build_boot.py HOST_UNITS): the engine's input calls in
 * (pc_savestate_actions: boot_window.c's keys, boot_gamepad.c's buttons);
 * the press only asks, and the save or load happens in the next vsync's
 * pc_tick (dev_rpc.c's poll calls pc_savestate_poll), where the game's stack
 * is at the vsync boundary. A load replaces the running game in place
 * (pc_snapshot_load_now) and does not return. What happened is a notice
 * (pc_savestate_notice): savestate_notice.cpp makes it the HUD element
 * "notice" (pc/src/hud), which rood.hud draws. */
#include "platform.h"
#include "game_clock.h" /* game time: pc_clock_seconds */
#include "snapshot.h"    /* PC_SNAPSHOT_NOT_NOW */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern int pc_snapshot_available(void);                                 /* snapshot.c */
extern int pc_snapshot_point(const char* path, char* error, int size);  /* snapshot.c */
extern int pc_snapshot_load_now(const char* path, char* error, int size);
extern int pc_snapshot_check(const char* path, char* why, int size);

/* settings save_states (project_settings.cpp): the keys act only while on; off, a press says so. */
int pc_save_states;

#define SLOTS 10
#define NOTICE_SECONDS 2.5
enum { ACTION_SAVE = 1, ACTION_LOAD = 2, ACTION_PREV = 4, ACTION_NEXT = 8 }; /* PC_BIND_STATE_* order */
static int slot = 1;
static enum { NONE, SAVE, LOAD } request;
/* A line and how long it has shown. Wall clock: the vsync count is the game's (a load moves it). */
struct line {
    char text[32]; /* fits the HUD's element text (hud.h PC_HUD_TEXT) */
    double shown, last; /* seconds; when it was last looked at */
    int slot;
};
static struct line notice; /* what a save state key did: at once, a menu open or not */
static struct line news;   /* the field's (rood.hud.notice): waits, its time stopped, while a menu is open or a notice shows */
extern int pc_battle_field_menu_open(void) __attribute__((weak)); /* weapon_slots.c */
extern int pc_ui_menu_active(void) __attribute__((weak));         /* menu_bridge.c */

static double now_seconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static void say(const char* fmt, int n)
{
    snprintf(notice.text, sizeof notice.text, fmt, n);
    notice.shown = 0;
    notice.last = now_seconds();
    notice.slot = n;
    fprintf(stderr, "[savestate] %s\n", notice.text);
}

/* A line of the port's own news, from elsewhere (rood.hud.notice). */
void pc_savestate_notice_say(const char* text)
{
    snprintf(news.text, sizeof news.text, "%s", text);
    news.shown = 0;
    news.last = now_seconds();
    fprintf(stderr, "[notice] %s\n", news.text);
}

static void slot_path(char* out, size_t size)
{
    const char* folder = getenv("ROOD_STATES_DIR");
    snprintf(out, size, "%.480s/slot%d.snap", folder && *folder ? folder : "pc/save/states", slot);
}

/* "Slot 3: 10-19 14:32", "Slot 3: empty", or that it cannot load. */
static void describe_slot(void)
{
    char path[512], why[160];
    slot_path(path, sizeof path);
    struct stat st;
    if (stat(path, &st)) {
        say("Slot %d: empty", slot);
    } else if (!pc_snapshot_check(path, why, (int)sizeof why)) {
        say("Slot %d: another version", slot);
    } else {
        char when[16] = "", fmt[32];
        time_t t = st.st_mtime;
        struct tm* tm = localtime(&t);
        if (tm)
            strftime(when, sizeof when, "%m-%d %H:%M", tm);
        snprintf(fmt, sizeof fmt, "Slot %%d: %s", when);
        say(fmt, slot);
    }
}

/* The engine's input: the save state actions pressed now (bit n: PC_BIND_STATE_FIRST + n). */
void pc_savestate_actions(unsigned bits)
{
    if (!bits)
        return;
    if (!pc_save_states) { /* (a press: the keys report a press once, not its repeats) */
        say("Enable save states in Options", 0); /* (Options > Gameplay > Save states; the notice holds 31 characters) */
        return;
    }
    if (!pc_snapshot_available()) {
        say("Save states unavailable", 0);
        return;
    }
    if (bits & (ACTION_PREV | ACTION_NEXT)) {
        if (bits & ACTION_PREV)
            slot = slot == 1 ? SLOTS : slot - 1;
        if (bits & ACTION_NEXT)
            slot = slot == SLOTS ? 1 : slot + 1;
        describe_slot();
    }
    if (bits & ACTION_SAVE) {
        request = SAVE;
        say("Saving to slot %d...", slot);
    } else if (bits & ACTION_LOAD) {
        request = LOAD;
        say("Loading slot %d...", slot);
    }
}

/* dev_rpc.c's poll, inside pc_tick at the vsync boundary. */
void pc_savestate_poll(void)
{
    if (request == NONE)
        return;
    int what = request;
    request = NONE;
    char path[512], error[256];
    slot_path(path, sizeof path);
    if (what == SAVE) {
        const int status = pc_snapshot_point(path, error, (int)sizeof error);
        if (status == 0)
            say("Saved to slot %d", slot);
        else if (status == PC_SNAPSHOT_NOT_NOW) /* (the title's and a load's moments: D4) */
            say("Can't save state here", 0);
        else {
            fprintf(stderr, "[savestate] slot %d not saved: %s\n", slot, error);
            say("Slot %d not saved", slot);
        }
        return;
    }
    struct stat st;
    if (stat(path, &st)) {
        say("Slot %d is empty", slot);
        return;
    }
    if (!pc_snapshot_check(path, error, (int)sizeof error)) {
        fprintf(stderr, "[savestate] slot %d: %s\n", slot, error);
        say("Slot %d: another version", slot);
        return;
    }
    say("Loaded slot %d", slot); /* shown after the load: this notice is host state */
    pc_snapshot_load_now(path, error, (int)sizeof error); /* does not return when it loads */
    fprintf(stderr, "[savestate] slot %d not loaded: %s\n", slot, error);
    say("Slot %d not loaded", slot);
}

/* Whether a line shows now; its time goes on unless it waits. */
static int shows(struct line* l, int waits)
{
    double now = now_seconds();
    if (!waits)
        l->shown += now - l->last;
    l->last = now;
    return l->text[0] && !waits && l->shown < NOTICE_SECONDS;
}

/* savestate_notice.cpp, every presented frame: the notice shown now (1), its text, slot, age and life in fields. */
int pc_savestate_notice(char* text, int size, int* slot_out, int* age, int* life)
{
    int menu = (pc_battle_field_menu_open && pc_battle_field_menu_open()) || (pc_ui_menu_active && pc_ui_menu_active());
    int state = shows(&notice, 0);
    if (!shows(&news, menu || state) && !state)
        return 0;
    const struct line* l = state ? &notice : &news;
    snprintf(text, (size_t)size, "%s", l->text);
    *slot_out = l->slot;
    /* A HUD element's age and life are in fields (game_clock.h); the notice's are its real seconds counted so. */
    *age = (int)pc_clock_fields(l->shown);
    *life = (int)(pc_clock_fields(NOTICE_SECONDS) + 0.5);
    return 1;
}
