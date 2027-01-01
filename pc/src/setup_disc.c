/* The player's disc image, checked and unpacked by the game itself (setup_disc.h): what pc/tools/check_disc.py and extract_disc.py do for
 * a developer. Every file goes through SDL, whose paths are UTF-8 on Windows too. */
#include "setup_disc.h"
#include "asset_catalog.h"
#include "data_root.h"
#include "import_data.h"
#include "lua/sha256.h"
#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <shellapi.h>
#else
#include <sys/statvfs.h>
#endif

enum { RAW = 2352, HEADER = 16, STREAM_SECTOR = RAW - HEADER, DATA = 2048, BLOCK = 256 /* sectors read at a time */ };
#define SERIAL "SLUS-01040"

static enum pc_setup_result finish(struct pc_setup_report* out, enum pc_setup_result result) { return out->result = result; }

/* ---- The image ---- */

typedef struct {
    SDL_IOStream* io;
    long long sectors;
} image_file;

static bool read_raw(const image_file* image, long long lba, int count, unsigned char* raw)
{
    size_t bytes = (size_t)count * RAW;
    return lba >= 0 && lba + count <= image->sectors && SDL_SeekIO(image->io, lba * RAW, SDL_IO_SEEK_SET) >= 0
        && SDL_ReadIO(image->io, raw, bytes) == bytes;
}

/* A data sector's 2048 bytes, or NULL when it is none. */
static const unsigned char* sector_data(const unsigned char* raw)
{
    return raw[15] == 2 ? raw + HEADER + 8 : raw[15] == 1 ? raw + HEADER : NULL;
}

static bool raw_sync(const unsigned char* raw)
{
    static const unsigned char sync[12] = { 0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0 };
    return !memcmp(raw, sync, sizeof sync);
}

/* The .bin a cue sheet's first FILE line names, in the sheet's folder (malloc'd); NULL when it names none. */
static char* cue_image(const char* cue)
{
    size_t size;
    char* text = SDL_LoadFile(cue, &size);
    char* found = NULL;
    for (char* line = text; line && *line && !found;) {
        char* next = line + strcspn(line, "\r\n");
        if (*next)
            *next++ = 0;
        if (!strncmp(line, "\xef\xbb\xbf", 3))
            line += 3;
        line += strspn(line, " \t");
        if (!SDL_strncasecmp(line, "FILE", 4) && (line[4] == ' ' || line[4] == '\t')) {
            char *name = line + 4 + strspn(line + 4, " \t"), *end;
            if (*name == '"')
                end = strchr(++name, '"');
            else
                end = strrchr(name, ' '); /* (then the file's type) */
            if (end)
                *end = 0;
            /* the name alone: a sheet with the folder of the machine that made it still means the file beside it */
            for (char* p = name; *p; p++)
                if (*p == '/' || *p == '\\')
                    name = p + 1;
            const char* slash = NULL;
            for (const char* p = cue; *p; p++)
                if (*p == '/' || *p == '\\')
                    slash = p;
            if (*name)
                SDL_asprintf(&found, "%.*s%s", slash ? (int)(slash + 1 - cue) : 0, cue, name);
        }
        line = next;
    }
    SDL_free(text);
    return found;
}

static const char* base_name(const char* path)
{
    const char* name = path;
    for (const char* p = path; *p; p++)
        if (*p == '/' || *p == '\\')
            name = p + 1;
    return name;
}

