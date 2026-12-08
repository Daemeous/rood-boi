/* File-backed memory card: native file operations, directory listing and the
 * raw .mcd image they persist; the other card file formats (DexDrive .gme,
 * VGS .mem, read-only PSP/Vita .vmp) and files that are no card at all. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../src/memory_card.h"

void pc_memory_card_set_path(int slot, const char* path);
const char* pc_memory_card_path_setting(int slot);
void pc_memory_card_describe(int slot, char* out, unsigned size);


#define CHECK(x)                                                                            \
    do {                                                                                    \
        if (!(x)) {                                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);                    \
            return 1;                                                                       \
        }                                                                                   \
    } while (0)

/* A formatted, empty card, as memory_card.c's format() writes it. */
static void blank_card(unsigned char* image)
{
    memset(image, 0, 0x20000);
    image[0] = 'M';
    image[1] = 'C';
    for (int frame = 1; frame < 36; frame++) {
        unsigned char* f = image + frame * 0x80;
        if (frame < 16)
            f[0] = 0xA0;
        else
            f[0] = f[1] = f[2] = f[3] = 0xFF;
        f[8] = f[9] = 0xFF;
    }
    for (int frame = 0; frame < 36; frame++) {
        unsigned char sum = 0;
        for (int i = 0; i < 127; i++)
            sum ^= image[frame * 0x80 + i];
        image[frame * 0x80 + 127] = sum;
    }
    memcpy(image + 63 * 0x80, image, 0x80);
}

static long write_file(const char* path, const void* data, long size)
{
    FILE* f = fopen(path, "wb");
    long done = f ? (long)fwrite(data, 1, size, f) : -1;
    if (f)
        fclose(f);
    return done;
}
static long read_file(const char* path, void* data, long size)
{
    FILE* f = fopen(path, "rb");
    long done = f ? (long)fread(data, 1, size, f) : -1;
    if (f)
        fclose(f);
    return done;
}

/* One card file in its own process (cards load once per process): `header`
 * bytes starting with `magic` in front of a blank card, or with magic NULL a
 * file of `header` bytes that is no card. A writable one gets a 3-block save
 * and must come back in the same format; any other must stay untouched. */
static int format_case(const char* name, const char* magic, int magic_size, long header, int writable)
{
    char path[] = "/tmp/rood-card-format-XXXXXX";
    int temp = mkstemp(path);
    close(temp);
    static unsigned char file[0xF40 + 0x20000], after[sizeof file + 16];
    long size = magic ? header + 0x20000 : header;
    memset(file, 0, sizeof file);
    if (magic) {
        for (long i = 0; i < header; i++)
            file[i] = (unsigned char)(i * 13 + 7); /* comments and other header bytes */
        memcpy(file, magic, magic_size);
        blank_card(file + header);
    }
    CHECK(write_file(path, file, size) == size);

    pid_t child = fork();
    if (child == 0) {
        setenv("ROOD_CARD1", path, 1);
        static unsigned char data[3 * 8192];
        for (unsigned i = 0; i < sizeof data; i++)
            data[i] = i * 5 + 1;
        int fd = pc_save_file_open("bu00:BASLUS-01040VAG1", 1, 3);
        if (!writable) {
            /* Inserted, empty, and every write refused. */
            pc_save_card_file entry;
            _exit(fd == -1 && pc_save_card_probe(0)
                        && pc_save_card_list(0, &entry, 1) == 0 && pc_save_card_format(0) == 0
                    ? 0
                    : 1);
        }
        if (fd < 0)
            _exit(2);
        pc_save_file_close(fd);
        fd = pc_save_file_open("bu00:BASLUS-01040VAG1", 1, 0);
        _exit(pc_save_file_transfer(fd, data, sizeof data, 1) == sizeof data ? 0 : 3);
    }
    int status;
    CHECK(child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);

    long got = read_file(path, after, sizeof after);
    if (!writable) {
        CHECK(got == size && !memcmp(after, file, size));
    } else {
        unsigned char* image = after + header;
        CHECK(got == size);
        CHECK(image[0] == 'M' && image[0x80] == 0x51 && image[0x100] == 0x52 && image[0x180] == 0x53);
        CHECK(!strcmp((char*)image + 0x8A, "BASLUS-01040VAG1") && image[0x2000] == 1 && image[0x2001] == 6);
        if (header == 0xF40) {
            /* DexDrive: the header mirrors each directory frame's state and next-block bytes, the rest is kept */
            for (int block = 0; block < 15; block++)
                CHECK(after[22 + block] == image[(block + 1) * 0x80]
                    && after[38 + block] == image[(block + 1) * 0x80 + 8]);
            CHECK(!memcmp(after, file, 22) && !memcmp(after + 37, file + 37, 1)
                && !memcmp(after + 53, file + 53, header - 53));
        } else
            CHECK(!memcmp(after, file, header));
    }
    unlink(path);
    printf("PASS: %s\n", name);
    return 0;
}

