/* Native save codec, atomic payload storage and legacy input migration. */
#define _DEFAULT_SOURCE
#define _XOPEN_SOURCE 700
#include <assert.h>
#include <ftw.h>
#include <stdint.h>
#include <signal.h>
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include "platform.h"
#include "autosave_writer.h"
#include "memory_card.h"
#include "game_save.h"
#include "room_warp.h"
#include "ui/container_store.h"
#include "save_store.h"

void pc_memory_card_set_path(int slot, const char* path);
void pc_memory_card_reload(int slot);
void pc_card_test_flags(int fail, int new_card);
int pc_save_export_card(int slot, const char* path, char* msg, unsigned size);
int pc_save_import_card(int slot, const char* path, char* msg, unsigned size);

#define BLOCK 0x2000
#define SAVE_BYTES (3 * BLOCK)
#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #cond); \
            exit(1); \
        } \
    } while (0)

static char root[512];

static void path_of(char* out, size_t size, const char* tail) { snprintf(out, size, "%s/%s", root, tail); }

static unsigned char* read_all(const char* path, size_t* size)
{
    FILE* f = fopen(path, "rb");
    unsigned char* buf;
    long n;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc((size_t)n + 1);
    CHECK(fread(buf, 1, (size_t)n, f) == (size_t)n);
    fclose(f);
    *size = (size_t)n;
    return buf;
}
static void test_payload(void)
{
    char dir[600], path[640];
    unsigned char* read;
    size_t size;
    const unsigned char first[] = {0, 1, 2, 3};
    const unsigned char second[] = {7, 9, 0};

    path_of(dir, sizeof dir, "folder/deep/slot1");
    CHECK(!ss_mkdirs(dir));
    snprintf(path, sizeof path, "%s/payload", dir);
    CHECK(!ss_payload_create(path, first, sizeof first));
    CHECK(ss_payload_create(path, second, sizeof second) == -1);
    CHECK(ss_payload_read(path, sizeof first - 1, &read, &size) == -1);
    CHECK(!ss_payload_read(path, sizeof first, &read, &size));
    CHECK(size == sizeof first && !memcmp(read, first, size));
    free(read);
    CHECK(!ss_payload_write(path, second, sizeof second));
    CHECK(!ss_payload_read(path, sizeof first, &read, &size));
    CHECK(size == sizeof second && !memcmp(read, second, size));
    free(read);
}

/* ---- game_save.cpp: the place, and version 1 without it ---- */
/* The disc's rooms, a test double (room_catalog.c): the room `placed` is in, with three parts, two doors and two spawn
 * lines, and its neighbours with as many. */
static const pc_room_info disc_rooms[] = {
    { .zone = 9, .room = 18, .parts = 3, .inner_doors = 2, .spawns = 2 },
    { .zone = 9, .room = 17, .parts = 3, .inner_doors = 2, .spawns = 2 },
    { .zone = 8, .room = 18, .parts = 3, .inner_doors = 2, .spawns = 2 },
};
int pc_rooms_count(void) { return 3; }
const pc_room_info* pc_rooms_get(int i) { return i >= 0 && i < 3 ? &disc_rooms[i] : NULL; }

static pc_game_save placed(void)
{
    pc_game_save save = {0};
    save.settings.slotState = save.fileIdentity.slotState = 0xf2345678u;
    save.location.zone = 9;
    save.location.room = 18;
    save.location.entryFacing = 3;
    save.place = (pc_saved_place) { PC_SAVE_PLACE_ROOM, 9, 18, 1234 };
    save.roomState = (pc_saved_room_state) { .zone = 9, .room = 18 };
    return save;
}

static char* encoded(const pc_game_save* save)
{
    unsigned char* json;
    size_t size;
    CHECK(!pc_game_save_encode_storage(save, NULL, &json, &size));
    CHECK(json[size] == 0);
    return (char*)json;
}

/* `json` with its one `from` made `to`: what decoding it says. */
static int decode_with(const char* json, const char* from, const char* to, pc_game_save* save)
{
    const char* at = strstr(json, from);
    CHECK(at && !strstr(at + 1, from));
    char* changed = malloc(strlen(json) + strlen(to) + 1);
    CHECK(changed);
    sprintf(changed, "%.*s%s%s", (int)(at - json), json, to, at + strlen(from));
    int result = pc_game_save_decode_storage(changed, strlen(changed), save, NULL);
    free(changed);
    return result;
}