/* Opens the image and says whether its sectors are raw ones. */
static enum pc_setup_result open_image(const char* path, image_file* image, struct pc_setup_report* out)
{
    size_t n = strlen(path);
    char* named = n > 4 && !SDL_strcasecmp(path + n - 4, ".cue") ? cue_image(path) : NULL;
    image->io = SDL_IOFromFile(named ? named : path, "rb");
    if (!image->io && named)
        snprintf(out->path, sizeof out->path, "%s", base_name(named));
    SDL_free(named);
    if (!image->io)
        return PC_SETUP_NO_FILE;
    Sint64 size = SDL_GetIOSize(image->io);
    image->sectors = size > 0 ? size / RAW : 0;
    unsigned char raw[2 * RAW], volume[6];
    if (read_raw(image, 0, 2, raw) && raw_sync(raw) && raw_sync(raw + RAW))
        return PC_SETUP_OK;
    bool iso = SDL_SeekIO(image->io, 16 * DATA, SDL_IO_SEEK_SET) >= 0 && SDL_ReadIO(image->io, volume, sizeof volume) == sizeof volume
        && !memcmp(volume + 1, "CD001", 5);
    SDL_CloseIO(image->io);
    image->io = NULL;
    return iso ? PC_SETUP_ISO : PC_SETUP_NOT_RAW;
}

static unsigned le32(const unsigned char* p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24; }

/* The disc's serial from the executable its SYSTEM.CNF starts ("cdrom:\SLUS_010.40;1" is SLUS-01040); "" when there is none. The file is
 * looked up in the disc's own directory: another release has it elsewhere. */
static void read_serial(const image_file* image, char out[16])
{
    unsigned char raw[RAW], directory[RAW];
    const unsigned char *volume, *entries, *cnf;
    out[0] = 0;
    if (!read_raw(image, 16, 1, raw) || !(volume = sector_data(raw)) || memcmp(volume + 1, "CD001", 5))
        return;
    long long root = le32(volume + 156 + 2);
    unsigned length = le32(volume + 156 + 10);
    for (unsigned s = 0; s < (length + DATA - 1) / DATA && s < 64; s++) {
        if (!read_raw(image, root + s, 1, directory) || !(entries = sector_data(directory)))
            return;
        for (unsigned at = 0; at + 33 < DATA && entries[at] && at + entries[at] <= DATA; at += entries[at]) {
            const unsigned char* e = entries + at;
            if (e[0] < 33 + 10 || e[32] < 10 || memcmp(e + 33, "SYSTEM.CNF", 10))
                continue;
            if (!read_raw(image, le32(e + 2), 1, raw) || !(cnf = sector_data(raw)))
                return;
            char text[257];
            unsigned size = le32(e + 10) < sizeof text - 1 ? le32(e + 10) : sizeof text - 1;
            memcpy(text, cnf, size);
            text[size] = 0;
            const char* boot = strstr(text, "cdrom:");
            if (!boot)
                return;
            boot += 6;
            boot += strspn(boot, "\\/");
            char serial[16];
            int n = 0;
            for (const char* p = boot; *p && *p != ';' && *p != '\r' && *p != '\n' && n < 9; p++)
                if (n < 4 ? SDL_isalpha((unsigned char)*p) : SDL_isdigit((unsigned char)*p))
                    serial[n++] = (char)SDL_toupper((unsigned char)*p);
            if (n == 9)
                snprintf(out, 16, "%.4s-%.5s", serial, serial + 4);
            return;
        }
    }
}

/* ---- One asset, from the image ---- */

typedef struct {
    pc_setup_progress progress;
    void* user;
    const volatile int* cancel;
    unsigned long long done, total;
    long long space_cap; /* ROOD_SETUP_SPACE_CAP (tests): the disk is full once this many bytes are written; -1: none */
    unsigned long long written;
} work;

static bool cancelled(const work* w) { return w && w->cancel && *w->cancel; }

/* Reads asset `id` in the tree's form (a file's bytes; a stream's sectors without sync and header), into `to` too unless it is NULL.
 * OK: every byte was read, written, and has the asset's digest. */
