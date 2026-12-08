/* File-backed PS1 memory cards for the BIOS card and file calls the game
 * makes (libcard _card_*, open/read/write/close/rename/erase and
 * firstfile/nextfile on "bu00:" and "bu10:").
 *
 * Each slot is a 128 KiB PS1 card image, so saves can move between this port
 * and an emulator:
 *   slot 1: $ROOD_CARD1, else the settings' card1, else pc/save/card1.mcd
 *           (always inserted; created on the first write)
 *   slot 2: $ROOD_CARD2, else the settings' card2, else pc/save/card2.mcd
 *           (inserted only if it exists)
 * A changed path (the settings file, or the overlay's File > Memory cards...)
 * swaps the card in at the game's next card check (_card_info) with no file
 * open on that slot, never between the steps of a save. One file is never in
 * both slots.
 * The format is recognised from the file's size and first bytes, not its name,
 * and a card is written back in the format it was read in:
 *   raw image (.mcd/.mcr/.srm/.ddf), 128 KiB starting "MC": read and written;
 *   DexDrive (.gme), a 3904-byte header "123-456-STD" in front: read and
 *     written (the header's copy of the directory is kept up to date);
 *   VGS/Connectix (.mem/.vgs), a 64-byte header "VgsM" in front: read and
 *     written (header kept);
 *   PSP/PS Vita (.vmp), a 128-byte header "\0PMV" in front: read only (the
 *     console checks a signature over the image that is not recomputed here).
 * Any other file is never written: the slot shows a blank card that refuses
 * saves, so a wrong path can't destroy it. A missing (or empty) file becomes a
 * raw image on the first write.
 * Every operation completes immediately; asynchronous ones raise their
 * completion event at once.
 *
 * The native save store (settings native_saves, save_dir; save_store.h) is where a slot's saves live unless that slot's
 * $ROOD_CARDn names a card file: the card the game talks to is kept in memory, built from one file per save in
 * <save dir>/slot1 (slot2), and every change to it writes or removes those files. The first time a slot starts
 * natively, the card file it used to have (the setting's card1 / card2, else pc/save/cardN.mcd) is imported once
 * (never changed or deleted), and a slot's saves can be exported to a card image for an emulator
 * (pc_save_export_card). pc/docs/plans/2026-12-04-t22-native-saves.md. */
#include "psx_types.h" /* psx_long: the SDK's 32-bit long on every build */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "platform.h"
#include "save_store.h"
#include "memory_card.h"

extern void pc_deliver_event(psx_ulong event, psx_long spec);

#define CARD_SIZE 0x20000
#define BLOCK_SIZE 0x2000
#define FRAME_SIZE 0x80
#define SW_CARD 0xF4000001ul
#define HW_CARD 0xF0000011ul
#define EV_IOE 0x0004
#define EV_TIMEOUT 0x0100
#define EV_NEW 0x2000
#define FILE_WRITE 0x0002
#define FILE_CREATE 0x0200
#define FILE_ASYNC 0x8000

/* The SDK's DIRENTRY (kernel.h): the game reads its long members as 32-bit
 * (the LP64 build reads the SDK headers with long spelled int); next is a
 * native pointer, filled here and only followed by game code (runtime). */
struct DIRENTRY {
    char name[20];
    int32_t attr;
    int32_t size;
    struct DIRENTRY* next;
    int32_t head;
    char system[4];
};

enum card_format { FORMAT_RAW, FORMAT_GME, FORMAT_VGS, FORMAT_VMP, FORMAT_UNKNOWN };
static const struct {
    const char* name;
    unsigned header; /* bytes in front of the 128 KiB image */
    const char* magic;
    unsigned magic_size;
    int writable;
} formats[] = {
    [FORMAT_RAW] = { "raw card image", 0, "MC", 2, 1 },
    [FORMAT_GME] = { "DexDrive .gme", 0xF40, "123-456-STD", 11, 1 },
    [FORMAT_VGS] = { "VGS .mem/.vgs", 0x40, "VgsM", 4, 1 },
    [FORMAT_VMP] = { "PSP/PS Vita .vmp", 0x80, "\0PMV", 4, 0 },
};
#define MAX_HEADER 0xF40

static struct card {
    int loaded, present, writable, swap, fresh; /* fresh: no file yet */
    int native;      /* served from the native store: path is the slot's folder */
    int known_count; /* native: the saves as the folder holds them (what the next sync compares) */
    struct {
        char name[SS_NAME];
        unsigned long long digest;
    } known[16];
    enum card_format format;
    char path[512];
    unsigned char header[MAX_HEADER];
    unsigned char image[CARD_SIZE];
} cards[2];

static struct {
    int used, slot, first, async;
    psx_long position, size;
} files[16];

/* Tests (dev_rpc.c "card"): data writes made (pc_psx_write calls that wrote),
 * writes refused as the Room Browser's warp refuses them, and a card that
 * reads as unformatted (_card_load raises EvSpNEW, as libcard does for a new
 * card, until the card is formatted). */
static unsigned card_writes;
static int fail_writes, unformatted;
unsigned pc_card_write_count(void) { return card_writes; }
/* A card file is open (a save or a load between its steps): photo.cpp does not hold the game then. */
int pc_memory_card_busy(void)
{
    for (int i = 0; i < 16; i++)
        if (files[i].used)
            return 1;
    return 0;
}
void pc_card_test_flags(int fail, int new_card)
{
    if (fail >= 0)
        fail_writes = fail != 0;
    if (new_card >= 0)
        unformatted = new_card != 0;
}
void pc_card_test_state(int* fail, int* new_card)
{
    *fail = fail_writes;
    *new_card = unformatted;
}