/* `json` without its one `part`, in place. */
static void cut(char* json, const char* part)
{
    char* at = strstr(json, part);
    CHECK(at && !strstr(at + 1, part));
    memmove(at, at + strlen(part), strlen(at + strlen(part)) + 1);
}

static const char room_state[] = ",\"roomState\":{\"zone\":9,\"room\":18,\"parts\":[],\"doors\":[],\"spawns\":[]}";

static void test_place(void)
{
    const char place[] = ",\"place\":{\"kind\":0,\"zone\":9,\"room\":18,\"facing\":1234}";
    pc_game_save save = placed(), read;
    unsigned char* json;
    size_t size;

    char* text = encoded(&save);
    CHECK(!strncmp(text, "{\"version\":3,", 13));
    CHECK(pc_game_save_decode_storage(text, strlen(text), &read, NULL) == PC_GAME_SAVE_OK);
    CHECK(read.place.kind == PC_SAVE_PLACE_ROOM && read.place.zone == 9 && read.place.room == 18 && read.place.facing == 1234);
    char* again = encoded(&read);
    CHECK(!strcmp(text, again));
    free(again);
    CHECK(decode_with(text, "\"facing\":1234", "\"facing\":4095", &read) == PC_GAME_SAVE_OK && read.place.facing == 4095);
    CHECK(decode_with(text, "\"facing\":1234", "\"facing\":4096", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, "\"facing\":1234", "\"facing\":-1", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, "\"room\":18,\"facing\"", "\"room\":17,\"facing\"", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, "\"zone\":9,\"room\":18,\"facing\"", "\"zone\":8,\"room\":18,\"facing\"", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, "\"place\":{\"kind\":1", "\"place\":{\"kind\":0", &read) == PC_GAME_SAVE_INVALID); /* no save point */
    CHECK(decode_with(text, "\"place\":{\"kind\":1", "\"place\":{\"kind\":2", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, "\"version\":3", "\"version\":4", &read) == PC_GAME_SAVE_VERSION_UNSUPPORTED);
    CHECK(decode_with(text, "\"version\":3", "\"version\":0", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, "\"version\":3", "\"version\":1", &read) == PC_GAME_SAVE_INVALID); /* version 1 has no place */
    free(text);

    save.place.room = 17;
    CHECK(pc_game_save_encode_storage(&save, NULL, &json, &size) == -1);

    /* A version 1 save: the same document without the place and the room state. */
    save = placed();
    save.saveLocation = 3;
    save.place.kind = PC_SAVE_PLACE_POINT;
    text = encoded(&save);
    CHECK(decode_with(text, place, "", &read) == PC_GAME_SAVE_INVALID); /* later versions need one */
    cut(text, place);
    cut(text, room_state);
    CHECK(decode_with(text, "\"version\":3", "\"version\":1", &read) == PC_GAME_SAVE_OK);
    CHECK(read.place.kind == PC_SAVE_PLACE_POINT && read.place.zone == 9 && read.place.room == 18 && read.place.facing == 3 * 1024);
    CHECK(read.saveLocation == 3 && read.location.entryFacing == 3 && read.settings.slotState == save.settings.slotState);
    char* migrated = encoded(&read);
    CHECK(!strncmp(migrated, "{\"version\":3,", 13) && strstr(migrated, "\"facing\":3072}"));
    free(migrated);
    free(text);
}