static enum pc_setup_result copy_asset(const image_file* image, int id, SDL_IOStream* to, work* w)
{
    const struct pc_asset* a = &pc_assets[id];
    unsigned char* raw = malloc((size_t)BLOCK * RAW);
    if (!raw)
        return PC_SETUP_WRITE_FAILED;
    struct pc_sha256* sha = pc_sha256_begin();
    enum pc_setup_result result = PC_SETUP_OK;
    unsigned left = a->bytes;
    for (int s = 0; s < a->sectors && result == PC_SETUP_OK; s += BLOCK) {
        int count = a->sectors - s < BLOCK ? a->sectors - s : BLOCK;
        if (cancelled(w)) {
            result = PC_SETUP_CANCELLED;
            break;
        }
        if (!read_raw(image, a->lba + s, count, raw)) {
            result = PC_SETUP_BAD_FILE;
            break;
        }
        /* the sectors' bytes, closed up in place */
        size_t bytes = 0;
        for (int i = 0; i < count && result == PC_SETUP_OK; i++) {
            const unsigned char* from = a->kind == 'X' ? raw + (size_t)i * RAW + HEADER : sector_data(raw + (size_t)i * RAW);
            unsigned n = a->kind == 'X' ? STREAM_SECTOR : DATA;
            if (!from) {
                result = PC_SETUP_BAD_FILE;
                break;
            }
            n = n < left ? n : left;
            memmove(raw + bytes, from, n);
            bytes += n, left -= n;
        }
        if (result != PC_SETUP_OK)
            break;
        pc_sha256_add(sha, raw, bytes);
        if (!to)
            continue;
        if ((w->space_cap >= 0 && w->written + bytes > (unsigned long long)w->space_cap) || SDL_WriteIO(to, raw, bytes) != bytes) {
            result = PC_SETUP_WRITE_FAILED;
            break;
        }
        w->written += bytes, w->done += bytes;
        if (w->progress && s + BLOCK < a->sectors) /* (the file's last block is reported once the file is in place) */
            w->progress(w->user, w->done, w->total, a->path);
    }
    char hex[65];
    pc_sha256_end(sha, hex);
    free(raw);
    if (result == PC_SETUP_OK && (left || !pc_asset_digests[id] || strcmp(hex, pc_asset_digests[id])))
        result = PC_SETUP_BAD_FILE;
    return result;
}

static bool in_tree(int id) { return pc_asset_digests[id] != NULL; }

static enum pc_setup_result check_image(const image_file* image, struct pc_setup_report* out)
{
    read_serial(image, out->serial);
    if (strcmp(out->serial, SERIAL))
        return PC_SETUP_WRONG_RELEASE;
    const char* path;
    for (int i = 0; (path = pc_import_file_path(i)); i++) {
        int id = pc_asset_find(path);
        if (id < 0 || copy_asset(image, id, NULL, NULL) != PC_SETUP_OK)
            ++out->mismatched;
    }
    if (out->mismatched)
        return PC_SETUP_STARTUP_MISMATCH;
    for (int id = 0; id < pc_asset_count; id++)
        if (in_tree(id) && pc_assets[id].lba + pc_assets[id].sectors > image->sectors) {
            snprintf(out->path, sizeof out->path, "%s", pc_assets[id].path);
            out->cut_short = 1;
            return PC_SETUP_BAD_FILE;
        }
    return PC_SETUP_OK;
}

enum pc_setup_result pc_setup_check(const char* path, struct pc_setup_report* out)
{
    image_file image = { 0 };
    memset(out, 0, sizeof *out);
    enum pc_setup_result result = open_image(path, &image, out);
    if (result == PC_SETUP_OK)
        result = check_image(&image, out);
    if (image.io)
        SDL_CloseIO(image.io);
    return finish(out, result);
}

/* ---- The tree ---- */

/* What the marker says: the catalog this build reads (its paths, sizes and digests), and how many files that is. A tree of another catalog
 * is not this build's. (malloc'd) */
static char* marker_text(void)
{
    struct pc_sha256* sha = pc_sha256_begin();
    int files = 0;
    for (int id = 0; id < pc_asset_count; id++)
        if (in_tree(id)) {
            char line[400];
            int n = snprintf(line, sizeof line, "%s %u %s\n", pc_assets[id].path, pc_assets[id].bytes, pc_asset_digests[id]);
            pc_sha256_add(sha, line, (size_t)n);
            ++files;
        }
    char hex[65], *text = NULL;
    pc_sha256_end(sha, hex);
    SDL_asprintf(&text, "catalog=%s\nfiles=%d\n", hex, files);
    return text;
}

