/* Native save slots and explicit emulator card conversion.
 * The game's file pickers use JSON directly. Card directories and blocks
 * only exist in the local import/export image. */
#include <errno.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "platform.h"
#include "save_store.h"
#include "autosave_writer.h"
#include "game_save_io.h"
#include "ui/container_store.h"
#include "memory_card.h"

#define CARD_SIZE 0x20000
#define BLOCK_SIZE 0x2000
#define FRAME_SIZE 0x80

enum card_format { FORMAT_RAW, FORMAT_GME, FORMAT_VGS, FORMAT_VMP, FORMAT_UNKNOWN };
static const struct {
    unsigned header; /* bytes in front of the 128 KiB image */
    const char* magic;
    unsigned magic_size;
} formats[] = {
    [FORMAT_RAW] = { 0, "MC", 2 },
    [FORMAT_GME] = { 0xF40, "123-456-STD", 11 },
    [FORMAT_VGS] = { 0x40, "VgsM", 4 },
    [FORMAT_VMP] = { 0x80, "\0PMV", 4 },
};
#define MAX_HEADER 0xF40

struct card_image {
    unsigned char header[MAX_HEADER];
    unsigned char image[CARD_SIZE];
};

static struct save_slot {
    int loaded, present, swap;
    char path[512];
} slots[2];

/* Card RPC diagnostics and failure simulation. */
static atomic_uint card_writes; /* (an autosave is written off the game's thread) */
static int fail_writes, unformatted;
unsigned pc_card_write_count(void) { return card_writes; }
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

static unsigned char* frame(struct card_image* card, int index) { return card->image + index * FRAME_SIZE; }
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

static void free_entry(struct card_image* card, int block)
{
    unsigned char* entry = frame(card, block + 1);
    memset(entry, 0, FRAME_SIZE);
    put32(entry, 0xA0);
    put16(entry + 8, 0xFFFF);
    seal(entry);
}
static void format(struct card_image* card)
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
static enum card_format load_image(struct card_image* card, FILE* f)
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
static int find(struct card_image* card, const char* name);
static int next_block(struct card_image* card, int block);
static struct save_slot* save_slot(int slot);
static void load_native(struct save_slot* folder, int slot);
static int native_count(const char* dir);
static int saving_blocked(const char* what, const char* path);

static char save_dir_setting[512];
static const char* save_root(void)
{
    const char* path = getenv("ROOD_SAVE_DIR");
    if (path && *path)
        return path;
    return save_dir_setting[0] ? save_dir_setting : "pc/save/saves";
}
static void slot_dir(int slot, char* out, size_t size) { snprintf(out, size, "%.480s/slot%d", save_root(), slot + 1); }
/* An isolated save root only imports explicitly supplied inputs. */
static const char* import_source(int slot)
{
    const char* source = getenv(slot ? "ROOD_SAVE_IMPORT2" : "ROOD_SAVE_IMPORT1");
    if (source)
        return *source ? source : NULL;
    source = getenv(slot ? "ROOD_CARD2" : "ROOD_CARD1");
    if (source && *source)
        return source;
    const char* root = getenv("ROOD_SAVE_DIR");
    return root && *root ? NULL : chosen_path(slot);
}

static struct save_slot* save_slot(int slot)
{
    if (slot < 0 || slot > 1)
        return NULL;
    struct save_slot* folder = &slots[slot];
    if (!folder->loaded) {
        folder->loaded = 1;
        load_native(folder, slot);
    }
    return folder->present ? folder : NULL;
}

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
    if (slots[slot].loaded)
        slots[slot].swap = 1;
}
const char* pc_memory_card_path_setting(int slot) { return slot == 0 || slot == 1 ? setting_paths[slot] : ""; }

void pc_memory_card_describe(int slot, char* out, unsigned size)
{
    struct save_slot* folder = save_slot(slot);
    if (!folder) {
        snprintf(out, size, "No saves folder for slot %d", slot + 1);
        return;
    }
    int count = native_count(folder->path);
    snprintf(out, size, "Native saves at %s (%d files)%s", folder->path, count,
        folder->swap ? ". Settings apply on the next file menu check." : "");
}