/* The room's parts, doors and spawn lines, and version 2 without them. */
static void test_room_state(void)
{
    const char recorded[] = ",\"roomState\":{\"zone\":9,\"room\":18,"
                            "\"parts\":[{\"part\":0,\"shown\":1},{\"part\":1,\"shown\":0},{\"part\":2,\"shown\":1}],"
                            "\"doors\":[{\"door\":0,\"open\":0},{\"door\":1,\"open\":1}],"
                            "\"spawns\":[{\"line\":0,\"standing\":0},{\"line\":1,\"standing\":1}]}";
    pc_game_save save = placed(), read, untouched;
    unsigned char* json;
    size_t size;
    save.roomState = (pc_saved_room_state) {
        .zone = 9, .room = 18, .partCount = 3, .doorCount = 2, .spawnCount = 2,
        .partShown = { 1, 0, 1 }, .doorOpen = { 0, 1 }, .spawnStanding = { 0, 1 }
    };
    char* text = encoded(&save);
    CHECK(strstr(text, recorded));
    CHECK(pc_game_save_decode_storage(text, strlen(text), &read, NULL) == PC_GAME_SAVE_OK);
    CHECK(!memcmp(&read.roomState, &save.roomState, sizeof read.roomState));
    char* again = encoded(&read);
    CHECK(!strcmp(text, again));
    free(again);

    /* The control, one byte from the record: accepted, and read as it says. */
    CHECK(decode_with(text, "{\"part\":1,\"shown\":0}", "{\"part\":1,\"shown\":1}", &read) == PC_GAME_SAVE_OK && read.roomState.partShown[1] == 1);

    /* Refused, the caller's state left alone: a part, a door or a line the room does not have, one missing, twice, or in no known state; */
    memset(&read, 0x5a, sizeof read);
    untouched = read;
    CHECK(decode_with(text, "{\"part\":2,\"shown\":1}", "{\"part\":2,\"shown\":1},{\"part\":3,\"shown\":1}", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, ",{\"part\":2,\"shown\":1}", "", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, "\"part\":2", "\"part\":1", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, "{\"part\":1,\"shown\":0}", "{\"part\":1,\"shown\":2}", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, "{\"door\":1,\"open\":1}", "{\"door\":1,\"open\":1},{\"door\":2,\"open\":0}", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, ",{\"door\":1,\"open\":1}", "", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, "{\"door\":1,\"open\":1}", "{\"door\":1,\"open\":2}", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, "{\"door\":1,\"open\":1}", "{\"door\":1,\"open\":1,\"locked\":1}", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, "{\"line\":1,\"standing\":1}", "{\"line\":1,\"standing\":1},{\"line\":2,\"standing\":0}", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, ",{\"line\":1,\"standing\":1}", "", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, "{\"line\":1,\"standing\":1}", "{\"line\":0,\"standing\":1}", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, "{\"line\":1,\"standing\":1}", "{\"line\":1,\"standing\":2}", &read) == PC_GAME_SAVE_INVALID);
    /* another room's, */
    CHECK(decode_with(text, "\"roomState\":{\"zone\":9,\"room\":18", "\"roomState\":{\"zone\":9,\"room\":17", &read) == PC_GAME_SAVE_INVALID);
    CHECK(decode_with(text, "\"roomState\":{\"zone\":9", "\"roomState\":{\"zone\":8", &read) == PC_GAME_SAVE_INVALID);
    /* and none at all, but in a version 2 save, which records nothing. */
    CHECK(decode_with(text, recorded, "", &read) == PC_GAME_SAVE_INVALID);
    CHECK(!memcmp(&read, &untouched, sizeof read));
    CHECK(decode_with(text, "\"version\":3", "\"version\":2", &read) == PC_GAME_SAVE_INVALID);
    cut(text, recorded);
    CHECK(decode_with(text, "\"version\":3", "\"version\":2", &read) == PC_GAME_SAVE_OK);
    CHECK(read.place.kind == PC_SAVE_PLACE_ROOM && read.place.facing == 1234);
    CHECK(read.roomState.zone == 9 && read.roomState.room == 18 && !read.roomState.partCount && !read.roomState.doorCount && !read.roomState.spawnCount);
    char* migrated = encoded(&read);
    CHECK(!strncmp(migrated, "{\"version\":3,", 13) && strstr(migrated, room_state));
    free(migrated);
    free(text);

    /* Never written: a room the disc does not have, a count that is not the room's, a save point with a room's state. */
    save.place.room = save.location.room = save.roomState.room = 16;
    CHECK(pc_game_save_encode_storage(&save, NULL, &json, &size) == -1);
    save.place.room = save.location.room = save.roomState.room = 18;
    save.roomState.partCount = 2;
    CHECK(pc_game_save_encode_storage(&save, NULL, &json, &size) == -1);
    save.roomState.partCount = 3;
    save.saveLocation = 3;
    save.place.kind = PC_SAVE_PLACE_POINT;
    CHECK(pc_game_save_encode_storage(&save, NULL, &json, &size) == -1);
}