static unsigned char* frame(struct card* card, int index) { return card->image + index * FRAME_SIZE; }
static void seal(unsigned char* f)
{
    unsigned char sum = 0;
    for (int i = 0; i < FRAME_SIZE - 1; i++)
        sum ^= f[i];
    f[FRAME_SIZE - 1] = sum;
}
static unsigned get32(const unsigned char* p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24; }
static void put32(unsigned char* p, unsigned v)
{
    p[0] = v;
    p[1] = v >> 8;
    p[2] = v >> 16;
    p[3] = v >> 24;
}
static unsigned get16(unsigned char* p) { return p[0] | p[1] << 8; }
static void put16(unsigned char* p, unsigned v)
{
    p[0] = v;
    p[1] = v >> 8;
}

static void free_entry(struct card* card, int block)
{
    unsigned char* entry = frame(card, block + 1);
    memset(entry, 0, FRAME_SIZE);
    put32(entry, 0xA0);
    put16(entry + 8, 0xFFFF);
    seal(entry);
}
static void format(struct card* card)
{
    memset(card->image, 0, CARD_SIZE);
    unsigned char* header = frame(card, 0);
    header[0] = 'M';
    header[1] = 'C';
    seal(header);
    for (int block = 0; block < 15; block++)
        free_entry(card, block);
    for (int i = 16; i < 36; i++) {
        unsigned char* spare = frame(card, i);
        put32(spare, 0xFFFFFFFF);
        put16(spare + 8, 0xFFFF);
        seal(spare);
    }
    memcpy(frame(card, 63), header, FRAME_SIZE);
}

/* Reads an open card file into card (header and image) and returns its
 * format: the one whose total size and magic match, FORMAT_UNKNOWN for
 * anything else. An empty file is a new raw image. */
static enum card_format load_image(struct card* card, FILE* f)
{
    long size;
    if (fseek(f, 0, SEEK_END) || (size = ftell(f)) < 0 || fseek(f, 0, SEEK_SET))
        return FORMAT_UNKNOWN;
    if (size == 0) {
        format(card);
        return FORMAT_RAW;
    }
    for (int i = 0; i < FORMAT_UNKNOWN; i++) {
        unsigned header = formats[i].header;
        if (size != (long)(header + CARD_SIZE))
            continue;
        if (fread(card->header, 1, header, f) != header || fread(card->image, 1, CARD_SIZE, f) != CARD_SIZE)
            return FORMAT_UNKNOWN;
        if (memcmp(header ? card->header : card->image, formats[i].magic, formats[i].magic_size)
            || memcmp(card->image, "MC", 2))
            return FORMAT_UNKNOWN;
        return (enum card_format)i;
    }
    return FORMAT_UNKNOWN;
}

/* card1 / card2 from the settings (project_settings.cpp); "" for the default. */
static char setting_paths[2][512];
static const char* chosen_path(int slot)
{
    const char* path = getenv(slot ? "ROOD_CARD2" : "ROOD_CARD1");
    if (path && *path)
        return path;
    if (setting_paths[slot][0])
        return setting_paths[slot];
    return slot ? "pc/save/card2.mcd" : "pc/save/card1.mcd";
}
static int find(struct card* card, const char* name);
static int next_block(struct card* card, int block);
static struct card* slot_card(int slot);
static void load_native(struct card* card, int slot);
static void sync_native(struct card* card);

/* ---- Which slots use the native store, and where ---- */
int pc_save_native = 1; /* settings native_saves: 1 the native store, 0 card files (the slot's ROOD_CARDn always means a card file) */
static char save_dir_setting[512]; /* settings save_dir; "" for pc/save/saves */
static int env_set(const char* name)
{
    const char* value = getenv(name);
    return value && *value;
}
static int use_native(int slot) { return pc_save_native && !env_set(slot ? "ROOD_CARD2" : "ROOD_CARD1"); }
static const char* save_root(void)
{
    const char* path = getenv("ROOD_SAVE_DIR");
    if (path && *path)
        return path;
    return save_dir_setting[0] ? save_dir_setting : "pc/save/saves";
}
static void slot_dir(int slot, char* out, size_t size) { snprintf(out, size, "%.480s/slot%d", save_root(), slot + 1); }
/* The card file a slot's native store imports from, once: $ROOD_SAVE_IMPORTn; else the setting's card (or the default
 * pc/save/cardN.mcd), unless the save folder is $ROOD_SAVE_DIR's (a test's own folder never reaches for a player's card). */
static const char* import_source(int slot)
{
    const char* env = getenv(slot ? "ROOD_SAVE_IMPORT2" : "ROOD_SAVE_IMPORT1");
    if (env && *env)
        return env;
    return env_set("ROOD_SAVE_DIR") ? NULL : chosen_path(slot);
}
/* Where save file `file` of the card in `port` keeps its native container (ui/container_store.c): next to the card
 * image, "<card>.container<file>". */
