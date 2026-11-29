/* Overlay statics: restart an overlay's native data on every load.
 *
 * On the PS1 an overlay's statics live inside its image, so each disc load
 * (e.g. MAINMENU.PRG at every menu open) brings them back to their initial
 * values. Natively compiled, they sit in host .data/.bss and would persist.
 * build_boot.py moves each overlay's .data/.bss into its own sections and
 * generates pc_overlay_statics[] from their bounds; here the initial .data
 * is snapshotted at startup and restored (and .bss cleared) whenever the
 * game's loader (main.c _diskInitRead) completes the read of that overlay file. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct pc_overlay_statics {
    const char* path; /* file on the disc, e.g. "MENU/MAINMENU.PRG" */
    char *data_start, *data_end, *bss_start, *bss_end;
};
extern const struct pc_overlay_statics pc_overlay_statics[];
extern const int pc_overlay_statics_count;
extern void pc_unimplemented(const char*) __attribute__((noreturn));

extern int pc_asset_find(const char*); /* asset_catalog.c */
static int* asset_of; /* per file: its asset id (the loader names a file by it) */
static char** snapshots; /* per file: its initial .data (shared by byte-identical copies) */

void pc_overlay_statics_init(void)
{
    snapshots = calloc(pc_overlay_statics_count ? pc_overlay_statics_count : 1, sizeof *snapshots);
    if (!snapshots) {
        perror("overlay statics");
        exit(1);
    }
    asset_of = calloc(pc_overlay_statics_count ? pc_overlay_statics_count : 1, sizeof *asset_of);
    if (!asset_of) {
        perror("overlay statics");
        exit(1);
    }
    for (int i = 0; i < pc_overlay_statics_count; i++)
        if ((asset_of[i] = pc_asset_find(pc_overlay_statics[i].path)) < 0)
            pc_unimplemented("overlay file missing from the asset catalog");
    size_t bytes = 0;
    for (int i = 0; i < pc_overlay_statics_count; i++) {
        const struct pc_overlay_statics* o = &pc_overlay_statics[i];
        /* Byte-identical overlay copies share one region: share its snapshot. */
        for (int j = 0; j < i && !snapshots[i]; j++)
            if (pc_overlay_statics[j].data_start == o->data_start)
                snapshots[i] = snapshots[j];
        if (!snapshots[i] && o->data_end > o->data_start) {
            snapshots[i] = malloc(o->data_end - o->data_start);
            if (!snapshots[i])
                pc_unimplemented("overlay statics snapshot");
            memcpy(snapshots[i], o->data_start, o->data_end - o->data_start);
            bytes += o->data_end - o->data_start;
        }
    }
    fprintf(stderr, "[overlay] %d overlay files, %zu bytes of initial statics\n",
        pc_overlay_statics_count, bytes);
}

/* The load of asset `asset` (the loader's queue slot says which file) is happening: if it is an overlay file, restart its statics
 * (as reloading its image does on the PS1) and say which one it is (the loader asks by what the file is, not by
 * sector numbers): 0 not an overlay, 1 an overlay whose bytes nothing reads, 2 one whose bytes are read (the main
 * menu: its background follows it in the same read), 3 BATTLE.PRG and 4 TITLE.PRG or ENDING.PRG (slot 0's
 * other occupants). */
int pc_overlay_statics_loaded(int asset)
{
    int found = 0;
    for (int i = 0; i < pc_overlay_statics_count; i++) {
        const struct pc_overlay_statics* o = &pc_overlay_statics[i];
        if (!asset_of || asset_of[i] != asset)
            continue;
        found = !strcmp(o->path, "MENU/MAINMENU.PRG") ? 2 : !strcmp(o->path, "BATTLE/BATTLE.PRG") ? 3
            : !strcmp(o->path, "TITLE/TITLE.PRG") || !strcmp(o->path, "ENDING/ENDING.PRG") ? 4 : 1;
        fprintf(stderr, "[overlay] load %s\n", o->path);
        if (!snapshots)
            continue;
        if (o->data_end > o->data_start)
            memcpy(o->data_start, snapshots[i], o->data_end - o->data_start);
        memset(o->bss_start, 0, o->bss_end - o->bss_start);
    }
    return found;
}
