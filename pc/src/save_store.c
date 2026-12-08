/* The native save store: see save_store.h. */
#include "save_store.h"
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "platform.h"

static void put16(unsigned char* p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}
static void put32(unsigned char* p, unsigned v)
{
    put16(p, v);
    put16(p + 2, v >> 16);
}
static void put64(unsigned char* p, unsigned long long v)
{
    put32(p, (unsigned)v);
    put32(p + 4, (unsigned)(v >> 32));
}
static unsigned get16(const unsigned char* p) { return p[0] | p[1] << 8; }
static unsigned get32(const unsigned char* p) { return get16(p) | (unsigned)get16(p + 2) << 16; }
static unsigned long long get64(const unsigned char* p) { return get32(p) | (unsigned long long)get32(p + 4) << 32; }

unsigned long long ss_digest(const void* data, size_t size)
{
    const unsigned char* p = data;
    unsigned long long h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < size; i++)
        h = (h ^ p[i]) * 0x100000001B3ull;
    return h;
}

int ss_name_ok(const char* name)
{
    size_t n = strlen(name);
    if (n < 1 || n >= SS_NAME)
        return 0;
    for (size_t i = 0; i < n; i++) {
        char c = name[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

/* The game's save (MENU7 savedata_t): its summary is the 0x80 bytes at 0x180, the first four a key and the rest
 * deciphered by a keystream (key *= 0x19660D, the byte minus key >> 24). */
void ss_summarize(ss_info* info, const void* data, unsigned size)
{
    enum { AT = 0x180, LEN = 0x7C };
    unsigned char s[LEN];
    const unsigned char* d = data;
    unsigned key;

    info->flags &= ~(unsigned)SS_FLAG_SUMMARY;
    memset(info->play, 0, sizeof info->play);
    info->saves_total = info->saves_journey = info->hp = info->hp_max = info->mp = info->mp_max = 0;
    info->location = info->clear_count = info->map_completion = info->generation = 0;
    if (!d || size < AT + 4 + LEN)
        return;
    key = get32(d + AT);
    for (int i = 0; i < LEN; i++) {
        key *= 0x19660Du;
        s[i] = (unsigned char)(d[AT + 4 + i] - (key >> 24));
    }
    if (get32(s + 8) != 0x20000107u) /* the format signature */
        return;
    info->generation = get32(s + 4);
    memcpy(info->play, s + 12, 4);
    info->saves_total = get16(s + 16);
    info->saves_journey = get16(s + 18);
    info->hp = get16(s + 20);
    info->hp_max = get16(s + 22);
    info->location = s[24];
    info->clear_count = s[25];
    info->map_completion = s[26];
    info->mp = get16(s + 28);
    info->mp_max = get16(s + 30);
    info->flags |= SS_FLAG_SUMMARY;
}

size_t ss_encode(ss_info* info, const void* data, unsigned size, unsigned char* out, size_t cap)
{
    size_t total = (size_t)SS_HEADER + size;
    if (cap < total)
        return 0;
    info->size = size;
    info->digest = ss_digest(data, size);
    ss_summarize(info, data, size);
    memset(out, 0, SS_HEADER);
    memcpy(out, "RSAV", 4);
    put32(out + 4, SS_VERSION);
    put32(out + 8, SS_HEADER);
    put32(out + 12, size);
    put64(out + 16, info->digest);
    put64(out + 24, (unsigned long long)info->saved_at);
    memcpy(out + 32, info->name, SS_NAME - 1);
    put32(out + 56, info->flags);
    memcpy(out + 60, info->play, 4);
    put16(out + 64, info->saves_total);
    put16(out + 66, info->saves_journey);
    put16(out + 68, info->hp);
    put16(out + 70, info->hp_max);
    put16(out + 72, info->mp);
    put16(out + 74, info->mp_max);
    out[76] = (unsigned char)info->location;
    out[77] = (unsigned char)info->clear_count;
    out[78] = (unsigned char)info->map_completion;
    put32(out + 80, info->generation);
    memcpy(out + SS_HEADER, data, size);
    return total;
}

int ss_decode(const unsigned char* in, size_t len, ss_info* info, const unsigned char** data)
{
    unsigned header, size;
    if (len < SS_HEADER || memcmp(in, "RSAV", 4))
        return -1;
    if (get32(in + 4) < 1 || get32(in + 4) > SS_VERSION)
        return -2;
    header = get32(in + 8);
    size = get32(in + 12);
    if (header < SS_HEADER || header > len || size > len - header || len - header != size)
        return -1;
    memset(info, 0, sizeof *info);
    info->size = size;
    info->digest = get64(in + 16);
    info->saved_at = (long long)get64(in + 24);
    memcpy(info->name, in + 32, SS_NAME - 1);
    info->flags = get32(in + 56);
    memcpy(info->play, in + 60, 4);
    info->saves_total = get16(in + 64);
    info->saves_journey = get16(in + 66);
    info->hp = get16(in + 68);
    info->hp_max = get16(in + 70);
    info->mp = get16(in + 72);
    info->mp_max = get16(in + 74);
    info->location = in[76];
    info->clear_count = in[77];
    info->map_completion = in[78];
    info->generation = get32(in + 80);
    if (!ss_name_ok(info->name) || ss_digest(in + header, size) != info->digest)
        return -3;
    *data = in + header;
    return 0;
}

int ss_path(const char* dir, const char* name, char* out, size_t size)
{
    return ss_name_ok(name) && snprintf(out, size, "%s/%s.rsav", dir, name) < (int)size ? 0 : -1;
}
int ss_exists(const char* dir, const char* name)
{
    char path[640];
    struct stat st;
    return !ss_path(dir, name, path, sizeof path) && !stat(path, &st);
}

int ss_mkdirs(const char* path)
{
    char buf[640];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof buf)
        return -1;
    memcpy(buf, path, n + 1);
    for (size_t i = 1; i <= n; i++) {
        if (buf[i] != '/' && buf[i] != '\\' && buf[i] != 0)
            continue;
#ifdef _WIN32
        if (i == 2 && buf[1] == ':')
            continue; /* the drive ("C:"): Windows' mkdir says "access denied" for it, not EEXIST */
#endif
        char c = buf[i];
        buf[i] = 0;
        if (pc_mkdir(buf) && errno != EEXIST)
            return -1;
        buf[i] = c;
    }
    struct stat st;
    return !stat(path, &st) && S_ISDIR(st.st_mode) ? 0 : -1;
}

int ss_write(const char* dir, ss_info* info, const void* data, unsigned size)
{
    char path[640], temp[660];
    size_t total = (size_t)SS_HEADER + size;
    unsigned char* buf = malloc(total);
    FILE* f;
    int ok = 0;

    if (!buf || ss_path(dir, info->name, path, sizeof path) || ss_mkdirs(dir)) {
        free(buf);
        return -1;
    }
    ss_encode(info, data, size, buf, total);
    snprintf(temp, sizeof temp, "%s.tmp", path);
    f = fopen(temp, "wb");
    if (f) {
        ok = fwrite(buf, 1, total, f) == total;
        ok = fclose(f) == 0 && ok;
        ok = ok && pc_replace_file(temp, path) == 0;
        if (!ok)
            remove(temp);
    }
    free(buf);
    return ok ? 0 : -1;
}

int ss_read(const char* dir, const char* name, ss_info* info, unsigned char** data)
{
    char path[640];
    FILE* f;
    long n;
    unsigned char* buf = NULL;
    const unsigned char* payload;
    int result;

    if (ss_path(dir, name, path, sizeof path) || !(f = fopen(path, "rb")))
        return -4;
    if (fseek(f, 0, SEEK_END) || (n = ftell(f)) < 0 || n > (1 << 24) || fseek(f, 0, SEEK_SET)
        || !(buf = malloc((size_t)n + 1)) || fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        fclose(f);
        return -4;
    }
    fclose(f);
    result = ss_decode(buf, (size_t)n, info, &payload);
    if (!result) {
        memmove(buf, payload, info->size);
        *data = buf;
    } else
        free(buf);
    return result;
}

int ss_remove(const char* dir, const char* name)
{
    char path[640];
    return ss_path(dir, name, path, sizeof path) ? -1 : remove(path);
}

static int by_name(const void* a, const void* b) { return strcmp((const char*)a, (const char*)b); }

int ss_list(const char* dir, char names[][SS_NAME], int max)
{
    DIR* d = opendir(dir);
    struct dirent* e;
    int count = 0, kept = 0;

    if (!d)
        return 0;
    while ((e = readdir(d))) {
        size_t n = strlen(e->d_name);
        char name[SS_NAME];
        if (n < 6 || n - 5 >= SS_NAME || strcmp(e->d_name + n - 5, ".rsav"))
            continue;
        memcpy(name, e->d_name, n - 5);
        name[n - 5] = 0;
        if (!ss_name_ok(name))
            continue;
        count++;
        if (kept < max)
            memcpy(names[kept++], name, SS_NAME);
    }
    closedir(d);
    qsort(names, (size_t)kept, SS_NAME, by_name);
    return count;
}