/* ---- memory_card.c ---- */
static void card_check(int slot) { CHECK(pc_save_card_probe(slot)); }

static int count_files(void)
{
    return pc_save_slot_count(0);
}
static void use_native(const char* folder, const char* import)
{
    pc_setenv("ROOD_SAVE_DIR", folder);
    if (import)
        pc_setenv("ROOD_SAVE_IMPORT1", import);
    else
        pc_unsetenv("ROOD_SAVE_IMPORT1");
    pc_memory_card_reload(0);
    card_check(0);
}

static void test_cards(void)
{
    char card_path[600], seed[600], saves[600], slot1[640], out[600], file[700], message[300];
    unsigned char bytes[SAVE_BYTES];
    pc_game_save save = {0}, decoded;
    static pc_store storage;
    unsigned char *before, *after, *payload, *back;
    size_t before_size, after_size, length;
    struct stat st_before, st_after;

    path_of(card_path, sizeof card_path, "a.mcd");
    path_of(saves, sizeof saves, "saves");
    path_of(out, sizeof out, "out.mcd");
    snprintf(slot1, sizeof slot1, "%s/slot1", saves);
    pc_unsetenv("ROOD_CARD1");
    pc_unsetenv("ROOD_CARD2");
    save.playTime.t.h = 8;
    save.settings.slotState = 0xf2345678u;
    save.settings.key = 0x87654321u;
    save.fileIdentity.slotState = save.settings.slotState;
    save.fileIdentity.key = save.settings.key;
    save.fileIdentity.generation = 1;
    save.saveLocation = 67;
    path_of(seed, sizeof seed, "seed");
    use_native(seed, NULL);
    CHECK(!pc_native_save_write(0, 1, &save, NULL));
    CHECK(!pc_save_export_card(0, card_path, message, sizeof message));
    snprintf(file, sizeof file, "%s.container1", card_path);
    pc_store_clear(&storage);
    vs_main_inventoryMisc item = {.id = 323, .count = 1};
    pc_store_item node = {0};
    memcpy(node.rec, &item, sizeof item);
    for (int i = 0; i < 300; ++i)
        CHECK(pc_store_push(&storage, itemCategoryMisc, &node) == i + 1);
    size_t sidecar_size = pc_store_serialize(&storage, 0, NULL, 0);
    unsigned char* sidecar = malloc(sidecar_size);
    CHECK(sidecar);
    pc_store_serialize(&storage, pc_store_digest(&save.container), sidecar, sidecar_size);
    CHECK(!ss_payload_write(file, sidecar, sidecar_size));
    free(sidecar);

    before = read_all(card_path, &before_size);
    CHECK(!stat(card_path, &st_before));
    use_native(saves, card_path);
    CHECK(count_files() == 1);
    CHECK(!pc_native_save_read_storage(0, 1, &decoded, &storage));
    CHECK(storage.valid && pc_store_count(&storage, itemCategoryMisc) == 300);
    CHECK(decoded.playTime.t.h == 8 && decoded.saveLocation == 67 && decoded.settings.slotState == save.settings.slotState);
    CHECK(decoded.fileIdentity.generation == 1 && decoded.settings.saveFileGeneration == 0);
    after = read_all(card_path, &after_size);
    CHECK(!stat(card_path, &st_after));
    CHECK(after && before_size == after_size && !memcmp(after, before, before_size));
    CHECK(st_before.st_mtime == st_after.st_mtime);
    free(before);
    free(after);

    snprintf(file, sizeof file, "%s/BASLUS-01040VAG1.json", slot1);
    CHECK(!ss_payload_read(file, PC_GAME_SAVE_LIMIT, &payload, &length));
    CHECK(!pc_native_save_write(0, 1, &decoded, &storage));
    after = read_all(file, &after_size);
    CHECK(after && length == after_size && !memcmp(payload, after, length));
    free(after);
    CHECK(ss_payload_read(file, length - 1, &after, &after_size) == -1);

    /* Export uses the decoded JSON and never replaces an existing image. */
    CHECK(!pc_game_save_export_payload(payload, length, bytes));
    CHECK(!pc_save_export_card(0, out, message, sizeof message));
    CHECK(pc_save_export_card(0, out, message, sizeof message) == -1);
    back = read_all(out, &after_size);
    CHECK(back && after_size == 0x20000 && !memcmp(back + BLOCK, bytes, sizeof bytes));
    CHECK(!pc_game_save_from_card(back + BLOCK, sizeof bytes, &decoded));
    pc_store_from_card(&storage, &decoded.container);
    CHECK(pc_store_count(&storage, itemCategoryMisc) == 256);
    free(back);

    use_native(saves, card_path);
    CHECK(!remove(file));
    use_native(saves, card_path);
    CHECK(count_files() == 0);
    CHECK(pc_save_import_card(0, card_path, message, sizeof message) == 1);
    card_check(0);
    CHECK(count_files() == 1);

    /* Leave an unsupported version intact even when a save is attempted. */
    CHECK(length > 12 && payload[11] == '3');
    payload[11] = '4';
    CHECK(!ss_payload_write(file, payload, length));
    CHECK(pc_native_save_read(0, 1, &decoded) == -1);
    CHECK(pc_native_save_write(0, 1, &save, &storage) == -1);
    after = read_all(file, &after_size);
    CHECK(after && length == after_size && !memcmp(payload, after, length));
    free(after);
    free(payload);
    CHECK(!pc_save_card_probe(1));
    CHECK(pc_save_card_get_status(1) == PC_SAVE_CARD_ABSENT);
}