int pc_memory_card_sidecar_path(int port, int file, char* out, int size)
{
    if (port < 0 || port > 1 || file < 0 || file > 9)
        return 0;
    if (use_native(port)) { /* next to the save: <folder>/BASLUS-01040VAG<file>.container */
        char dir[512];
        slot_dir(port, dir, sizeof dir);
        return snprintf(out, (size_t)size, "%s/BASLUS-01040VAG%d.container", dir, file) < size;
    }
    return snprintf(out, (size_t)size, "%s.container%d", chosen_path(port), file) < size;
}
/* Bytes of save file `file` (BASLUS-01040VAG<file>) of the card in `port`, as the card holds them. */
int pc_memory_card_read_file(int port, int file, unsigned offset, void* buf, unsigned size)
{
    char name[32];
    struct card* card = port == 0 || port == 1 ? slot_card(port) : NULL;
    int block, done = 0;

    snprintf(name, sizeof name, "BASLUS-01040VAG%d", file);
    if (!card || (block = find(card, name)) < 0)
        return 0;
    unsigned file_size = get32(frame(card, block + 1) + 4);
    for (unsigned skip = offset / BLOCK_SIZE; skip && block >= 0; skip--)
        block = next_block(card, block);
    while (block >= 0 && (unsigned)done < size && offset + done < file_size) {
        unsigned position = offset + done, in_block = position % BLOCK_SIZE, chunk = BLOCK_SIZE - in_block;
        if (chunk > size - done)
            chunk = size - done;
        if (chunk > file_size - position)
            chunk = file_size - position;
        memcpy((unsigned char*)buf + done, card->image + (block + 1) * BLOCK_SIZE + in_block, chunk);
        done += chunk;
        if (in_block + chunk == BLOCK_SIZE)
            block = next_block(card, block);
    }
    return done;
}
/* Whether two card paths name one file (both existing: the same file; else the same path). */
static int same_file(const char* a, const char* b)
{
#ifdef _WIN32
    char full_a[1024], full_b[1024];
    if (_fullpath(full_a, a, sizeof full_a) && _fullpath(full_b, b, sizeof full_b))
        return !_stricmp(full_a, full_b);
#else
    struct stat sa, sb;
    if (!stat(a, &sa) && !stat(b, &sb))
        return sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
#endif
    return !strcmp(a, b);
}
static int files_open(int slot)
{
    for (int fd = 0; fd < 16; fd++)
        if (files[fd].used && files[fd].slot == slot)
            return 1;
    return 0;
}

static struct card* slot_card(int slot)
{
    if (slot < 0 || slot > 1)
        return NULL;
    struct card* card = &cards[slot];
    if (!card->loaded) {
        card->loaded = 1;
        card->native = use_native(slot);
        if (card->native) {
            load_native(card, slot);
            return card->present ? card : NULL;
        }
        snprintf(card->path, sizeof card->path, "%s", chosen_path(slot));
        struct card* other = &cards[!slot];
        if (other->loaded && other->present && same_file(card->path, other->path)) {
            /* Two images of one file: each save would undo the other slot's saves. */
            card->present = slot == 0;
            card->writable = 0;
            card->fresh = 0;
            card->format = FORMAT_RAW;
            format(card);
            fprintf(stderr, "[card] slot %d: %s is slot %d's card file; %s\n", slot + 1, card->path, !slot + 1,
                slot ? "slot 2 is left empty" : "a blank card that refuses saves is inserted instead");
            return card->present ? card : NULL;
        }
        FILE* f = fopen(card->path, "rb");
        int error = errno, missing = !f && error == ENOENT; /* else it exists but can't be read now */
        card->present = slot == 0 || f;
        card->format = FORMAT_RAW;
        card->writable = 1;
        card->fresh = missing;
        if (f) {
            card->format = load_image(card, f);
            fclose(f);
            if (card->format == FORMAT_UNKNOWN) {
                /* Never written: a wrong path must not destroy the file. */
                card->writable = 0;
                format(card);
                fprintf(stderr,
                    "[card] slot %d: %s is not a memory card image this port reads (raw .mcd/.mcr/.srm, "
                    "DexDrive .gme, VGS .mem/.vgs, PSP/Vita .vmp); a blank card that refuses saves is "
                    "inserted instead and the file is left alone\n",
                    slot + 1, card->path);
            } else {
                card->writable = formats[card->format].writable;
                fprintf(stderr, "[card] slot %d: %s (%s%s)\n", slot + 1, card->path, formats[card->format].name,
                    card->writable ? "" : ", read only: saves are refused");
            }
        } else if (card->present) {
            format(card);
            if (!missing) {
                /* Unreadable (permissions, another program holding it): saving would replace it. */
                card->writable = 0;
                fprintf(stderr,
                    "[card] slot %d: cannot read %s (%s); a blank card that refuses saves is inserted instead "
                    "and the file is left alone\n",
                    slot + 1, card->path, strerror(error));
            }
        }
    }
    return card->present ? card : NULL;
}

/* Saves, renames, erases and formats on a card that is never written. */
static int read_only(struct card* card, const char* what)
{
    if (card->writable)
        return 0;
    fprintf(stderr, "[card] %s refused: %s is read only\n", what, card->path);
    return 1;
}
/* libcard ports are 0x00 (slot 1) and 0x10 (slot 2). */
static struct card* port_card(psx_long port) { return slot_card((port >> 4) & 1); }

/* ---- The settings' card1 / card2 (project_settings.cpp), File > Memory cards... ---- */

/* A path, "" or "default" for pc/save/cardN.mcd; quotes around it are dropped
 * (Windows' "Copy as path" adds them). */
void pc_memory_card_set_path(int slot, const char* path)
{
    if (slot < 0 || slot > 1 || !path)
        return;
    while (*path == ' ' || *path == '\t')
        path++;
    char value[512];
    snprintf(value, sizeof value, "%s", path);
    size_t n = strlen(value);
    while (n && strchr(" \t\r\n", value[n - 1]))
        value[--n] = 0;
    if (n >= 2 && value[0] == '"' && value[n - 1] == '"') {
        memmove(value, value + 1, n - 2);
        value[n - 2] = 0;
    }
    if (!strcmp(value, "default"))
        value[0] = 0;
    if (!strcmp(value, setting_paths[slot]))
        return;
    snprintf(setting_paths[slot], sizeof setting_paths[slot], "%s", value);
    if (cards[slot].loaded)
        cards[slot].swap = 1;
}
const char* pc_memory_card_path_setting(int slot) { return slot == 0 || slot == 1 ? setting_paths[slot] : ""; }

