/* The native save store (pc/src/save_store.c) and memory_card.c serving the game's card calls from it:
 * the file format, the folder, the one-time import of a card image (never touching it), a game-style save, the export
 * back to a card image, and card -> native -> card keeping every save's bytes (and, for a card made by this port, the
 * whole image). Temp folders only: nothing here names a real save.
 *
 *   gcc ... save_store_test.c ../src/save_store.c ../src/memory_card.c */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "platform.h"
#include "psx_types.h"
#include "save_store.h"

struct DIRENTRY {
    char name[20];
    int32_t attr;
    int32_t size;
    struct DIRENTRY* next;
    int32_t head;
    char system[4];
};
psx_long _card_info(psx_long);
psx_long pc_psx_open(const char*, psx_ulong);
psx_long pc_psx_read(psx_long, void*, psx_long);
psx_long pc_psx_write(psx_long, void*, psx_long);
psx_long pc_psx_close(psx_long);
psx_long pc_psx_rename(const char*, const char*);
psx_long erase(const char*);
struct DIRENTRY* firstfile(const char*, struct DIRENTRY*);
struct DIRENTRY* nextfile(struct DIRENTRY*);
void pc_memory_card_set_path(int slot, const char* path);
void pc_memory_card_reload(int slot);
int pc_memory_card_sidecar_path(int port, int file, char* out, int size);
int pc_save_export_card(int slot, const char* path, char* msg, unsigned size);
int pc_save_import_card(int slot, const char* path, char* msg, unsigned size);
extern int pc_save_native;

static psx_ulong last_event;
static psx_long last_spec;
void pc_deliver_event(psx_ulong event, psx_long spec)
{
    last_event = event;
    last_spec = spec;
}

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
static int exists(const char* path)
{
    struct stat st;
    return !stat(path, &st);
}

/* A save as the game writes it: three blocks, the summary at 0x180 enciphered with its key in front. */
static void make_save(unsigned char* data, unsigned seed, int hours)
{
    unsigned s = seed * 2654435761u + 1;
    unsigned char plain[0x7C] = { 0 };
    unsigned key = 0x1234ABCDu ^ seed;
    for (unsigned i = 0; i < SAVE_BYTES; i++) {
        s = s * 1664525u + 1013904223u;
        data[i] = (unsigned char)(s >> 24);
    }
    plain[0] = 3; /* slot state */
    plain[4] = (unsigned char)seed; /* generation */
    plain[8] = 0x07;
    plain[9] = 0x01;
    plain[11] = 0x20; /* 0x20000107 */
    plain[12] = 5; /* f */
    plain[13] = 6; /* s */
    plain[14] = 7; /* m */
    plain[15] = (unsigned char)hours;
    plain[16] = 12; /* saves in all */
    plain[18] = 3; /* this journey */
    plain[20] = 0x40; /* HP 320 */
    plain[21] = 1;
    plain[22] = 0x90; /* HP max 400 */
    plain[23] = 1;
    plain[24] = 9; /* location */
    plain[25] = 1; /* clear count */
    plain[26] = 66; /* map completion */
    plain[28] = 55;
    plain[30] = 99;
    memcpy(data + 0x180, &key, 4);
    for (int i = 0; i < 0x7C; i++) {
        key *= 0x19660Du;
        data[0x184 + i] = (unsigned char)(plain[i] + (key >> 24));
    }
}