static char* tree_path(const char* root, const char* path, const char* suffix)
{
    char* out = NULL;
    SDL_asprintf(&out, "%s/data%s%s%s", root, *path ? "/" : "", path, suffix);
    return out;
}

int pc_setup_tree_marked(const char* root)
{
    char *path = tree_path(root, ".unpacked", ""), *have = SDL_LoadFile(path, NULL);
    char* want = have ? marker_text() : NULL; /* (most starts have no tree: nothing to work out) */
    int same = have && !strcmp(have, want);
    SDL_free(have);
    SDL_free(want);
    SDL_free(path);
    return same;
}

/* The bytes free on the disk of `folder` for this user; -1 when the system does not say. */
static long long free_bytes(const char* folder)
{
    const char* test = getenv("ROOD_TEST_SETUP_FREE");
    if (test && *test)
        return atoll(test);
#ifdef _WIN32
    wchar_t wide[1024];
    ULARGE_INTEGER available;
    if (!MultiByteToWideChar(CP_UTF8, 0, folder, -1, wide, 1024) || !GetDiskFreeSpaceExW(wide, &available, NULL, NULL))
        return -1;
    return (long long)available.QuadPart;
#else
    struct statvfs fs;
    return statvfs(folder, &fs) ? -1 : (long long)fs.f_bavail * (long long)fs.f_frsize;
#endif
}

/* Whether the tree's file is there with the asset's bytes. */
static bool file_matches(const char* path, int id, const work* w)
{
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE || info.size != pc_assets[id].bytes)
        return false;
    SDL_IOStream* f = SDL_IOFromFile(path, "rb");
    unsigned char* block = malloc(1 << 20);
    struct pc_sha256* sha = pc_sha256_begin();
    size_t n;
    while (f && block && !cancelled(w) && (n = SDL_ReadIO(f, block, 1 << 20)) > 0)
        pc_sha256_add(sha, block, n);
    char hex[65];
    pc_sha256_end(sha, hex);
    free(block);
    if (f)
        SDL_CloseIO(f);
    return f && !strcmp(hex, pc_asset_digests[id]);
}

/* A file's room on the disk: whole blocks of 4 KB. */
static unsigned long long room(int id) { return (pc_assets[id].bytes + 4095ull) / 4096 * 4096; }

static enum pc_setup_result write_asset(const image_file* image, const char* root, int id, work* w)
{
    char *path = tree_path(root, pc_assets[id].path, ""), *part = tree_path(root, pc_assets[id].path, ".part");
    char* folder = SDL_strdup(path);
    *strrchr(folder, '/') = 0;
    enum pc_setup_result result = PC_SETUP_WRITE_FAILED;
    SDL_IOStream* f = SDL_CreateDirectory(folder) ? SDL_IOFromFile(part, "wb") : NULL;
    if (f) {
        result = copy_asset(image, id, f, w);
        if (!SDL_CloseIO(f) && result == PC_SETUP_OK) /* (the last bytes may only be written here) */
            result = PC_SETUP_WRITE_FAILED;
        if (result == PC_SETUP_OK && !SDL_RenamePath(part, path))
            result = PC_SETUP_WRITE_FAILED;
        if (result != PC_SETUP_OK)
            SDL_RemovePath(part);
    }
    SDL_free(folder);
    SDL_free(part);
    SDL_free(path);
    return result;
}

static bool write_marker(const char* root)
{
    char *path = tree_path(root, ".unpacked", ""), *part = tree_path(root, ".unpacked", ".part"), *text = marker_text();
    bool ok = SDL_SaveFile(part, text, strlen(text)) && SDL_RenamePath(part, path);
    if (!ok)
        SDL_RemovePath(part);
    SDL_free(text);
    SDL_free(part);
    SDL_free(path);
    return ok;
}