/* The autosaves: files of their own, rotated by age, which no save of the player's is touched for. */
static int auto_write(const pc_game_save* from, int files, int* file)
{
    pc_game_save* save = pc_game_save_copy(from);
    char dir[512];
    int result;
    *file = 0;
    CHECK(save && !pc_native_save_auto_dir(dir, sizeof dir));
    result = pc_native_save_auto_write(dir, files, save, NULL, file);
    free(save);
    return result;
}

static void test_autosaves(void)
{
    char folder[600], slot1[640], path[900], manual_path[900];
    unsigned char rows[250], files[250], *manual, *back;
    unsigned char png[32] = { [18] = 1, [19] = 64, [23] = 160 }; /* (a header's width 320 and height 160) */
    pc_game_save save = placed(), read;
    size_t manual_size, back_size, still_size;
    int file, i;

    path_of(folder, sizeof folder, "auto");
    use_native(folder, NULL);
    snprintf(slot1, sizeof slot1, "%s/slot1", folder);
    save.fileIdentity.generation = 40;
    CHECK(!pc_native_save_write(0, 1, &save, NULL));
    snprintf(manual_path, sizeof manual_path, "%s/BASLUS-01040VAG1.json", slot1);
    manual = read_all(manual_path, &manual_size);

    /* the missing files first, each newer than every other save, then over the oldest */
    for (i = 0; i < 5; ++i) {
        save.place.facing = 100 + i;
        CHECK(auto_write(&save, 3, &file) == PC_AUTOSAVE_WRITTEN);
        CHECK(file == PC_NATIVE_SAVE_AUTO_BASE + 1 + i % 3);
        CHECK(!pc_native_save_read(0, file, &read) && read.fileIdentity.generation == 41u + i && read.settings.saveFileGeneration == 41u + i);
        CHECK(read.place.facing == 100 + i && !read.picture.present);
    }
    CHECK(pc_native_save_next_file(0) == 2);
    CHECK(pc_native_save_list(rows, files, 250) == 4 && files[0] == 1 && files[1] == 101 && files[3] == 103);

    /* the same moment later: nothing written; another heading: written (the control) */
    save.playTime.t.h = 9;
    save.settings.cumulativeSaveCount = save.fileIdentity.cumulativeSaveCount = 77;
    save.roomCacheSlot = 2;
    CHECK(auto_write(&save, 3, &file) == PC_AUTOSAVE_UNCHANGED && !file);
    save.roomCache[1].zone = 9;
    save.roomCache[1].actors[0].currentHp = 5;
    CHECK(auto_write(&save, 3, &file) == PC_AUTOSAVE_WRITTEN && file == 103);
    save.roomCache[3] = save.roomCache[1];
    save.roomCache[1] = (pc_saved_room) { 0 };
    CHECK(auto_write(&save, 3, &file) == PC_AUTOSAVE_UNCHANGED);

    /* fewer files: the newest ones take turns and the others stay; a damaged or newer version's file is not replaced */
    save.place.facing = 200;
    snprintf(path, sizeof path, "%s/BASLUS-01040AUTO1.json", slot1);
    back = read_all(path, &back_size);
    CHECK(auto_write(&save, 2, &file) == PC_AUTOSAVE_WRITTEN && file == 102);
    unsigned char* still = read_all(path, &still_size);
    CHECK(still_size == back_size && !memcmp(still, back, back_size));
    free(still);
    free(back);
    snprintf(path, sizeof path, "%s/BASLUS-01040AUTO3.json", slot1);
    CHECK(!ss_payload_write(path, "{}", 2));
    save.place.facing = 201;
    CHECK(auto_write(&save, 2, &file) == PC_AUTOSAVE_WRITTEN && file == 101);
    save.place.facing = 202;
    CHECK(auto_write(&save, 2, &file) == PC_AUTOSAVE_WRITTEN && file == 102);
    CHECK(!remove(path));

    /* the room's picture goes beside it, another room's does not */
    CHECK(!pc_native_save_room_picture_write(9, 18, png, sizeof png));
    save.place.facing = 203;
    CHECK(auto_write(&save, 2, &file) == PC_AUTOSAVE_WRITTEN && file == 101);
    CHECK(!pc_native_save_read(0, file, &read) && read.picture.present && read.picture.width == 320 && read.picture.height == 160);
    CHECK(!pc_native_save_picture_read(0, file, &back, &back_size) && back_size == sizeof png && !memcmp(back, png, sizeof png));
    free(back);

    /* a folder that cannot be written: failed, and every file as it was */
    if (geteuid() != 0) {
        snprintf(path, sizeof path, "%s/BASLUS-01040AUTO2.json", slot1);
        back = read_all(path, &back_size);
        CHECK(!chmod(slot1, 0555));
        save.place.facing = 204;
        CHECK(auto_write(&save, 2, &file) == PC_AUTOSAVE_FAILED && !file);
        CHECK(!chmod(slot1, 0755));
        still = read_all(path, &still_size);
        CHECK(still_size == back_size && !memcmp(still, back, back_size));
        free(still);
        free(back);
        CHECK(auto_write(&save, 2, &file) == PC_AUTOSAVE_WRITTEN && file == 102);
    }

    /* a disk that fills up on the way (a file's size limit: a write breaks off): the picture is written and the save is not, and both
     * are as they were */
    {
        struct rlimit old, small;
        unsigned char *json, *shown;
        size_t json_size, shown_size;
        char picture[720];
        void (*handler)(int) = signal(SIGXFSZ, SIG_IGN);
        CHECK(!pc_native_save_read(0, 101, &read) && read.picture.present); /* (the oldest: the next to go) */
        snprintf(path, sizeof path, "%s/BASLUS-01040AUTO1.json", slot1);
        snprintf(picture, sizeof picture, "%s/BASLUS-01040AUTO1.png", slot1);
        json = read_all(path, &json_size);
        shown = read_all(picture, &shown_size);
        CHECK(json_size > 65536 && shown_size < 65536 && !getrlimit(RLIMIT_FSIZE, &old));
        small = old;
        small.rlim_cur = 65536;
        save.place.facing = 206;
        png[31] = 1; /* (the room has another picture by now) */
        CHECK(!pc_native_save_room_picture_write(9, 18, png, sizeof png));
        CHECK(!setrlimit(RLIMIT_FSIZE, &small));
        int full = auto_write(&save, 2, &file);
        CHECK(!setrlimit(RLIMIT_FSIZE, &old));
        signal(SIGXFSZ, handler);
        CHECK(full == PC_AUTOSAVE_FAILED && !file);
        back = read_all(path, &back_size);
        CHECK(back_size == json_size && !memcmp(back, json, json_size));
        free(back);
        back = read_all(picture, &back_size);
        CHECK(back_size == shown_size && !memcmp(back, shown, shown_size));
        free(back);
        free(json);
        free(shown);
    }

    /* the writer's thread: one at a time, its result once; the save it is given is the caller's to fill */
    pc_game_save* job;
    pc_store* storage;
    int result;
    CHECK(!pc_autosave_take(&result, &file) && pc_autosave_open(&job, &storage));
    *job = save;
    job->place.facing = 205;
    pc_store_clear(storage);
    pc_autosave_start(2);
    CHECK(!pc_autosave_open(&job, &storage));
    pc_autosave_wait();
    CHECK(pc_autosave_take(&result, &file) && result == PC_AUTOSAVE_WRITTEN && file == 101);
    CHECK(!pc_autosave_take(&result, &file) && pc_autosave_open(&job, &storage));
    pc_card_test_flags(1, -1); /* (the card RPC's fail_writes) */
    pc_autosave_start(2);
    CHECK(pc_autosave_take(&result, &file) && result == PC_AUTOSAVE_FAILED && !file);
    pc_card_test_flags(0, -1);

    /* through all of it the player's own save */
    back = read_all(manual_path, &back_size);
    CHECK(manual_size == back_size && !memcmp(back, manual, manual_size));
    free(back);
    free(manual);
}

