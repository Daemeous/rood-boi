/* An overlay as a module: one row of the generated pc_overlay_modules[] (build_boot.py, overlay_modules_table.c).
 *
 * The overlay's native statics are its own linker sections (rood_ovl_*); the row names them and carries the two
 * things the loader asks of an overlay: init (once, at startup) and reset (at every load of its file, as reloading
 * its image restarts its statics on the PS1). A NULL hook is the plain-statics default: init takes a copy of the
 * initial .data, reset puts the copy back and zeroes .bss. A module with logic of its own (the main menu, BATTLE)
 * has code there. The name is the saved state's range name (snapshot.c). */
#ifndef PC_OVERLAY_MODULE_H
#define PC_OVERLAY_MODULE_H

struct pc_overlay_module {
    const char *name; /* lowercase directory/stem of the file: "menu/mainmenu", "effect/plg005" */
    const char* path; /* the file on the disc: "MENU/MAINMENU.PRG" */
    char *data_start, *data_end, *bss_start, *bss_end;
    void (*init)(void), (*reset)(void);
};
extern const struct pc_overlay_module pc_overlay_modules[];
extern const int pc_overlay_modules_count;

#endif