static int find(struct card_image* card, const char* name)
{
    for (int block = 0; block < 15; block++) {
        unsigned char* entry = frame(card, block + 1);
        if (get32(entry) == 0x51 && !strncmp((char*)entry + 10, name, 21))
            return block;
    }
    return -1;
}
static int next_block(struct card_image* card, int block)
{
    unsigned next = get16(frame(card, block + 1) + 8);
    return next < 15 ? (int)next : -1;
}
static int create(struct card_image* card, const char* name, int blocks)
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

/* Card file extraction and construction for migration tools. */


/* A copy of the file whose directory entry is `block` (malloc'd; *size its bytes), NULL when it is empty, not whole
 * blocks, or its chain is short. */
static unsigned char* file_bytes(struct card_image* card, int block, unsigned* size)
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
static int put_file(struct card_image* card, const char* name, const unsigned char* data, unsigned size)
{
    int block = create(card, name, (int)(size / BLOCK_SIZE));
    if (block < 0)
        return -1;
    for (unsigned done = 0; done < size; done += BLOCK_SIZE, block = next_block(card, block))
        memcpy(card->image + (block + 1) * BLOCK_SIZE, data + done, BLOCK_SIZE);
    return 0;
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

static int is_file(int slot, int file) { return (file >= 1 && file <= PC_NATIVE_SAVE_FILES) || (slot == 0 && pc_native_save_is_auto(file)); }
static void file_path(const char* dir, int file, const char* suffix, char path[640])
{
    snprintf(path, 640, "%s/BASLUS-01040%s%d.%s", dir, pc_native_save_is_auto(file) ? "AUTO" : "VAG",
        pc_native_save_is_auto(file) ? file - PC_NATIVE_SAVE_AUTO_BASE : file, suffix);
}
static void native_path(const char* dir, int file, char path[640]) { file_path(dir, file, "json", path); }
/* A save's picture is a PNG beside its JSON: the JSON's "picture" block says it is there. */
static void picture_path(const char* dir, int file, char path[640]) { file_path(dir, file, "png", path); }

/* The JSON file of save `file` in slot `slot` (the Merlose mod's bigger bag keeps its file beside it: bigbag_file.c);
 * 0 when the slot has no folder */
int pc_native_save_file_path(int slot, int file, char* out, int size)
{
    struct save_slot* folder = save_slot(slot);
    char path[640];
    if (!folder || !is_file(slot, file))
        return 0;
    native_path(folder->path, file, path);
    return snprintf(out, (size_t)size, "%s", path) < size;
}

static int exists(const char* path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static int native_count(const char* dir)
{
    int count = 0;
    for (int file = 1; file <= PC_NATIVE_SAVE_AUTO_BASE + PC_NATIVE_SAVE_AUTO_FILES; ++file) {
        char path[640];
        native_path(dir, file, path);
        count += is_file(0, file) && exists(path);
    }
    return count;
}

static int native_read(const char* path, pc_game_save* save, pc_store* storage)
{
    unsigned char* json;
    size_t length;
    if (ss_payload_read(path, PC_GAME_SAVE_LIMIT, &json, &length))
        return -1;
    enum pc_game_save_result result = pc_game_save_decode_storage(json, length, save, storage);
    free(json);
    if (result != PC_GAME_SAVE_OK)
        fprintf(stderr, "[save] %s: %s\n", path,
            result == PC_GAME_SAVE_VERSION_UNSUPPORTED ? "unsupported JSON version" : "invalid JSON save");
    return result == PC_GAME_SAVE_OK ? 0 : -1;
}

int pc_native_save_read_storage(int slot, int file, pc_game_save* save, pc_store* storage)
{
    struct save_slot* folder = save_slot(slot);
    if (!folder || !is_file(slot, file))
        return -1;
    char path[640];
    native_path(folder->path, file, path);
    return exists(path) ? native_read(path, save, storage) : PC_NATIVE_SAVE_ABSENT;
}

/* The saves the list screens offer: every file of both folders, slot one's first. Returns how many (up to max). */
int pc_native_save_list(unsigned char* slots, unsigned char* files, int max)
{
    pc_autosave_wait(); /* (one being written is in the list, and a save made from it is newer) */
    int count = 0;
    for (int slot = 0; slot < 2; ++slot) {
        struct save_slot* folder = save_slot(slot);
        if (!folder)
            continue;
        for (int file = 1; file <= PC_NATIVE_SAVE_AUTO_BASE + PC_NATIVE_SAVE_AUTO_FILES && count < max; ++file) {
            char path[640];
            native_path(folder->path, file, path);
            if (!is_file(slot, file) || !exists(path))
                continue;
            slots[count] = (unsigned char)slot;
            files[count++] = (unsigned char)file;
        }
    }
    return count;
}

/* The file number a new save takes in a folder: the lowest unused one, 0 when all of them are. */
int pc_native_save_next_file(int slot)
{
    struct save_slot* folder = save_slot(slot);
    if (!folder)
        return 0;
    for (int file = 1; file <= PC_NATIVE_SAVE_FILES; ++file) {
        char path[640];
        native_path(folder->path, file, path);
        if (!exists(path))
            return file;
    }
    return 0;
}

int pc_native_save_picture_read(int slot, int file, unsigned char** bytes, size_t* size)
{
    struct save_slot* folder = save_slot(slot);
    if (!folder || !is_file(slot, file))
        return -1;
    char path[640];
    picture_path(folder->path, file, path);
    return ss_payload_read(path, PC_GAME_SAVE_LIMIT, bytes, size);
}

/* Replaces the picture; no bytes removes it (a save made without one has none). */
int pc_native_save_picture_write(int slot, int file, const void* bytes, size_t size)
{
    if (!is_file(slot, file) || !pc_native_save_can_write(slot))
        return -1;
    char path[640];
    picture_path(slots[slot].path, file, path);
    if (!bytes || !size)
        return exists(path) && remove(path) ? -1 : 0;
    if (ss_mkdirs(slots[slot].path))
        return -1;
    return ss_payload_write(path, bytes, size);
}

int pc_native_save_read(int slot, int file, pc_game_save* save)
{
    return pc_native_save_read_storage(slot, file, save, NULL);
}

int pc_native_save_can_write(int slot)
{
    struct save_slot* folder = save_slot(slot);
    return folder && !saving_blocked("save", folder->path);
}

int pc_native_save_write(int slot, int file, const pc_game_save* save, const pc_store* storage)
{
    if (!is_file(slot, file) || !pc_native_save_can_write(slot))
        return -1;
    struct save_slot* folder = &slots[slot];
    char path[640];
    native_path(folder->path, file, path);
    int replacing = exists(path);
    if ((replacing && native_read(path, NULL, NULL)) || ss_mkdirs(folder->path))
        return -1;
    unsigned char* json;
    size_t length;
    if (pc_game_save_encode_storage(save, storage, &json, &length))
        return -1;
    int result = replacing ? ss_payload_write(path, json, length) : ss_payload_create(path, json, length);
    free(json);
    if (!result)
        ++card_writes;
    else
        fprintf(stderr, "[save] cannot publish %s: %s\n", path, strerror(errno));
    return result;
}

static void room_picture_path(const char* dir, int zone, int room, char path[640])
{
    snprintf(path, 640, "%s/rooms/z%d_r%d.png", dir, zone, room);
}

int pc_native_save_room_picture_write(int zone, int room, const void* bytes, size_t size)
{
    char dir[600], path[640];
    if (!pc_native_save_can_write(0))
        return -1;
    snprintf(dir, sizeof dir, "%s/rooms", slots[0].path);
    room_picture_path(slots[0].path, zone, room, path);
    return ss_mkdirs(dir) ? -1 : ss_payload_write(path, bytes, size);
}

int pc_native_save_auto_dir(char* dir, size_t size)
{
    if (!pc_native_save_can_write(0))
        return -1;
    return (size_t)snprintf(dir, size, "%s", slots[0].path) < size ? 0 : -1;
}

static int comparable(const pc_game_save* save, const pc_store* storage, unsigned char** json, size_t* size)
{
    pc_game_save* bare = pc_game_save_copy(save);
    int result;
    if (!bare)
        return -1;
    pc_game_save_forget_moment(bare);
    result = pc_game_save_encode_storage(bare, storage, json, size);
    free(bare);
    return result;
}

static int same_saves(const pc_game_save* a, const pc_store* a_storage, const pc_game_save* b, const pc_store* b_storage)
{
    unsigned char *x = NULL, *y = NULL;
    size_t x_size = 0, y_size = 0;
    int same = !comparable(a, a_storage, &x, &x_size) && !comparable(b, b_storage, &y, &y_size) && x_size == y_size && !memcmp(x, y, x_size);
    free(x);
    free(y);
    return same;
}

/* A journey is its id and the clears before it: a game begun from a clear save has the id of the game that was cleared. */
struct dated {
    unsigned id, clears, generation;
    int read; /* the file is there and this game's */
    int held; /* the save this game goes on from: the save menu and the container look for it, so no autosave replaces it */
};

static struct dated dated(const pc_game_save* save)
{
    struct dated d = { .generation = pc_game_save_generation(save), .read = 1 };
    pc_game_save_journey(save, &d.id, &d.clears);
    return d;
}

static int same_journey(const struct dated* a, const struct dated* b) { return a->read && b->read && a->id == b->id && a->clears == b->clears; }

/* The autosave a full set gives up: the oldest of the journey not played for longest (its newest save of any kind is the oldest), and
 * not of `playing` while another has one. 0: none can be read. */
static int auto_to_give_up(const struct dated* all, const struct dated* playing)
{
    const int end = PC_NATIVE_SAVE_AUTO_BASE + PC_NATIVE_SAVE_AUTO_FILES;
    int given = 0, given_playing = 0;
    unsigned given_played = 0;
    for (int number = PC_NATIVE_SAVE_AUTO_BASE + 1; number <= end; ++number) {
        if (!all[number].read || all[number].held)
            continue;
        int is_playing = same_journey(&all[number], playing);
        unsigned played = 0;
        for (int i = 1; i <= end; ++i)
            if (same_journey(&all[i], &all[number]) && all[i].generation > played)
                played = all[i].generation;
        if (!given || is_playing < given_playing
            || (is_playing == given_playing
                && (played < given_played || (played == given_played && all[number].generation < all[given].generation))))
            given = number, given_playing = is_playing, given_played = played;
    }
    return given;
}

int pc_native_save_auto_write(const char* dir, int files, pc_game_save* save, const pc_store* storage, int* file)
{
    pc_game_save* other = pc_game_save_copy(NULL);
    pc_store* other_storage = malloc(sizeof *other_storage);
    unsigned newest = pc_game_save_generation(save); /* (the journey's: slot two's saves too) */
    int target = 0, vacant = 0, last = 0, held = 0, result = PC_AUTOSAVE_FAILED;
    struct dated all[PC_NATIVE_SAVE_AUTO_BASE + PC_NATIVE_SAVE_AUTO_FILES + 1] = { 0 };
    const struct dated playing = dated(save);
    char path[640], picture[640], from[640];

    for (int number = 1; other && other_storage && number <= PC_NATIVE_SAVE_AUTO_BASE + PC_NATIVE_SAVE_AUTO_FILES; ++number) {
        if (!is_file(0, number))
            continue;
        native_path(dir, number, path);
        if (!exists(path)) {
            if (pc_native_save_is_auto(number) && !vacant)
                vacant = number;
            continue;
        }
        if (native_read(path, other, NULL)) /* (another version's, or damaged: not this game's to replace) */
            continue;
        all[number] = dated(other);
        all[number].held = pc_native_save_is_auto(number) && pc_game_save_goes_on_from(save, other);
        held |= all[number].held;
        if (all[number].generation > newest)
            newest = all[number].generation;
    }
    /* the journey's newest is what this one is compared with; of the others but the held one, from the newest back, the last of its `files`
     * is the next to go (any older were left by a larger count) */
    for (int number = PC_NATIVE_SAVE_AUTO_BASE + 1; number <= PC_NATIVE_SAVE_AUTO_BASE + PC_NATIVE_SAVE_AUTO_FILES; ++number)
        if (same_journey(&all[number], &playing) && (!last || all[number].generation > all[last].generation))
            last = number;
    int turns = held && files > 1 ? files - 1 : files;
    for (int count = 0; count < turns && (target || !count); ++count) {
        int next = 0;
        for (int number = PC_NATIVE_SAVE_AUTO_BASE + 1; number <= PC_NATIVE_SAVE_AUTO_BASE + PC_NATIVE_SAVE_AUTO_FILES; ++number)
            if (same_journey(&all[number], &playing) && !all[number].held && (!target || all[number].generation < all[target].generation)
                && (!next || all[number].generation > all[next].generation))
                next = number;
        target = next;
    }
    if (!target)
        target = vacant ? vacant : auto_to_give_up(all, &playing);
    if (!target)
        goto done;
    if (last) {
        native_path(dir, last, path);
        if (!native_read(path, other, other_storage) && same_saves(save, storage, other, other_storage)) {
            result = PC_AUTOSAVE_UNCHANGED;
            goto done;
        }
    }

    unsigned char *bytes = NULL, *old = NULL, *json = NULL;
    size_t size = 0, old_size = 0, length = 0;
    int zone, room;
    pc_game_save_room(save, &zone, &room);
    room_picture_path(dir, zone, room, from);
    picture_path(dir, target, picture);
    int had = exists(picture) && !ss_payload_read(picture, PC_GAME_SAVE_LIMIT, &old, &old_size);
    int has = exists(from) && !ss_payload_read(from, PC_GAME_SAVE_LIMIT, &bytes, &size);
    pc_game_save_as_auto(save, newest == (unsigned)-1 ? newest : newest + 1, has ? bytes : NULL, size);
    native_path(dir, target, path);
    if ((!exists(picture) || had) && !ss_mkdirs(dir) && !pc_game_save_encode_storage(save, storage, &json, &length)) {
        /* the picture goes first: the JSON says it is there */
        int shown = has ? ss_payload_write(picture, bytes, size) : had ? remove(picture) : 0;
        if (!shown && !ss_payload_write(path, json, length)) {
            result = PC_AUTOSAVE_WRITTEN;
            *file = target;
            ++card_writes;
        } else {
            fprintf(stderr, "[save] cannot publish %s: %s\n", path, strerror(errno));
            if (had)
                ss_payload_write(picture, old, old_size);
            else
                remove(picture);
        }
    }
    free(json);
    free(bytes);
    free(old);
done:
    free(other);
    free(other_storage);
    return result;
}

/* The Merlose mod's bigger bag moves an old save's bag file along (pc/src/bigbag_file.c); nothing without it. */
__attribute__((weak)) void pc_bigbag_imported(const char* sidecar_path, const void* payload, unsigned size,
    const char* json_path, const void* json, size_t length)
{
    (void)sidecar_path, (void)payload, (void)size, (void)json_path, (void)json, (void)length;
}

static int import_payload(const char* path, const void* bytes, unsigned size, const char* sidecar_path)
{
    unsigned char* json;
    size_t length;
    unsigned char* sidecar = NULL;
    size_t sidecar_size = 0;
    ss_payload_read(sidecar_path, PC_GAME_SAVE_LIMIT, &sidecar, &sidecar_size);
    int converted = pc_game_save_import_payload(bytes, size, sidecar, sidecar_size, &json, &length);
    free(sidecar);
    if (converted) {
        fprintf(stderr, "[save] invalid legacy payload for %s\n", path);
        return 1;
    }
    int result = ss_payload_create(path, json, length);
    if (result == 0)
        pc_bigbag_imported(sidecar_path, bytes, size, path, json, length);
    free(json);
    return result;
}

/* RSAV inputs precede the old card. Remember each migrated file so deletion
 * from the JSON slot does not reimport the old copy on startup. */
static void migrate_rsav(const char* dir)
{
    for (int file = 1; file <= 5; ++file) {
        char name[24], source[640], target[640];
        snprintf(name, sizeof name, "BASLUS-01040VAG%d", file);
        snprintf(source, sizeof source, "%s/%s.rsav", dir, name);
        native_path(dir, file, target);
        if (!exists(source) || was_imported(dir, name))
            continue;
        if (exists(target)) {
            mark_imported(dir, name);
            continue;
        }
        unsigned char* bytes;
        size_t size;
        if (ss_payload_read(source, PC_GAME_SAVE_LIMIT, &bytes, &size))
            continue;
        const unsigned char* payload;
        unsigned length;
        char sidecar[640];
        snprintf(sidecar, sizeof sidecar, "%s/%s.container", dir, name);
        if (!pc_game_save_rsav_payload(bytes, size, name, &payload, &length)
            && !import_payload(target, payload, length, sidecar))
            mark_imported(dir, name);
        free(bytes);
    }
}

/* Copies the game's saves (BASLUS-01040*) of the card file `path` into `dir` as native saves, those not there yet only;
 * a matching legacy container sidecar is included in the JSON. The card file is only read. Returns how many saves were added, or -1 when the
 * file is no card image this port reads (or the folder cannot be made). */
static int import_card_file(const char* path, const char* dir)
{
    struct card_image scratch;
    FILE* f = fopen(path, "rb");
    int added = 0, failed = 0;

    if (!f)
        return -1;
    enum card_format format = load_image(&scratch, f);
    fclose(f);
    if (format == FORMAT_UNKNOWN) {
        fprintf(stderr, "[card] %s is not a memory card image this port reads: nothing imported from it\n", path);
        return -1;
    }
    if (ss_mkdirs(dir)) {
        fprintf(stderr, "[card] cannot make %s: %s\n", dir, strerror(errno));
        return -1;
    }
    for (int file = 1; file <= 5; ++file) {
        char name[24], target[640];
        snprintf(name, sizeof name, "BASLUS-01040VAG%d", file);
        int block = find(&scratch, name);
        if (block < 0)
            continue;
        native_path(dir, file, target);
        if (exists(target) || was_imported(dir, name))
            continue;
        unsigned size;
        unsigned char* bytes = file_bytes(&scratch, block, &size);
        if (!bytes)
            continue;
        char sidecar[640];
        snprintf(sidecar, sizeof sidecar, "%s.container%d", path, file);
        int result = import_payload(target, bytes, size, sidecar);
        if (result == 0)
            ++added;
        else if (result < 0 && errno != EEXIST)
            failed = 1;
        free(bytes);
    }
    if (failed)
        return -1;
    mark_imported(dir, path);
    fprintf(stderr, "[card] imported %d save%s from %s into %s (the card file is left as it was)\n", added,
        added == 1 ? "" : "s", path, dir);
    return added;
}

static void load_native(struct save_slot* folder, int slot)
{
    struct stat st;
    const char* source = import_source(slot);

    slot_dir(slot, folder->path, sizeof folder->path);
    migrate_rsav(folder->path);
    if (source && !stat(source, &st) && S_ISREG(st.st_mode) && !was_imported(folder->path, source))
        import_card_file(source, folder->path);
    int present = !stat(folder->path, &st) && S_ISDIR(st.st_mode);
    folder->present = slot == 0 || present;
    if (present)
        fprintf(stderr, "[card] slot %d: native saves in %s (%d)\n", slot + 1, folder->path, native_count(folder->path));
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
        if (slots[slot].loaded)
            slots[slot].swap = 1;
}
const char* pc_save_dir_setting(void) { return save_dir_setting; }
void pc_memory_card_reload(int slot)
{
    if (slot >= 0 && slot <= 1 && slots[slot].loaded)
        slots[slot].swap = 1;
}

/* The slot's saves as a raw 128 KiB card image at `path` (a new file: one that exists is never replaced), for an
 * emulator. 0, or -1 with the reason in msg. */
int pc_save_export_card(int slot, const char* path, char* msg, unsigned size)
{
    struct card_image out;
    struct save_slot* folder = save_slot(slot);
    struct stat st;
    char parent[600];
    int files = 0, ok;

    if (!folder)
        return snprintf(msg, size, "Slot %d has no save folder", slot + 1), -1;
    if (!*path || !stat(path, &st))
        return snprintf(msg, size, "%s exists already; choose a new file", *path ? path : "No file named"), -1;
    memset(&out, 0, sizeof out);
    format(&out);
    for (int file = 1; file <= 5; ++file) {
        char source[640], name[24];
        native_path(folder->path, file, source);
        if (!exists(source))
            continue;
        unsigned char* json;
        size_t length;
        if (ss_payload_read(source, PC_GAME_SAVE_LIMIT, &json, &length))
            return snprintf(msg, size, "Cannot read save %d", file), -1;
        unsigned char bytes[PC_GAME_CARD_BYTES];
        ok = pc_game_save_export_payload(json, length, bytes) == 0;
        free(json);
        snprintf(name, sizeof name, "BASLUS-01040VAG%d", file);
        if (!ok || put_file(&out, name, bytes, sizeof bytes))
            return snprintf(msg, size, "Invalid save %d", file), -1;
        ++files;
    }
    snprintf(parent, sizeof parent, "%s", path);
    char* slash = strrchr(parent, '/');
    if (slash) {
        *slash = 0;
        ss_mkdirs(parent);
    }
    if (ss_payload_create(path, out.image, CARD_SIZE))
        return snprintf(msg, size, "Cannot write %s: %s", path, strerror(errno)), -1;
    snprintf(msg, size, "Exported %d save file%s to %s", files, files == 1 ? "" : "s", path);
    return 0;
}

/* Adds the saves of the card file at `path` that the slot's folder does not have yet (the one-time import, again by
 * hand). Returns how many, or -1 with the reason in msg. */
int pc_save_import_card(int slot, const char* path, char* msg, unsigned size)
{
    char dir[512];
    int added;
    if (slot < 0 || slot > 1)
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
    if (slots[slot].swap) {
        slots[slot].swap = 0;
        slots[slot].loaded = 0;
    }
    return save_slot(slot) != NULL;
}

pc_save_card_status pc_save_card_get_status(int slot)
{
    if (!save_slot(slot))
        return PC_SAVE_CARD_ABSENT;
    return unformatted ? PC_SAVE_CARD_UNFORMATTED : PC_SAVE_CARD_READY;
}

int pc_save_card_format(int slot)
{
    struct save_slot* folder = save_slot(slot);
    pc_autosave_wait();
    if (!folder || saving_blocked("format", folder->path) || ss_mkdirs(folder->path))
        return 0;
    for (int file = 1; file <= PC_NATIVE_SAVE_AUTO_BASE + PC_NATIVE_SAVE_AUTO_FILES; ++file) {
        char path[640];
        if (!is_file(slot, file))
            continue;
        native_path(folder->path, file, path);
        if (exists(path) && remove(path))
            return 0;
        picture_path(folder->path, file, path);
        if (exists(path) && remove(path))
            return 0;
    }
    unformatted = 0;
    return 1;
}

int pc_save_slot_count(int slot)
{
    struct save_slot* folder = save_slot(slot);
    return folder ? native_count(folder->path) : 0;
}

/* The editor's Room Browser can refuse saves while the game is in a room it
 * was warped to (room_warp.c): a save there would resume in that room. The
 * game sees a card that cannot be written. */
int pc_room_warp_blocks_saving(void) __attribute__((weak));
static int saving_blocked(const char* what, const char* path)
{
    if (fail_writes) {
        fprintf(stderr, "[card] %s %s refused: the card RPC's fail_writes\n", what, path);
        return 1;
    }
    if (!pc_room_warp_blocks_saving || !pc_room_warp_blocks_saving())
        return 0;
    fprintf(stderr, "[card] %s %s refused: warped by the Room Browser (Return, or allow saving there)\n", what, path);
    return 1;
}