/* The slot's card in one line: its file, format and state. */
void pc_memory_card_describe(int slot, char* out, unsigned size)
{
    if (slot < 0 || slot > 1) {
        snprintf(out, size, "No such slot");
        return;
    }
    const char* env = getenv(slot ? "ROOD_CARD2" : "ROOD_CARD1");
    const char* note = env && *env ? (slot ? " (ROOD_CARD2 overrides the setting)" : " (ROOD_CARD1 overrides the setting)") : "";
    struct card* card = slot_card(slot);
    char state[600];
    if (cards[slot].native) {
        const char* source = import_source(slot);
        if (!card)
            snprintf(state, sizeof state, "Native saves: no folder at %s yet", cards[slot].path);
        else
            snprintf(state, sizeof state, "Native saves: %s (%d save file%s)", card->path, card->known_count,
                card->known_count == 1 ? "" : "s");
        snprintf(out, size, "%s%s%s%s", state, source ? "; card imported once from " : "", source ? source : "",
            cards[slot].swap ? "; switching at the game's next card check" : "");
        return;
    }
    if (!card)
        snprintf(state, sizeof state, "Not inserted: no file at %s", slot ? cards[1].path : cards[0].path);
    else if (card->format == FORMAT_UNKNOWN)
        snprintf(state, sizeof state, "%s: not a card image this reads (left alone; saves refused)", card->path);
    else if (card->fresh)
        snprintf(state, sizeof state, "%s: new card, created on the first save", card->path);
    else
        snprintf(state, sizeof state, "%s: %s%s", card->path, formats[card->format].name,
            card->writable ? "" : ", read only");
    if (cards[slot].swap) /* applied at the game's next card check (_card_info) */
        snprintf(out, size, "%s; switching to %s at the game's next card check%s", state, chosen_path(slot), note);
    else
        snprintf(out, size, "%s%s", state, note);
}

static void save(struct card* card)
{
    char temp[600];
    if (!card->writable)
        return;
    if (card->native) {
        sync_native(card);
        return;
    }
    char* slash = strrchr(card->path, '/');
    if (slash) {
        *slash = 0;
        pc_mkdir(card->path);
        *slash = '/';
    }
    unsigned header = formats[card->format].header;
    if (card->format == FORMAT_GME)
        for (int block = 0; block < 15; block++) {
            /* The DexDrive header's copy of each directory frame's state and next-block bytes */
            card->header[22 + block] = frame(card, block + 1)[0];
            card->header[38 + block] = frame(card, block + 1)[8];
        }
    snprintf(temp, sizeof temp, "%s.tmp", card->path);
    FILE* f = fopen(temp, "wb");
    if (!f || fwrite(card->header, 1, header, f) != header || fwrite(card->image, 1, CARD_SIZE, f) != CARD_SIZE
        || fclose(f)) {
        fprintf(stderr, "[card] cannot write %s: %s\n", temp, strerror(errno));
        return;
    }
    if (pc_replace_file(temp, card->path))
        fprintf(stderr, "[card] cannot replace %s: %s\n", card->path, strerror(errno));
    else
        card->fresh = 0;
}

/* "bu00:NAME" -> slot index and NAME; NULL for other devices. */
static const char* parse(const char* path, int* slot)
{
    if (strncmp(path, "bu", 2) || (path[2] != '0' && path[2] != '1') || path[4] != ':')
        return NULL;
    *slot = path[2] - '0';
    return path + 5;
}
static int match(const char* pattern, const char* name)
{
    for (; *pattern; pattern++, name++) {
        if (*pattern == '*')
            return 1;
        if (*pattern != '?' && *pattern != *name)
            return 0;
    }
    return !*name;
}
static int find(struct card* card, const char* name)
{
    for (int block = 0; block < 15; block++) {
        unsigned char* entry = frame(card, block + 1);
        if (get32(entry) == 0x51 && !strncmp((char*)entry + 10, name, 21))
            return block;
    }
    return -1;
}
static int next_block(struct card* card, int block)
{
    unsigned next = get16(frame(card, block + 1) + 8);
    return next < 15 ? (int)next : -1;
}
static void release(struct card* card, int block)
{
    while (block >= 0) {
        int next = next_block(card, block);
        free_entry(card, block);
        block = next;
    }
}
static int create(struct card* card, const char* name, int blocks)
{
    int chosen[15], count = 0;
    if (blocks < 1 || strlen(name) > 20 || find(card, name) >= 0)
        return -1;
    for (int block = 0; block < 15 && count < blocks; block++)
        if ((get32(frame(card, block + 1)) & 0xF0) == 0xA0)
            chosen[count++] = block;
    if (count < blocks)
        return -1;
    for (int i = 0; i < blocks; i++) {
        unsigned char* entry = frame(card, chosen[i] + 1);
        memset(entry, 0, FRAME_SIZE);
        put32(entry, i == 0 ? 0x51 : i == blocks - 1 ? 0x53 : 0x52);
        put16(entry + 8, i == blocks - 1 ? 0xFFFF : chosen[i + 1]);
        if (i == 0) {
            put32(entry + 4, blocks * BLOCK_SIZE);
            strncpy((char*)entry + 10, name, 20);
        }
        seal(entry);
        memset(card->image + (chosen[i] + 1) * BLOCK_SIZE, 0, BLOCK_SIZE);
    }
    return chosen[0];
}

/* ---- The native store: the card in memory is built from the folder and every change goes back to it ---- */

#define VS_PREFIX "BASLUS-01040"