/* The settings' card path (card1): quotes dropped, the card swapped only once
 * no file is open on it, "default" back to pc/save, and ROOD_CARD1 winning. */
static int path_setting_case(void)
{
    char a[] = "/tmp/rood-card-a-XXXXXX", b[] = "/tmp/rood-card-b-XXXXXX";
    close(mkstemp(a));
    close(mkstemp(b));
    unlink(a);
    unlink(b);
    pid_t child = fork();
    if (child == 0) {
        unsetenv("ROOD_CARD1");
        char quoted[64], info[700];
        pc_save_card_file entry;
        snprintf(quoted, sizeof quoted, "  \"%s\"\r\n", a);
        pc_memory_card_set_path(0, quoted);
        if (strcmp(pc_memory_card_path_setting(0), a))
            _exit(1);
        int fd = pc_save_file_open("bu00:BASLUS-01040VAG1", 1, 1);
        if (fd < 0 || pc_save_file_close(fd) != fd)
            _exit(2);
        fd = pc_save_file_open("bu00:BASLUS-01040VAG1", 0, 0); /* open: the swap waits */
        pc_memory_card_set_path(0, b);
        if (!pc_save_card_list(0, &entry, 1) || strcmp(entry.name, "BASLUS-01040VAG1"))
            _exit(3);
        pc_save_file_close(fd);
        pc_memory_card_describe(0, info, sizeof info); /* closed: still card a until the game's card check */
        if (!pc_save_card_list(0, &entry, 1) || !strstr(info, a) || !strstr(info, "next card check"))
            _exit(6);
        pc_save_card_probe(0);
        pc_memory_card_describe(0, info, sizeof info); /* checked: now card b, not on disk yet */
        if (pc_save_card_list(0, &entry, 1) || !strstr(info, b) || !strstr(info, "new card"))
            _exit(4);
        setenv("ROOD_CARD1", a, 1);
        pc_memory_card_set_path(0, "default");
        pc_save_card_probe(0);
        pc_memory_card_describe(0, info, sizeof info);
        if (pc_memory_card_path_setting(0)[0] || !strstr(info, a) || !strstr(info, "ROOD_CARD1")
            || !pc_save_card_list(0, &entry, 1))
            _exit(5);
        _exit(0);
    }
    int status;
    CHECK(child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    unlink(a);
    unlink(b);
    puts("PASS: card path setting (quotes, swap at the card check once no file is open, default, ROOD_CARD1 wins)");
    return 0;
}

/* Slot 2 set to slot 1's file: two images of one file would each undo the
 * other's saves, so slot 2 stays empty and the file keeps slot 1's save. */
static int same_file_case(void)
{
    char a[] = "/tmp/rood-card-same-XXXXXX";
    close(mkstemp(a));
    unlink(a);
    pid_t child = fork();
    if (child == 0) {
        setenv("ROOD_CARD1", a, 1);
        unsetenv("ROOD_CARD2");
        int fd = pc_save_file_open("bu00:BASLUS-01040VAG1", 1, 1);
        if (fd < 0 || pc_save_file_close(fd) != fd)
            _exit(1);
        pc_memory_card_set_path(1, a);
        if (pc_save_card_probe(1) || pc_save_file_open("bu10:BASLUS-01040VAG2", 1, 1) != -1)
            _exit(2);
        pc_save_card_file entry;
        _exit(pc_save_card_list(0, &entry, 1) && !strcmp(entry.name, "BASLUS-01040VAG1") ? 0 : 3);
    }
    int status;
    CHECK(child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    unlink(a);
    puts("PASS: one file in both slots: slot 2 left empty");
    return 0;
}

/* A card that exists but can't be opened (no read permission): a blank card
 * that refuses saves, so the file is never replaced by one. */
static int unreadable_case(void)
{
    if (geteuid() == 0)
        return 0; /* root reads it anyway */
    char path[] = "/tmp/rood-card-unreadable-XXXXXX";
    int temp = mkstemp(path);
    close(temp);
    static unsigned char file[0x20000], after[sizeof file];
    blank_card(file);
    CHECK(write_file(path, file, sizeof file) == sizeof file);
    CHECK(chmod(path, 0200) == 0);
    pid_t child = fork();
    if (child == 0) {
        setenv("ROOD_CARD1", path, 1);
        _exit(pc_save_file_open("bu00:BASLUS-01040VAG1", 1, 3) == -1 && pc_save_card_format(0) == 0 ? 0 : 1);
    }
    int status;
    CHECK(child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    CHECK(chmod(path, 0600) == 0);
    CHECK(read_file(path, after, sizeof after) == sizeof after && !memcmp(after, file, sizeof file));
    unlink(path);
    printf("PASS: unreadable card file: saves refused, file untouched\n");
    return 0;
}

extern int pc_save_native;
int main(void)
{
    pc_save_native = 0; /* these are the card files' cases; the native store is pc/tests/save_store_test.c */
    if (path_setting_case() || same_file_case() || unreadable_case())
        return 1;
    if (format_case("DexDrive .gme card: saved in place, header kept and its directory copy updated",
            "123-456-STD", 11, 0xF40, 1)
        || format_case("VGS .mem card: saved in place, header kept", "VgsM", 4, 0x40, 1)
        || format_case("PSP/Vita .vmp card: read only, file untouched", "\0PMV", 4, 0x80, 0)
        || format_case("short file that is no card: never written", NULL, 0, 1000, 0)
        || format_case("128 KiB file without a card header: never written", NULL, 0, 0x20000, 0))
        return 1;

    char path[] = "/tmp/rood-card-probe-XXXXXX";
    int temp = mkstemp(path);
    close(temp);
    unlink(path);
    setenv("ROOD_CARD1", path, 1);
    setenv("ROOD_CARD2", "/nonexistent/rood-card2.mcd", 1);

    CHECK(pc_save_card_probe(0));
    CHECK(!pc_save_card_probe(1));
    CHECK(pc_save_card_get_status(0) == PC_SAVE_CARD_READY);
    CHECK(pc_save_file_open("bu00:BASLUS-01040VAG1", 0, 0) == -1);
    CHECK(pc_save_file_open("bu10:BASLUS-01040VAG1", 1, 3) == -1);

    int fd = pc_save_file_open("bu00:BASLUS-01040VAG1", 1, 3);
    CHECK(fd >= 0 && pc_save_file_close(fd) == fd);
    CHECK(pc_save_file_open("bu00:BASLUS-01040VAG1", 1, 1) == -1);

    static unsigned char data[3 * 8192], back[3 * 8192];
    for (unsigned i = 0; i < sizeof data; i++)
        data[i] = i * 7 + (i >> 13);
    fd = pc_save_file_open("bu00:BASLUS-01040VAG1", 1, 0);
    CHECK(pc_save_file_transfer(fd, data, sizeof data, 1) == sizeof data);
    CHECK(pc_save_file_transfer(fd, data, 128, 1) == 0);
    pc_save_file_close(fd);
    fd = pc_save_file_open("bu00:BASLUS-01040VAG1", 0, 0);
    CHECK(pc_save_file_transfer(fd, data, sizeof data, 1) == -1);
    CHECK(pc_save_file_transfer(fd, back, sizeof back, 0) == sizeof back);
    CHECK(!memcmp(data, back, sizeof data));
    pc_save_file_close(fd);

    CHECK(pc_save_file_rename("bu00:BASLUS-01040VAG1", "bu00:BASLUS-01040VAGA") == 1);
    CHECK(pc_save_file_rename("bu00:BASLUS-01040VAG1", "bu00:BASLUS-01040VAG2") == 0);
    fd = pc_save_file_open("bu00:BASLUS-01040VAG2", 1, 1);
    pc_save_file_close(fd);

    pc_save_card_file entries[3];
    CHECK(pc_save_card_list(0, entries, 3) == 2);
    CHECK(!strcmp(entries[0].name, "BASLUS-01040VAGA") && entries[0].size == 3 * 8192);
    CHECK(!strcmp(entries[1].name, "BASLUS-01040VAG2"));
    CHECK(pc_save_card_list(0, entries, 1) == 1);

    FILE* f = fopen(path, "rb");
    static unsigned char image[0x20000];
    CHECK(f && fread(image, 1, sizeof image, f) == sizeof image);
    fclose(f);
    CHECK(image[0] == 'M' && image[1] == 'C');
    unsigned char sum = 0;
    for (int i = 0; i < 127; i++)
        sum ^= image[0x80 + i];
    CHECK(sum == image[0xFF]);
    CHECK(image[0x80] == 0x51 && image[0x100] == 0x52 && image[0x180] == 0x53);
    CHECK(!strcmp((char*)image + 0x8A, "BASLUS-01040VAGA"));
    CHECK(!memcmp(image + 0x2000, data, sizeof data));

    CHECK(pc_save_file_remove("bu00:BASLUS-01040VAGA") == 1 && pc_save_file_remove("bu00:BASLUS-01040VAGA") == 0);
    CHECK(pc_save_card_list(0, entries, 3) == 1 && !strcmp(entries[0].name, "BASLUS-01040VAG2"));
    CHECK(pc_save_card_format(0) == 1 && pc_save_card_list(0, entries, 3) == 0);
    CHECK(pc_save_card_format(1) == 0);
    unlink(path);
    puts("PASS: memory card files, listing, rename/erase/format and .mcd layout");
    return 0;
}