static enum pc_setup_result unpack(const image_file* image, const char* root, work* w, struct pc_setup_report* out)
{
    char *data = tree_path(root, "", ""), *marker = tree_path(root, ".unpacked", "");
    SDL_PathInfo info;
    bool ready = SDL_CreateDirectory(data) && (!SDL_GetPathInfo(marker, &info) || SDL_RemovePath(marker));
    SDL_free(marker);
    bool* have = calloc((size_t)pc_asset_count, sizeof *have);
    enum pc_setup_result result = ready && have ? PC_SETUP_OK : PC_SETUP_WRITE_FAILED;
    unsigned long long needed = 0;
    int files = 0;
    for (int id = 0; id < pc_asset_count && result == PC_SETUP_OK; id++) {
        if (!in_tree(id))
            continue;
        char* path = tree_path(root, pc_assets[id].path, "");
        have[id] = file_matches(path, id, w);
        SDL_free(path);
        w->total += pc_assets[id].bytes, ++files;
        if (have[id])
            w->done += pc_assets[id].bytes;
        else
            needed += room(id);
        if (cancelled(w))
            result = PC_SETUP_CANCELLED;
    }
    if (result == PC_SETUP_OK) {
        long long space = free_bytes(data);
        if (space >= 0 && (unsigned long long)space < needed)
            result = PC_SETUP_NO_SPACE;
        else if (w->done && w->progress)
            w->progress(w->user, w->done, w->total, "");
    }
    for (int id = 0; id < pc_asset_count && result == PC_SETUP_OK; id++) {
        if (!in_tree(id) || have[id])
            continue;
        unsigned long long before = w->done;
        result = write_asset(image, root, id, w);
        if (result == PC_SETUP_OK) {
            w->done = before + pc_assets[id].bytes;
            needed -= room(id);
            if (w->progress)
                w->progress(w->user, w->done, w->total, pc_assets[id].path);
            continue;
        }
        if (result != PC_SETUP_CANCELLED)
            snprintf(out->path, sizeof out->path, "%s", pc_assets[id].path);
        long long space = free_bytes(data);
        if (result == PC_SETUP_WRITE_FAILED && ((space >= 0 && (unsigned long long)space < room(id)) || w->space_cap >= 0))
            result = PC_SETUP_NO_SPACE; /* the disk filled on the way */
    }
    if (result == PC_SETUP_NO_SPACE)
        out->bytes_needed = needed;
    if (result == PC_SETUP_OK && !write_marker(root))
        result = PC_SETUP_WRITE_FAILED;
    if (result == PC_SETUP_OK)
        out->files = files;
    free(have);
    SDL_free(data);
    return result;
}

enum pc_setup_result pc_setup_unpack(const char* path, const char* root, pc_setup_progress progress, void* user,
    const volatile int* cancel, struct pc_setup_report* out)
{
    image_file image = { 0 };
    const char* cap = getenv("ROOD_SETUP_SPACE_CAP");
    work w = { .progress = progress, .user = user, .cancel = cancel, .space_cap = cap && *cap ? atoll(cap) : -1 };
    memset(out, 0, sizeof *out);
    enum pc_setup_result result = open_image(path, &image, out);
    if (result == PC_SETUP_OK)
        result = check_image(&image, out);
    if (result == PC_SETUP_OK)
        result = unpack(&image, root, &w, out);
    if (image.io)
        SDL_CloseIO(image.io);
    return finish(out, result);
}

int pc_setup_tree_files(void)
{
    int files = 0;
    for (int id = 0; id < pc_asset_count; id++)
        files += in_tree(id);
    return files;
}

enum pc_setup_result pc_setup_verify(const char* root, pc_setup_progress progress, void* user, const volatile int* cancel,
    struct pc_setup_report* out)
{
    work w = { .progress = progress, .user = user, .cancel = cancel };
    memset(out, 0, sizeof *out);
    for (int id = 0; id < pc_asset_count; id++)
        if (in_tree(id))
            w.total += pc_assets[id].bytes, ++out->files;
    for (int id = 0; id < pc_asset_count; id++) {
        if (!in_tree(id))
            continue;
        char* path = tree_path(root, pc_assets[id].path, "");
        bool right = file_matches(path, id, &w);
        SDL_free(path);
        if (cancelled(&w))
            return finish(out, PC_SETUP_CANCELLED);
        if (!right) {
            char* marker = tree_path(root, ".unpacked", "");
            SDL_RemovePath(marker);
            SDL_free(marker);
            snprintf(out->path, sizeof out->path, "%s", pc_assets[id].path);
            out->unpacked_file = 1;
            return finish(out, PC_SETUP_BAD_FILE);
        }
        w.done += pc_assets[id].bytes;
        if (progress)
            progress(user, w.done, w.total, pc_assets[id].path);
    }
    return finish(out, PC_SETUP_OK);
}

