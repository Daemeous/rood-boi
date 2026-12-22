/* Overlay modules: restart an overlay's native data on every load (overlay_module.h).
 *
 * On the PS1 an overlay's statics live inside its image, so each disc load
 * (e.g. MAINMENU.PRG at every menu open) brings them back to their initial
 * values. Natively compiled, they sit in host .data/.bss and would persist.
 * build_boot.py moves each overlay's .data/.bss into its own sections and
 * generates the module table pc_overlay_modules[] from their bounds; here the
 * default init takes the initial .data at startup and the default reset puts
 * it back (and clears .bss) whenever the game opens the module (main.c
 * vs_main_openOverlay, called by each overlay's loader once its load is in). A module's own init/reset replaces
 * the default (none does yet: the one thing that was logic, the resident flag, follows from the module's kind). */
#include "overlay_module.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void pc_unimplemented(const char*) __attribute__((noreturn));

extern int pc_asset_find(const char*); /* asset_catalog.c */
static int* asset_of; /* per module: its file's asset id (the loader names a file by it) */
static char** snapshots; /* per module: its initial .data (shared by byte-identical copies) */

/* The plain-statics default: the initial .data, taken once; put back with .bss zeroed. */
static void statics_init(int i, size_t* bytes)
{
    const struct pc_overlay_module* o = &pc_overlay_modules[i];
    /* Byte-identical overlay copies share one region: share its snapshot. */
    for (int j = 0; j < i && !snapshots[i]; j++)
        if (pc_overlay_modules[j].data_start == o->data_start)
            snapshots[i] = snapshots[j];
    if (!snapshots[i] && o->data_end > o->data_start) {
        snapshots[i] = malloc(o->data_end - o->data_start);
        if (!snapshots[i])
            pc_unimplemented("overlay statics snapshot");
        memcpy(snapshots[i], o->data_start, o->data_end - o->data_start);
        *bytes += o->data_end - o->data_start;
    }
}

static void statics_reset(int i)
{
    const struct pc_overlay_module* o = &pc_overlay_modules[i];
    if (o->data_end > o->data_start)
        memcpy(o->data_start, snapshots[i], o->data_end - o->data_start);
    memset(o->bss_start, 0, o->bss_end - o->bss_start);
}

void pc_overlay_modules_init(void)
{
    int count = pc_overlay_modules_count ? pc_overlay_modules_count : 1;
    snapshots = calloc(count, sizeof *snapshots);
    asset_of = calloc(count, sizeof *asset_of);
    if (!snapshots || !asset_of) {
        perror("overlay modules");
        exit(1);
    }
    for (int i = 0; i < pc_overlay_modules_count; i++)
        if ((asset_of[i] = pc_asset_find(pc_overlay_modules[i].path)) < 0)
            pc_unimplemented("overlay file missing from the asset catalog");
    size_t bytes = 0;
    for (int i = 0; i < pc_overlay_modules_count; i++) {
        if (pc_overlay_modules[i].init)
            pc_overlay_modules[i].init();
        else
            statics_init(i, &bytes);
    }
    fprintf(stderr, "[overlay] %d overlay modules, %zu bytes of initial statics\n", pc_overlay_modules_count, bytes);
}

/* The module row of overlay file `asset`, -1 for a file that is no overlay. */
static int row_of(int asset)
{
    for (int i = 0; i < pc_overlay_modules_count; i++)
        if (asset_of && asset_of[i] == asset)
            return i;
    return -1;
}

/* What overlay file `asset` is (enum pc_overlay_kind), 0 for a file that is no overlay: the reader copies nothing of an overlay's
 * file but the main menu's background. */
int pc_overlay_kind_of(int asset)
{
    int i = row_of(asset);
    return i < 0 ? 0 : pc_overlay_modules[i].kind;
}

/* The start of the overlay whose file is `asset` (main.c vs_main_openOverlay): its statics restart, as reloading its image did on
 * the PS1. Returns its kind; 0 for an effect plug-in file that is no module (it has no statics of its own to restart). */
int pc_module_open(int asset)
{
    int i = row_of(asset);
    if (i < 0)
        return 0;
    const struct pc_overlay_module* o = &pc_overlay_modules[i];
    fprintf(stderr, "[overlay] open %s\n", o->path);
    if (snapshots) {
        if (o->reset)
            o->reset();
        else
            statics_reset(i);
    }
    return o->kind;
}
