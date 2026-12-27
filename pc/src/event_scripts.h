/* The event load seam (E2): every script the game runs is compiled from its document at the moment the game hands it
 * to the interpreter. The document is the effective form of content::tree()/events/<id>.json through the data layers
 * (data_layers.h); an unmodified one compiles to the disc's bytes (event_import.h checks that for every script).
 *
 * Refusal, not fallback: a script whose document is missing, does not parse, does not compile or is too big for its
 * place is not run (the game says which and why), and the disc's bytes never stand in for it. */
#ifndef ROOD_EVENT_SCRIPTS_H
#define ROOD_EVENT_SCRIPTS_H

#ifdef __cplusplus
extern "C" {
#endif

/* Compiles the document of the script the game is about to run and copies its bytes into its place; 1 when installed.
 *   source 0: EVENT/<file>.EVT (evt-NNNN; `file` is _evtFile, which a chain sets too), into `buffer`, the 6,144-byte
 *             script buffer (`capacity` 0x1800);
 *   source 1: the loaded room's entry script (room-ZZZ-RR, the zone and room the game loaded; `file` unused), into the
 *             same buffer;
 *   source 2: door script `file` of the loaded room (door-ZZZ-RR-N), in place: `buffer` is the room's door section,
 *             which starts with each script's offset (`capacity` unused). Its place is the base document's
 *             layout.size (the span the import measured), which must fit in the section after the offset
 *             (pc_event_door_section): an edited base cannot write past it.
 * A refusal writes nothing, returns 0 and logs "rood: event <id> refused: <reason>". A layer that is skipped is named
 * in the log, and the rest still apply. */
int pc_event_install(int source, int file, unsigned char* buffer, unsigned capacity);

/* pc_event_install, then the script to hand the interpreter: the installed place, or NULL when refused (the caller
 * ends the event as one whose script finished at once: vs_event_updateEventPlayback.zig). */
unsigned char* pc_event_script(int source, int file, unsigned char* buffer, unsigned capacity);

/* The length of the door section the room load copied (load_mpd_cleared_script_door_sections.zig); 0: none. */
void pc_event_door_section(unsigned len);

/* The bytes of BATTLE.PRG's vs_event_specialSubroutineScript (4A0A8.c), the place the subroutine is written over. */
enum { PC_EVENT_SUBROUTINE_BYTES = 132 };

/* Compiles the subroutine document and writes its 132 bytes over BATTLE.PRG's vs_event_specialSubroutineScript (a
 * writable overlay data section). At startup (import_data.c, before the overlays take their initial statics) and at
 * each event's start, so plugin and user layers apply as they stand. A layer that breaks it is dropped (logged) and the
 * base alone compiles; a base that does not compile to 132 bytes stops the game at startup, and later keeps the bytes
 * installed. 1 when installed. */
int pc_events_install_subroutine(int at_start);

/* The first 8 bytes of the sha256 of the bytes the last install of `source` (0-2) wrote, as a big-endian number; 0
 * before any install or after a refusal. For tests and the takes' digests. */
unsigned long long pc_event_last_digest(int source);

#ifdef __cplusplus
}
#endif

#endif