/* ---- What the player reads ---- */

/* A disc's region by its serial's letters. */
static const char* region(const char* serial)
{
    if (!strncmp(serial, "SLES", 4) || !strncmp(serial, "SCES", 4))
        return "a European disc";
    if (!strncmp(serial, "SLPS", 4) || !strncmp(serial, "SLPM", 4) || !strncmp(serial, "SCPS", 4))
        return "a Japanese disc";
    return "another disc";
}

const char* pc_setup_message(const struct pc_setup_report* r)
{
    static char text[512];
    static const char again[] = "Rip your disc again in BIN/CUE mode, then choose the new file.";
    switch (r->result) {
    case PC_SETUP_OK:
        if (r->files) {
            snprintf(text, sizeof text, "All %d files are unpacked and match the original disc, so the disc image isn't needed any more.", r->files);
            break;
        }
        return "This is Vagrant Story (USA), and its files match the original disc.";
    case PC_SETUP_NO_FILE:
        if (!r->path[0])
            return "That file can't be opened. Check that it is still there, then choose it again.";
        snprintf(text, sizeof text, "The .cue file names %s, which isn't beside it. Keep the two files in one folder, or choose the .bin file itself.", r->path);
        break;
    case PC_SETUP_ISO:
        return "This is an ISO (2048-byte sectors), which leaves out the disc's music and movie. Rip your disc again in BIN/CUE mode, then choose the "
               ".bin file.";
    case PC_SETUP_NOT_RAW:
        return "This isn't a raw disc image. Rip your disc in BIN/CUE mode, then choose the .bin file.";
    case PC_SETUP_WRONG_RELEASE:
        if (r->serial[0])
            snprintf(text, sizeof text, "This is %s (%s). rood-boi needs the US disc of Vagrant Story, " SERIAL ".", region(r->serial), r->serial);
        else
            return "This isn't a disc of Vagrant Story. rood-boi needs the US disc, " SERIAL ".";
        break;
    case PC_SETUP_STARTUP_MISMATCH:
        snprintf(text, sizeof text, "%d start-up file%s from the original disc, so the image may be patched or damaged. %s", r->mismatched,
            r->mismatched == 1 ? " differs" : "s differ", again);
        break;
    case PC_SETUP_BAD_FILE:
        if (r->unpacked_file)
            snprintf(text, sizeof text, "%s is missing or no longer matches the original disc. Choose your disc image to unpack it again: the files that "
                "are right are kept.", r->path);
        else if (r->cut_short)
            snprintf(text, sizeof text, "The image ends before %s does, so part of the disc is missing. %s", r->path, again);
        else
            snprintf(text, sizeof text, "%s differs from the original disc, so the image may be patched or damaged. %s", r->path, again);
        break;
    case PC_SETUP_NO_SPACE:
        snprintf(text, sizeof text, "There isn't enough room on the disk: the rest needs %llu MB free. Make room, then try again: what is already unpacked is kept.",
            r->bytes_needed / 1000000 + 1);
        break;
    case PC_SETUP_WRITE_FAILED:
        return "The game's folder can't be written to. Check its permissions, or move the game to a folder of your own, then try again.";
    case PC_SETUP_CANCELLED:
        return "Unpacking was stopped. What is already unpacked is kept, and the next try goes on from there.";
    }
    return text;
}

/* ---- The command line ---- */