static void test_format(void)
{
    unsigned char data[SAVE_BYTES], *file;
    size_t total;
    ss_info a, b;
    const unsigned char* payload;

    make_save(data, 7, 12);
    memset(&a, 0, sizeof a);
    strcpy(a.name, "BASLUS-01040VAG1");
    a.saved_at = 1700000000;
    total = (size_t)SS_HEADER + SAVE_BYTES;
    file = malloc(total);
    CHECK(ss_encode(&a, data, SAVE_BYTES, file, total - 1) == 0);
    CHECK(ss_encode(&a, data, SAVE_BYTES, file, total) == total);
    CHECK(a.flags & SS_FLAG_SUMMARY);
    CHECK(!ss_decode(file, total, &b, &payload));
    CHECK(!memcmp(payload, data, SAVE_BYTES));
    CHECK(!strcmp(b.name, a.name) && b.saved_at == 1700000000 && b.size == SAVE_BYTES && b.digest == a.digest);
    CHECK(b.flags & SS_FLAG_SUMMARY);
    CHECK(b.play[0] == 5 && b.play[1] == 6 && b.play[2] == 7 && b.play[3] == 12);
    CHECK(b.saves_total == 12 && b.saves_journey == 3 && b.hp == 320 && b.hp_max == 400 && b.mp == 55 && b.mp_max == 99);
    CHECK(b.location == 9 && b.clear_count == 1 && b.map_completion == 66 && b.generation == 7);
    /* data that is no game save: a valid file, no summary */
    memset(data + 0x180, 0, 0x80);
    CHECK(ss_encode(&a, data, SAVE_BYTES, file, total) == total && !(a.flags & SS_FLAG_SUMMARY));
    /* refusals */
    make_save(data, 7, 12);
    ss_encode(&a, data, SAVE_BYTES, file, total);
    CHECK(ss_decode(file, SS_HEADER - 1, &b, &payload) == -1);
    CHECK(ss_decode(file, total - 1, &b, &payload) == -1);
    file[0] = 'X';
    CHECK(ss_decode(file, total, &b, &payload) == -1);
    file[0] = 'R';
    file[4] = 2;
    CHECK(ss_decode(file, total, &b, &payload) == -2);
    file[4] = 1;
    file[SS_HEADER + 100] ^= 1;
    CHECK(ss_decode(file, total, &b, &payload) == -3);
    CHECK(!ss_name_ok("") && !ss_name_ok("a/b") && !ss_name_ok("..") && ss_name_ok("BASLUS-01040VAGA"));
    free(file);
}

static void test_folder(void)
{
    char dir[600], names[8][SS_NAME];
    unsigned char data[SAVE_BYTES], *back;
    ss_info info, read;

    path_of(dir, sizeof dir, "folder/deep/slot1");
    CHECK(ss_list(dir, names, 8) == 0);
    make_save(data, 1, 1);
    memset(&info, 0, sizeof info);
    strcpy(info.name, "B");
    CHECK(!ss_write(dir, &info, data, SAVE_BYTES));
    strcpy(info.name, "A");
    CHECK(!ss_write(dir, &info, data, SAVE_BYTES));
    CHECK(ss_list(dir, names, 8) == 2 && !strcmp(names[0], "A") && !strcmp(names[1], "B"));
    CHECK(!ss_read(dir, "A", &read, &back) && read.size == SAVE_BYTES && !memcmp(back, data, SAVE_BYTES));
    free(back);
    CHECK(ss_read(dir, "Z", &read, &back) == -4);
    CHECK(!ss_remove(dir, "A") && ss_list(dir, names, 8) == 1);
    strcpy(info.name, "../x");
    CHECK(ss_write(dir, &info, data, SAVE_BYTES) == -1);
}

/* ---- memory_card.c ---- */
static void card_check(int slot) { CHECK(_card_info(slot << 4) == 1); }

/* a card file made through the card calls (legacy mode, a card file), as the game does: name, then its bytes */
static void write_card_file(const char* name, const unsigned char* data, unsigned size)
{
    char full[64];
    snprintf(full, sizeof full, "bu00:%s", name);
    psx_long fd = pc_psx_open(full, 0x0200 | 0x0002 | (size / BLOCK) << 16);
    CHECK(fd >= 0);
    CHECK(pc_psx_write(fd, (void*)data, (psx_long)size) == (psx_long)size);
    CHECK(pc_psx_close(fd) == fd);
}
static unsigned char* read_card_file(const char* name, unsigned* size)
{
    char full[64];
    struct DIRENTRY entry;
    unsigned char* data;
    snprintf(full, sizeof full, "bu00:%s", name);
    if (!firstfile(full, &entry))
        return NULL;
    *size = (unsigned)entry.size;
    data = malloc(*size);
    psx_long fd = pc_psx_open(full, 1);
    CHECK(fd >= 0);
    CHECK(pc_psx_read(fd, data, (psx_long)*size) == (psx_long)*size);
    pc_psx_close(fd);
    return data;
}
static int count_files(void)
{
    struct DIRENTRY entry;
    int n = 0;
    for (struct DIRENTRY* e = firstfile("bu00:*", &entry); e; e = nextfile(&entry))
        n++;
    return n;
}
/* the card in `path` as a card file slot 1 reads (legacy mode, a new path) */
static void use_card_file(const char* path)
{
    pc_save_native = 0;
    pc_memory_card_set_path(0, path);
    pc_memory_card_reload(0);
    card_check(0);
}
static void use_native(const char* folder, const char* import)
{
    char tail[700];
    pc_save_native = 1;
    pc_setenv("ROOD_SAVE_DIR", folder);
    if (import)
        pc_setenv("ROOD_SAVE_IMPORT1", import);
    else
        pc_unsetenv("ROOD_SAVE_IMPORT1");
    (void)tail;
    pc_memory_card_reload(0);
    card_check(0);
}