/* A copy of the file whose directory entry is `block` (malloc'd; *size its bytes), NULL when it is empty, not whole
 * blocks, or its chain is short. */
static unsigned char* file_bytes(struct card* card, int block, unsigned* size)
{
    unsigned n = get32(frame(card, block + 1) + 4);
    unsigned char* out;
    if (n == 0 || n % BLOCK_SIZE || n > 15 * BLOCK_SIZE || !(out = malloc(n)))
        return NULL;
    for (unsigned done = 0; done < n; done += BLOCK_SIZE, block = next_block(card, block)) {
        if (block < 0) {
            free(out);
            return NULL;
        }
        memcpy(out + done, card->image + (block + 1) * BLOCK_SIZE, BLOCK_SIZE);
    }
    *size = n;
    return out;
}
/* A new file `name` holding `data` (whole blocks): 0, or -1 (no room, or the name is taken). */
static int put_file(struct card* card, const char* name, const unsigned char* data, unsigned size)
{
    int block = create(card, name, (int)(size / BLOCK_SIZE));
    if (block < 0)
        return -1;
    for (unsigned done = 0; done < size; done += BLOCK_SIZE, block = next_block(card, block))
        memcpy(card->image + (block + 1) * BLOCK_SIZE, data + done, BLOCK_SIZE);
    return 0;
}
static int copy_file_absent(const char* from, const char* to)
{
    char temp[720];
    struct stat st;
    FILE *in, *out;
    char buffer[4096];
    size_t n;
    int ok = 1;
    if (!stat(to, &st) || !(in = fopen(from, "rb")))
        return 0;
    snprintf(temp, sizeof temp, "%s.tmp", to);
    if (!(out = fopen(temp, "wb"))) {
        fclose(in);
        return 0;
    }
    while (ok && (n = fread(buffer, 1, sizeof buffer, in)) > 0)
        ok = fwrite(buffer, 1, n, out) == n;
    fclose(in);
    ok = fclose(out) == 0 && ok;
    if (ok)
        ok = pc_replace_file(temp, to) == 0;
    if (!ok)
        remove(temp);
    return ok;
}

/* <folder>/imported.txt: the card files already imported there, a path a line. */
static int was_imported(const char* dir, const char* source)
{
    char path[600], line[700];
    FILE* f;
    int found = 0;
    snprintf(path, sizeof path, "%s/imported.txt", dir);
    if (!(f = fopen(path, "r")))
        return 0;
    while (!found && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        found = !strcmp(line, source);
    }
    fclose(f);
    return found;
}
static void mark_imported(const char* dir, const char* source)
{
    char path[600];
    FILE* f;
    snprintf(path, sizeof path, "%s/imported.txt", dir);
    if ((f = fopen(path, "a"))) {
        fprintf(f, "%s\n", source);
        fclose(f);
    }
}

/* Copies the game's saves (BASLUS-01040*) of the card file `path` into `dir` as native saves, those not there yet only;
 * a save's container sidecar comes along. The card file is only read. Returns how many saves were added, or -1 when the
 * file is no card image this port reads (or the folder cannot be made). */
static int import_card_file(const char* path, const char* dir)
{
    static struct card scratch;
    struct stat st;
    FILE* f = fopen(path, "rb");
    int added = 0;

    if (!f)
        return -1;
    scratch.format = load_image(&scratch, f);
    fclose(f);
    if (scratch.format == FORMAT_UNKNOWN) {
        fprintf(stderr, "[card] %s is not a memory card image this port reads: nothing imported from it\n", path);
        return -1;
    }
    if (ss_mkdirs(dir)) {
        fprintf(stderr, "[card] cannot make %s: %s\n", dir, strerror(errno));
        return -1;
    }
    long long when = !stat(path, &st) ? (long long)st.st_mtime : (long long)time(NULL);
    for (int block = 0; block < 15; block++) {
        unsigned char* entry = frame(&scratch, block + 1);
        char name[SS_NAME] = { 0 };
        unsigned size;
        unsigned char* bytes;
        ss_info info;

        if (get32(entry) != 0x51 || strncmp((char*)entry + 10, VS_PREFIX, sizeof VS_PREFIX - 1))
            continue;
        strncpy(name, (char*)entry + 10, 20);
        if (!ss_name_ok(name) || ss_exists(dir, name) || !(bytes = file_bytes(&scratch, block, &size)))
            continue;
        memset(&info, 0, sizeof info);
        memcpy(info.name, name, sizeof info.name);
        info.saved_at = when;
        if (!ss_write(dir, &info, bytes, size)) {
            added++;
            if (!strncmp(name, VS_PREFIX "VAG", sizeof VS_PREFIX + 2) && name[15] >= '0' && name[15] <= '9' && !name[16]) {
                char from[600], to[700];
                snprintf(from, sizeof from, "%s.container%c", path, name[15]);
                snprintf(to, sizeof to, "%s/%s.container", dir, name);
                copy_file_absent(from, to);
            }
        }
        free(bytes);
    }
    mark_imported(dir, path);
    fprintf(stderr, "[card] imported %d save%s from %s into %s (the card file is left as it was)\n", added,
        added == 1 ? "" : "s", path, dir);
    return added;
}