/* A journey's autosaves: `count` of them, one after another, each another moment. */
static void auto_play(pc_game_save* save, int count, int files, int* numbers)
{
    for (int i = 0; i < count; ++i) {
        save->place.facing = (save->place.facing + 1) & 0xFFF;
        CHECK(auto_write(save, files, &numbers[i]) == PC_AUTOSAVE_WRITTEN);
    }
}

static int autos_of(const pc_game_save* journey)
{
    unsigned id, clears, own_id, own_clears;
    pc_game_save read;
    int n = 0;
    pc_game_save_journey(journey, &own_id, &own_clears);
    for (int number = PC_NATIVE_SAVE_AUTO_BASE + 1; number <= PC_NATIVE_SAVE_AUTO_BASE + PC_NATIVE_SAVE_AUTO_FILES; ++number) {
        if (pc_native_save_read(0, number, &read))
            continue;
        pc_game_save_journey(&read, &id, &clears);
        n += id == own_id && clears == own_clears;
    }
    return n;
}

/* Each journey keeps its own count; a full folder takes from the one not played for longest. */
static void test_journeys(void)
{
    char folder[600];
    pc_game_save first = placed(), second = first, cleared = first, late = first;
    int n[32], i;

    second.settings.slotState = second.fileIdentity.slotState = 0x01234567;
    late.settings.slotState = late.fileIdentity.slotState = 0x07654321;
    cleared.scriptFlags[offsetof(vs_main_flags_t, clearCount)] = 1;

    /* two new games */
    path_of(folder, sizeof folder, "journeys");
    use_native(folder, NULL);
    auto_play(&first, 3, 3, n);
    CHECK(n[0] == 101 && n[1] == 102 && n[2] == 103);
    auto_play(&second, 4, 3, n);
    CHECK(n[0] == 104 && n[1] == 105 && n[2] == 106 && n[3] == 104);
    CHECK(autos_of(&first) == 3 && autos_of(&second) == 3);
    auto_play(&first, 1, 3, n); /* the first again: over its own oldest */
    CHECK(n[0] == 101 && autos_of(&second) == 3);

    /* a game begun from the first's clear save: the same id */
    auto_play(&cleared, 4, 3, n);
    CHECK(n[0] == 107 && n[1] == 108 && n[2] == 109 && n[3] == 107);
    CHECK(autos_of(&first) == 3 && autos_of(&cleared) == 3);

    /* all twenty there: first 3, second 14, cleared 3. The first's autosaves are older than the cleared one's and the second's, but the
     * player has saved in it since: the second was played last before that, the cleared one longest ago */
    auto_play(&second, 11, 14, n);
    CHECK(n[10] == 120 && autos_of(&second) == 14);
    first.fileIdentity.generation = first.settings.saveFileGeneration = 1000;
    CHECK(!pc_native_save_write(0, 1, &first, NULL));
    auto_play(&late, 3, 20, n);
    CHECK(n[0] == 108 && n[1] == 109 && n[2] == 107); /* (the cleared one's, from its oldest) */
    CHECK(autos_of(&cleared) == 0 && autos_of(&first) == 3 && autos_of(&second) == 14);
    auto_play(&late, 17, 20, n);
    for (i = 0; i < 14; ++i)
        CHECK(n[i] >= 104 && n[i] != 107 && n[i] != 108 && n[i] != 109);
    CHECK(n[14] == 102 && n[15] == 103 && n[16] == 101 && autos_of(&late) == 20);
    auto_play(&late, 1, 20, n); /* only its own are left: its oldest */
    CHECK(n[0] == 108);
    auto_play(&second, 1, 3, n); /* and a journey with none takes one from it */
    CHECK(n[0] == 109 && autos_of(&late) == 19);
    auto_play(&late, 1, 20, n); /* which takes it back, though its own are the ones played longest ago */
    CHECK(n[0] == 109 && autos_of(&late) == 20);
}