static void test_cards(void)
{
    char card_a[600], card_b[600], saves[600], slot1[640], out[600], file[700], message[300];
    unsigned char d1[SAVE_BYTES], d2[SAVE_BYTES], d3[SAVE_BYTES], foreign[BLOCK], *img_b, *img_out, *back;
    unsigned char* before;
    size_t before_size, size_b, size_out, after_size;
    unsigned size;
    struct stat st_before, st_after;

    path_of(card_a, sizeof card_a, "a.mcd");
    path_of(card_b, sizeof card_b, "b.mcd");
    path_of(saves, sizeof saves, "saves");
    path_of(out, sizeof out, "out.mcd");
    snprintf(slot1, sizeof slot1, "%s/slot1", saves);
    make_save(d1, 1, 3);
    make_save(d2, 2, 8);
    make_save(d3, 3, 20);
    memset(foreign, 0x5A, sizeof foreign);
    pc_unsetenv("ROOD_CARD1");
    pc_unsetenv("ROOD_CARD2");

    /* card A: file 1, another game's save, file 2 (the order a real card has), and file 1's container sidecar */
    use_card_file(card_a);
    write_card_file("BASLUS-01040VAG1", d1, SAVE_BYTES);
    write_card_file("BASCUS-94163GAME", foreign, BLOCK);
    write_card_file("BASLUS-01040VAG2", d2, SAVE_BYTES);
    snprintf(file, sizeof file, "%s.container1", card_a);
    FILE* f = fopen(file, "wb");
    fputs("sidecar", f);
    fclose(f);
    /* card B: only the game's saves, made in order: the whole image must survive card -> native -> card */
    use_card_file(card_b);
    write_card_file("BASLUS-01040VAG1", d1, SAVE_BYTES);
    write_card_file("BASLUS-01040VAG2", d2, SAVE_BYTES);

    /* native, importing card A: its saves only; the card file is not touched */
    before = read_all(card_a, &before_size);
    stat(card_a, &st_before);
    use_native(saves, card_a);
    CHECK(count_files() == 2);
    back = read_card_file("BASLUS-01040VAG1", &size);
    CHECK(back && size == SAVE_BYTES && !memcmp(back, d1, SAVE_BYTES));
    free(back);
    back = read_card_file("BASLUS-01040VAG2", &size);
    CHECK(back && !memcmp(back, d2, SAVE_BYTES));
    free(back);
    CHECK(!read_card_file("BASCUS-94163GAME", &size));
    snprintf(file, sizeof file, "%s/BASLUS-01040VAG1.rsav", slot1);
    CHECK(exists(file));
    snprintf(file, sizeof file, "%s/BASLUS-01040VAG1.container", slot1);
    CHECK(exists(file));
    CHECK(pc_memory_card_sidecar_path(0, 1, file, sizeof file) && strstr(file, "slot1/BASLUS-01040VAG1.container"));
    {
        ss_info info;
        unsigned char* data;
        CHECK(!ss_read(slot1, "BASLUS-01040VAG2", &info, &data));
        CHECK((info.flags & SS_FLAG_SUMMARY) && info.play[3] == 8 && info.location == 9);
        free(data);
    }
    unsigned char* now = read_all(card_a, &after_size);
    stat(card_a, &st_after);
    CHECK(now && after_size == before_size && !memcmp(now, before, before_size) && st_after.st_mtime == st_before.st_mtime);
    free(now);
    free(before);

    /* imported once: a save deleted natively stays deleted when the card is read again */
    CHECK(erase("bu00:BASLUS-01040VAG2") == 1);
    snprintf(file, sizeof file, "%s/BASLUS-01040VAG2.rsav", slot1);
    CHECK(!exists(file));
    use_native(saves, card_a);
    CHECK(count_files() == 1);
    CHECK(pc_save_import_card(0, card_a, message, sizeof message) == 1); /* by hand, it adds what is missing */
    card_check(0);
    CHECK(count_files() == 2);

    /* a game-style save over file 1: a temp file, the old one erased, the temp renamed */
    {
        unsigned char* d = d3;
        write_card_file("BASLUS-01040VAGA", d, SAVE_BYTES);
        snprintf(file, sizeof file, "%s/BASLUS-01040VAGA.rsav", slot1);
        CHECK(exists(file));
        CHECK(erase("bu00:BASLUS-01040VAG1") == 1);
        CHECK(pc_psx_rename("bu00:BASLUS-01040VAGA", "bu00:BASLUS-01040VAG1") == 1);
        CHECK(!exists(file));
        use_native(saves, NULL); /* taken on again from the folder */
        back = read_card_file("BASLUS-01040VAG1", &size);
        CHECK(back && !memcmp(back, d3, SAVE_BYTES));
        free(back);
        CHECK(count_files() == 2);
    }

    /* a damaged file is left alone, not loaded, not removed */
    snprintf(file, sizeof file, "%s/BASLUS-01040VAG2.rsav", slot1);
    {
        size_t n;
        unsigned char* bytes = read_all(file, &n);
        bytes[SS_HEADER + 5] ^= 0xFF;
        FILE* g = fopen(file, "wb");
        fwrite(bytes, 1, n, g);
        fclose(g);
        free(bytes);
    }
    use_native(saves, NULL);
    CHECK(count_files() == 1 && exists(file));
    CHECK(erase("bu00:BASLUS-01040VAG1") == 1); /* a sync does not touch what it did not load */
    CHECK(exists(file));

    /* slot 2 is inserted only once its folder exists */
    card_check(1);
    CHECK(last_spec == 0x0100); /* EvTimeout: no card */

    /* card B -> native -> card: the whole image */
    {
        char saves_b[600];
        path_of(saves_b, sizeof saves_b, "saves-b");
        use_native(saves_b, card_b);
        CHECK(count_files() == 2);
        CHECK(pc_save_export_card(0, out, message, sizeof message) == 0);
        CHECK(pc_save_export_card(0, out, message, sizeof message) == -1); /* never over a file */
        img_b = read_all(card_b, &size_b);
        img_out = read_all(out, &size_out);
        CHECK(img_b && img_out && size_b == 0x20000 && size_out == size_b && !memcmp(img_b, img_out, size_b));
        free(img_b);
        free(img_out);
        use_card_file(out);
        back = read_card_file("BASLUS-01040VAG2", &size);
        CHECK(back && !memcmp(back, d2, SAVE_BYTES));
        free(back);
    }
    /* card A -> native -> card: every save's bytes (the other game's save stays on the original) */
    {
        char saves_a[600];
        path_of(saves_a, sizeof saves_a, "saves-a");
        unlink(out);
        use_native(saves_a, card_a);
        CHECK(pc_save_export_card(0, out, message, sizeof message) == 0);
        use_card_file(out);
        CHECK(count_files() == 2);
        back = read_card_file("BASLUS-01040VAG1", &size);
        CHECK(back && !memcmp(back, d1, SAVE_BYTES));
        free(back);
        back = read_card_file("BASLUS-01040VAG2", &size);
        CHECK(back && !memcmp(back, d2, SAVE_BYTES));
        free(back);
    }
    /* a slot whose ROOD_CARDn names a file stays a card file whatever the setting says */
    pc_save_native = 1;
    pc_setenv("ROOD_CARD1", card_b);
    pc_memory_card_reload(0);
    card_check(0);
    CHECK(count_files() == 2);
    CHECK(pc_memory_card_sidecar_path(0, 1, file, sizeof file) && strstr(file, "b.mcd.container1"));
    pc_unsetenv("ROOD_CARD1");
}

int main(void)
{
    char tmpl[] = "/tmp/save-store-test-XXXXXX";
    if (!mkdtemp(tmpl)) {
        perror("mkdtemp");
        return 1;
    }
    snprintf(root, sizeof root, "%s", tmpl);
    test_format();
    test_folder();
    test_cards();
    char command[600];
    snprintf(command, sizeof command, "rm -rf '%s'", root);
    if (system(command))
        return 1;
    puts("save_store_test: ok");
    return 0;
}