static void load_native(struct card* card, int slot)
{
    char dir[512], names[16][SS_NAME];
    struct stat st;
    const char* source = import_source(slot);
    int count, exists;

    slot_dir(slot, dir, sizeof dir);
    snprintf(card->path, sizeof card->path, "%s", dir);
    card->format = FORMAT_RAW;
    card->writable = 1;
    card->known_count = 0;
    format(card);
    if (source && !stat(source, &st) && S_ISREG(st.st_mode) && !was_imported(dir, source))
        import_card_file(source, dir);
    exists = !stat(dir, &st) && S_ISDIR(st.st_mode);
    card->fresh = !exists; /* slot 1 is always inserted; its folder is made by the first save */
    card->present = slot == 0 || exists;
    if (!exists)
        return;
    count = ss_list(dir, names, 16);
    for (int i = 0; i < count && i < 16; i++) {
        ss_info info;
        unsigned char* data;
        int result = ss_read(dir, names[i], &info, &data);
        if (result) {
            fprintf(stderr, "[card] slot %d: %s/%s.rsav is %s: left alone\n", slot + 1, dir, names[i],
                result == -2 ? "from a newer version" : result == -3 ? "damaged (its digest differs)" : "unreadable");
            continue;
        }
        if (info.size % BLOCK_SIZE || put_file(card, names[i], data, info.size))
            fprintf(stderr, "[card] slot %d: %s/%s.rsav does not fit the card (whole 8 KiB blocks, 15 in all): left alone\n",
                slot + 1, dir, names[i]);
        else {
            memcpy(card->known[card->known_count].name, names[i], SS_NAME);
            card->known[card->known_count++].digest = info.digest;
        }
        free(data);
    }
    if (count > 16)
        fprintf(stderr, "[card] slot %d: %d save files in %s; the first 16 are used\n", slot + 1, count, dir);
    fprintf(stderr, "[card] slot %d: native saves in %s (%d)\n", slot + 1, dir, card->known_count);
}

/* The card in memory -> the folder: files whose bytes changed are written, files that left the card are removed. */
static void sync_native(struct card* card)
{
    struct {
        char name[SS_NAME];
        unsigned long long digest;
    } now[16];
    int count = 0;

    for (int block = 0; block < 15; block++) {
        unsigned char* entry = frame(card, block + 1);
        char name[SS_NAME] = { 0 };
        unsigned size;
        unsigned char* bytes;
        unsigned long long digest;
        int prev = -1;

        if (get32(entry) != 0x51)
            continue;
        strncpy(name, (char*)entry + 10, 20);
        if (!ss_name_ok(name) || !(bytes = file_bytes(card, block, &size)))
            continue;
        digest = ss_digest(bytes, size);
        for (int i = 0; i < card->known_count; i++)
            if (!strcmp(card->known[i].name, name))
                prev = i;
        if (prev < 0 || card->known[prev].digest != digest) {
            ss_info info;
            memset(&info, 0, sizeof info);
            memcpy(info.name, name, sizeof info.name);
            info.saved_at = (long long)time(NULL);
            if (ss_write(card->path, &info, bytes, size)) {
                fprintf(stderr, "[card] cannot write %s/%s.rsav: %s\n", card->path, name, strerror(errno));
                if (prev >= 0) { /* the old file stays and is tried again at the next change */
                    memcpy(now[count].name, name, SS_NAME);
                    now[count++].digest = card->known[prev].digest;
                }
                free(bytes);
                continue;
            }
        }
        free(bytes);
        memcpy(now[count].name, name, SS_NAME);
        now[count++].digest = digest;
    }
    for (int i = 0; i < card->known_count; i++) {
        int kept = 0;
        for (int j = 0; j < count; j++)
            kept |= !strcmp(now[j].name, card->known[i].name);
        if (!kept)
            ss_remove(card->path, card->known[i].name);
    }
    for (int i = 0; i < count; i++) {
        memcpy(card->known[i].name, now[i].name, SS_NAME);
        card->known[i].digest = now[i].digest;
    }
    card->known_count = count;
    card->fresh = 0;
}

/* The slot's folder, and the slot's card taken on again at the game's next card check (a changed folder or import). */
void pc_save_dir_set(const char* path)
{
    char value[512];
    size_t n;
    if (!path)
        return;
    while (*path == ' ' || *path == '\t')
        path++;
    snprintf(value, sizeof value, "%s", path);
    n = strlen(value);
    while (n && strchr(" \t\r\n", value[n - 1]))
        value[--n] = 0;
    if (n >= 2 && value[0] == '"' && value[n - 1] == '"') {
        memmove(value, value + 1, n - 2);
        value[n - 2] = 0;
    }
    if (!strcmp(value, "default"))
        value[0] = 0;
    if (!strcmp(value, save_dir_setting))
        return;
    snprintf(save_dir_setting, sizeof save_dir_setting, "%s", value);
    for (int slot = 0; slot < 2; slot++)
        if (cards[slot].loaded)
            cards[slot].swap = 1;
}
const char* pc_save_dir_setting(void) { return save_dir_setting; }
void pc_memory_card_reload(int slot)
{
    if (slot >= 0 && slot <= 1 && cards[slot].loaded)
        cards[slot].swap = 1;
}

/* The slot's saves as a raw 128 KiB card image at `path` (a new file: one that exists is never replaced), for an
 * emulator. 0, or -1 with the reason in msg. */