/* The autosave a game was continued from: the save menu and the container look for its file, so it stays. */
static void test_goes_on_from(void)
{
    char folder[600];
    pc_game_save save = placed(), loaded, read;
    int file, i;

    path_of(folder, sizeof folder, "goes_on");
    use_native(folder, NULL);
    for (i = 0; i < 3; ++i) {
        save.place.facing = 100 + i;
        CHECK(auto_write(&save, 3, &file) == PC_AUTOSAVE_WRITTEN && file == 101 + i);
    }
    CHECK(!pc_native_save_read(0, 102, &loaded));
    for (i = 0; i < 5; ++i) { /* the other two take turns */
        loaded.place.facing = 200 + i;
        CHECK(auto_write(&loaded, 3, &file) == PC_AUTOSAVE_WRITTEN && file == (i % 2 ? 103 : 101));
        CHECK(!pc_native_save_read(0, 102, &read) && read.place.facing == 101);
    }
    save = loaded; /* saved by the player since: it goes on from that save, and 102 is the oldest again */
    save.settings.saveFileGeneration = save.fileIdentity.generation = 90;
    save.place.facing = 300;
    CHECK(auto_write(&save, 3, &file) == PC_AUTOSAVE_WRITTEN && file == 102);

    /* one file: the one it goes on from and the new one both stay; only the new one is replaced from then on */
    path_of(folder, sizeof folder, "goes_on_one");
    use_native(folder, NULL);
    save = placed();
    CHECK(auto_write(&save, 1, &file) == PC_AUTOSAVE_WRITTEN && file == 101);
    save.place.facing = 99;
    CHECK(auto_write(&save, 1, &file) == PC_AUTOSAVE_WRITTEN && file == 101);
    CHECK(!pc_native_save_read(0, 101, &loaded));
    for (i = 0; i < 3; ++i) {
        loaded.place.facing = 200 + i;
        CHECK(auto_write(&loaded, 1, &file) == PC_AUTOSAVE_WRITTEN && file == 102);
        CHECK(!pc_native_save_read(0, 101, &read) && read.place.facing == 99);
        CHECK(!pc_native_save_read(0, 102, &read) && read.place.facing == 200 + i);
    }
}

static int remove_entry(const char* path, const struct stat* st, int type, struct FTW* entry)
{
    (void)st;
    (void)type;
    (void)entry;
    return remove(path);
}

int main(void)
{
    const char* temporary = getenv("TMPDIR");
    char tmpl[512];
    if (snprintf(tmpl, sizeof tmpl, "%s/save-store-test-XXXXXX", temporary ? temporary : "/tmp")
        >= (int)sizeof tmpl || !mkdtemp(tmpl)) {
        perror("mkdtemp");
        return 1;
    }
    snprintf(root, sizeof root, "%s", tmpl);
    test_payload();
    test_place();
    test_room_state();
    test_cards();
    test_autosaves();
    test_journeys();
    test_goes_on_from();
    if (nftw(root, remove_entry, 8, FTW_DEPTH | FTW_PHYS))
        return 1;
    puts("save_store_test: ok");
    return 0;
}