static void print_string(const char* s)
{
    putchar('"');
    for (; *s; s++) {
        if (*s == '"' || *s == '\\')
            putchar('\\');
        if ((unsigned char)*s < 0x20)
            printf("\\u%04x", *s);
        else
            putchar(*s);
    }
    putchar('"');
}

static void print_progress(void* user, unsigned long long done, unsigned long long total, const char* path)
{
    (void)user;
    printf("{\"progress\":%llu,\"total\":%llu,\"path\":", done, total);
    print_string(path);
    puts("}");
    fflush(stdout);
}

const char* pc_setup_result_name(enum pc_setup_result result)
{
    static const char* const names[] = { "OK", "NO_FILE", "ISO", "NOT_RAW", "WRONG_RELEASE", "STARTUP_MISMATCH", "BAD_FILE", "NO_SPACE",
        "WRITE_FAILED", "CANCELLED" };
    return names[result];
}

static int print_report(const struct pc_setup_report* r)
{
    printf("{\"result\":\"%s\",\"serial\":\"%s\",\"mismatched\":%d,\"bytes_needed\":%llu,\"path\":", pc_setup_result_name(r->result), r->serial, r->mismatched,
        r->bytes_needed);
    print_string(r->path);
    printf(",\"message\":");
    print_string(pc_setup_message(r));
    puts("}");
    fflush(stdout);
    return (int)r->result;
}

/* FIPS 180-4's examples: "abc", the empty message, and the 448-bit one. */
static int sha256_selftest(void)
{
    static const struct { const char *text, *hex; } vectors[] = {
        { "abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" },
        { "", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" },
        { "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1" },
    };
    int bad = 0;
    for (size_t i = 0; i < sizeof vectors / sizeof *vectors; i++) {
        char hex[65];
        struct pc_sha256* sha = pc_sha256_begin();
        for (const char* p = vectors[i].text; *p; p++)
            pc_sha256_add(sha, p, 1);
        pc_sha256_end(sha, hex);
        bad += strcmp(hex, vectors[i].hex) || !pc_sha256_matches(vectors[i].text, strlen(vectors[i].text), hex);
    }
    printf("{\"result\":\"%s\"}\n", bad ? "FAILED" : "OK");
    return bad;
}

int pc_setup_command(int argc, char** argv)
{
#ifdef _WIN32
    /* main's arguments are in the system's code page, which has no letters for some names: the real ones, as UTF-8. */
    int all;
    wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &all);
    if (wide && all >= argc) {
        char** utf8 = calloc((size_t)argc + 1, sizeof *utf8);
        for (int i = 0; utf8 && i < argc; i++) {
            const wchar_t* from = wide[all - argc + i];
            int n = WideCharToMultiByte(CP_UTF8, 0, from, -1, NULL, 0, NULL, NULL);
            utf8[i] = malloc((size_t)n + 1);
            if (utf8[i])
                WideCharToMultiByte(CP_UTF8, 0, from, -1, utf8[i], n, NULL, NULL);
        }
        if (utf8)
            argv = utf8; /* (kept: the process ends after this) */
    }
#endif
    struct pc_setup_report report;
    if (argc == 2 && !strcmp(argv[0], "check")) {
        pc_setup_check(argv[1], &report);
        return print_report(&report);
    }
    if (argc == 3 && !strcmp(argv[0], "unpack")) {
        pc_setup_unpack(argv[1], argv[2], print_progress, NULL, NULL, &report);
        return print_report(&report);
    }
    if (argc == 1 && !strcmp(argv[0], "where")) { /* the folder an unpack should be given, and whether a whole tree is there */
        printf("{\"result\":\"OK\",\"root\":");
        print_string(pc_data_root());
        printf(",\"unpacked\":%s,\"reads\":\"%s\"}\n", pc_asset_tree_verified() ? "true" : "false", pc_asset_source_name());
        return 0;
    }
    if (argc == 1 && !strcmp(argv[0], "sha256-selftest"))
        return sha256_selftest();
    fprintf(stderr, "usage: --setup check IMAGE | unpack IMAGE FOLDER | where | sha256-selftest\n");
    return 64;
}