int pc_save_export_card(int slot, const char* path, char* msg, unsigned size)
{
    static struct card out;
    struct card* card = slot_card(slot);
    struct stat st;
    char temp[600], folder[600];
    FILE* f;
    int files = 0, ok;

    if (!card)
        return snprintf(msg, size, "Slot %d has no card", slot + 1), -1;
    if (!*path || !stat(path, &st))
        return snprintf(msg, size, "%s exists already; choose a new file", *path ? path : "No file named"), -1;
    memset(&out, 0, sizeof out);
    format(&out);
    for (int block = 0; block < 15; block++) {
        unsigned char* entry = frame(card, block + 1);
        char name[SS_NAME] = { 0 };
        unsigned bytes_size;
        unsigned char* bytes;
        if (get32(entry) != 0x51)
            continue;
        strncpy(name, (char*)entry + 10, 20);
        if (!(bytes = file_bytes(card, block, &bytes_size)))
            continue;
        ok = !put_file(&out, name, bytes, bytes_size);
        free(bytes);
        if (!ok)
            return snprintf(msg, size, "%s does not fit a card", name), -1;
        files++;
    }
    snprintf(folder, sizeof folder, "%s", path);
    char* slash = strrchr(folder, '/');
    if (slash) {
        *slash = 0;
        ss_mkdirs(folder);
    }
    snprintf(temp, sizeof temp, "%s.tmp", path);
    f = fopen(temp, "wb");
    ok = f && fwrite(out.image, 1, CARD_SIZE, f) == CARD_SIZE;
    if (f)
        ok = fclose(f) == 0 && ok;
    if (ok)
        ok = pc_replace_file(temp, path) == 0;
    if (!ok) {
        remove(temp);
        return snprintf(msg, size, "Cannot write %s: %s", path, strerror(errno)), -1;
    }
    snprintf(msg, size, "Exported %d save file%s to %s", files, files == 1 ? "" : "s", path);
    return 0;
}

/* Adds the saves of the card file at `path` that the slot's folder does not have yet (the one-time import, again by
 * hand). Returns how many, or -1 with the reason in msg. */
int pc_save_import_card(int slot, const char* path, char* msg, unsigned size)
{
    char dir[512];
    int added;
    if (slot < 0 || slot > 1 || !use_native(slot))
        return snprintf(msg, size, "Slot %d is not on the native store", slot + 1), -1;
    slot_dir(slot, dir, sizeof dir);
    if ((added = import_card_file(path, dir)) < 0)
        return snprintf(msg, size, "%s is not a card image this port reads", path), -1;
    pc_memory_card_reload(slot);
    snprintf(msg, size, "Imported %d save file%s from %s", added, added == 1 ? "" : "s", path);
    return added;
}

int pc_save_card_probe(int slot)
{
    /* Apply a requested replacement between transactions. */
    if (slot < 0 || slot > 1)
        return 0;
    if (cards[slot].swap && !files_open(slot)) {
        cards[slot].swap = 0;
        cards[slot].loaded = 0;
    }
    return slot_card(slot) != NULL;
}

pc_save_card_status pc_save_card_get_status(int slot)
{
    if (!slot_card(slot))
        return PC_SAVE_CARD_ABSENT;
    return unformatted ? PC_SAVE_CARD_UNFORMATTED : PC_SAVE_CARD_READY;
}

int pc_save_card_format(int slot)
{
    struct card* card = slot_card(slot);
    if (!card || read_only(card, "format"))
        return 0;
    format(card);
    save(card);
    unformatted = 0;
    return 1;
}

int pc_save_card_list(int slot, pc_save_card_file* files, int capacity)
{
    struct card* card = slot_card(slot);
    int count = 0;
    for (int block = 1; card && block <= 15 && count < capacity; ++block) {
        const unsigned char* dir = frame(card, block);
        if (get32(dir) != 0x51)
            continue;
        strncpy(files[count].name, (const char*)dir + 10, sizeof files[count].name - 1);
        files[count].name[sizeof files[count].name - 1] = 0;
        files[count].size = get32(dir + 4);
        ++count;
    }
    return count;
}

/* The title still consumes card completion events. */
psx_long _card_info(psx_long port)
{
    pc_deliver_event(SW_CARD, pc_save_card_probe((port >> 4) & 1) ? EV_IOE : EV_TIMEOUT);
    return 1;
}
psx_long _card_load(psx_long port)
{
    pc_save_card_status status = pc_save_card_get_status((port >> 4) & 1);
    pc_deliver_event(SW_CARD, status == PC_SAVE_CARD_READY ? EV_IOE :
        status == PC_SAVE_CARD_UNFORMATTED ? EV_NEW : EV_TIMEOUT);
    return 1;
}
psx_long _card_clear(psx_long port)
{
    pc_deliver_event(HW_CARD, port_card(port) ? EV_IOE : EV_TIMEOUT);
    return 1;
}
psx_long _card_format(psx_long port)
{
    return pc_save_card_format((port >> 4) & 1);
}

/* The editor's Room Browser can refuse saves while the game is in a room it
 * was warped to (room_warp.c): a save there would resume in that room. The
 * game sees a card that cannot be written. */
int pc_room_warp_blocks_saving(void) __attribute__((weak));
extern int pc_photo_rendering __attribute__((weak)); /* photo.cpp: a photo mode render (rewound after) */
static int saving_blocked(const char* what, const char* path)
{
    if (&pc_photo_rendering && pc_photo_rendering) {
        fprintf(stderr, "[card] %s %s refused: a photo mode render (the game is rewound after it)\n", what, path);
        return 1;
    }
    if (fail_writes) {
        fprintf(stderr, "[card] %s %s refused: the card RPC's fail_writes\n", what, path);
        return 1;
    }
    if (!pc_room_warp_blocks_saving || !pc_room_warp_blocks_saving())
        return 0;
    fprintf(stderr, "[card] %s %s refused: warped by the Room Browser (Return, or allow saving there)\n", what, path);
    return 1;
}

