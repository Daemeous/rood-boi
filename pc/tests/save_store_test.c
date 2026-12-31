/* Native save codec, atomic payload storage and legacy input migration. */
#define _DEFAULT_SOURCE
#define _XOPEN_SOURCE 700
#include <assert.h>
#include <ftw.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "platform.h"
#include "memory_card.h"
#include "game_save.h"
#include "room_warp.h"
#include "ui/container_store.h"
#include "save_store.h"

void pc_memory_card_set_path(int slot, const char* path);
void pc_memory_card_reload(int slot);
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
    if (nftw(root, remove_entry, 8, FTW_DEPTH | FTW_PHYS))
        return 1;
    puts("save_store_test: ok");
    return 0;
}
