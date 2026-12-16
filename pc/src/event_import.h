/* Event scripts into the content tree (E1): every script of the disc as a rood.event-script document under
 * content::tree()/events/, published only when it compiles back to the disc's bytes. Ids:
 *   evt-NNNN        EVENT/NNNN.EVT with a script (bytes 16..63 not all zero), 6,144 bytes;
 *   room-ZZZ-RR     a room's entry script (its MPD's script section);
 *   door-ZZZ-RR-N   door script N of the room's door section (16 int16 offsets; a script runs to the next larger
 *                   offset or the section's end);
 *   subroutine      BATTLE.PRG's built-in subroutine, 132 bytes at file offset 0x8135C.
 * The developers' test rooms and their EVTs are included. Each document has a manifest entry (source, the block's
 * sha256, kCodec); an entry that does not match is imported again at startup. */
#ifndef ROOD_EVENT_IMPORT_H
#define ROOD_EVENT_IMPORT_H

#ifdef __cplusplus
#include <string>
#include <vector>

namespace evt {

/* The opcode catalog and the vs name tables, from the working folder. */
constexpr char kCatalogPath[] = "pc/assets/events/opcodes.json";
constexpr char kNamesPath[] = "pc/assets/names/vs";

struct ImportReport {
    int published = 0, unchanged = 0, failed = 0;
    std::vector<std::string> failures;
};

/* Imports every document whose manifest entry is not current (all of them with `force`), under content::TreeLock. A
 * document that fails is named in `failures` ("<id>: compiled bytes differ at 0x%04x (%02x, disc %02x)", or why it
 * does not decode); its old document and entry are removed, and the others go on. */
ImportReport import_all(bool force);

} // namespace evt

extern "C" {
#endif

/* At startup (import_data.c): imports when any document is missing or stale, and prints
 * "rood: events: <published> published, <unchanged> unchanged, <failed> failed" and each failure. */
void pc_events_import_startup(void);
/* --events-import (boot_runtime.c): imports every document again, prints the same lines; 0 when none failed. */
int pc_events_import_command(void);

#ifdef __cplusplus
}
#endif

#endif