static int open_file(const char* path, int writing, int create_file, int blocks, int async)
{
    int slot, block, fd;
    if ((writing || create_file) && saving_blocked("open for writing", path))
        return -1;
    const char* name = parse(path, &slot);
    struct card* card = name ? slot_card(slot) : NULL;
    if (!card || ((writing || create_file) && read_only(card, "open for writing")))
        return -1;
    for (fd = 0; fd < 16 && files[fd].used; fd++)
        ;
    if (fd == 16)
        return -1;
    if (create_file) {
        if ((block = create(card, name, blocks)) < 0)
            return -1;
        save(card);
    } else if ((block = find(card, name)) < 0)
        return -1;
    files[fd].used = 1;
    files[fd].slot = slot;
    files[fd].first = block;
    files[fd].async = async;
    files[fd].position = 0;
    files[fd].size = get32(frame(card, block + 1) + 4);
    return fd;
}
psx_long pc_psx_open(const char* path, psx_ulong mode)
{
    return open_file(path, !!(mode & (FILE_WRITE | FILE_CREATE)),
        !!(mode & FILE_CREATE), mode >> 16, !!(mode & FILE_ASYNC));
}

static psx_long transfer(psx_long fd, unsigned char* buffer, psx_long bytes, int writing)
{
    if (fd < 0 || fd >= 16 || !files[fd].used || bytes < 0)
        return -1;
    struct card* card = slot_card(files[fd].slot);
    if (writing && read_only(card, "write"))
        return -1;
    psx_long done = 0;
    while (done < bytes && files[fd].position < files[fd].size) {
        psx_long position = files[fd].position;
        int block = files[fd].first;
        for (psx_long skip = position / BLOCK_SIZE; skip && block >= 0; skip--)
            block = next_block(card, block);
        if (block < 0)
            break;
        psx_long offset = position % BLOCK_SIZE, chunk = BLOCK_SIZE - offset;
        if (chunk > bytes - done)
            chunk = bytes - done;
        unsigned char* data = card->image + (block + 1) * BLOCK_SIZE + offset;
        if (writing)
            memcpy(data, buffer + done, chunk);
        else
            memcpy(buffer + done, data, chunk);
        done += chunk;
        files[fd].position += chunk;
    }
    if (writing && done) {
        ++card_writes;
        save(card);
    }
    return done;
}
/* Asynchronous (FASYNC) transfers complete at once with a SwCARD IOE event. */
static psx_long finish(psx_long fd, psx_long result)
{
    if (result >= 0 && files[fd].async)
        pc_deliver_event(SW_CARD, EV_IOE);
    return result;
}
psx_long pc_psx_read(psx_long fd, void* buffer, psx_long bytes) { return finish(fd, transfer(fd, buffer, bytes, 0)); }
psx_long pc_psx_write(psx_long fd, void* buffer, psx_long bytes) { return finish(fd, transfer(fd, buffer, bytes, 1)); }
static int close_file(int fd)
{
    if (fd < 0 || fd >= 16 || !files[fd].used)
        return -1;
    files[fd].used = 0;
    return fd;
}
psx_long pc_psx_close(psx_long fd) { return close_file(fd); }

int pc_save_file_create(const char* path, int blocks)
{
    int fd = open_file(path, 1, 1, blocks, 0);
    return close_file(fd) >= 0;
}

static int transfer_file(const char* path, void* buffer, int bytes, int writing)
{
    int fd = open_file(path, writing, 0, 0, 0);
    int count = transfer(fd, buffer, bytes, writing);
    close_file(fd);
    return count;
}

int pc_save_file_read(const char* path, void* buffer, int bytes)
{
    return transfer_file(path, buffer, bytes, 0);
}

int pc_save_file_write(const char* path, void* buffer, int bytes)
{
    return transfer_file(path, buffer, bytes, 1);
}

/* BIOS rename and erase return 1 on success and 0 on failure. */
int pc_save_file_rename(const char* from, const char* to)
{
    int slot, other;
    if (saving_blocked("rename", from))
        return 0;
    const char* old_name = parse(from, &slot);
    const char* new_name = parse(to, &other);
    struct card* card = old_name && new_name && slot == other ? slot_card(slot) : NULL;
    int block = card ? find(card, old_name) : -1;
    if (block < 0 || strlen(new_name) > 20 || find(card, new_name) >= 0 || read_only(card, "rename"))
        return 0;
    unsigned char* entry = frame(card, block + 1);
    memset(entry + 10, 0, 21);
    strncpy((char*)entry + 10, new_name, 20);
    seal(entry);
    save(card);
    return 1;
}
int pc_save_file_remove(const char* path)
{
    int slot;
    if (saving_blocked("erase", path))
        return 0;
    const char* name = parse(path, &slot);
    struct card* card = name ? slot_card(slot) : NULL;
    int block = card ? find(card, name) : -1;
    if (block < 0 || read_only(card, "erase"))
        return 0;
    release(card, block);
    save(card);
    return 1;
}

psx_long pc_psx_rename(const char* from, const char* to)
{
    return pc_save_file_rename(from, to);
}
psx_long erase(const char* path) { return pc_save_file_remove(path); }

static struct {
    int slot, block;
    char pattern[24];
} listing;
struct DIRENTRY* nextfile(struct DIRENTRY* entry)
{
    struct card* card = slot_card(listing.slot);
    while (card && listing.block < 15) {
        unsigned char* dir = frame(card, ++listing.block);
        if (get32(dir) != 0x51 || !match(listing.pattern, (char*)dir + 10))
            continue;
        memset(entry, 0, sizeof *entry);
        strncpy(entry->name, (char*)dir + 10, sizeof entry->name - 1);
        entry->attr = 0x51;
        entry->size = get32(dir + 4);
        entry->head = listing.block - 1;
        return entry;
    }
    return NULL;
}
struct DIRENTRY* firstfile(const char* path, struct DIRENTRY* entry)
{
    const char* pattern = parse(path, &listing.slot);
    if (!pattern)
        return NULL;
    snprintf(listing.pattern, sizeof listing.pattern, "%s", pattern);
    listing.block = 0;
    return nextfile(entry);
}
