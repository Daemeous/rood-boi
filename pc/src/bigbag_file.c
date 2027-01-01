/* The bigger bag's file next to a card save (bigbag.h): host side, the game's libc is the PS1's. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform.h"
#include "bigbag.h"

int pc_native_save_file_path(int slot, int file, char* out, int size); /* memory_card.c */
extern void pc_log(const char*);

static pc_store scratch;

pc_store* pc_bigbag_scratch(void) { return &scratch; }

void pc_bigbag_log(const char* text)
{
    char line[512];
    snprintf(line, sizeof line, "[bigbag] %s", text);
    pc_log(line);
}

int pc_bigbag_path(int port, int file, char* out, int size)
{
    char* dot;
    if (!pc_native_save_file_path(port, file, out, size))
        return 0;
    dot = strrchr(out, '.'); /* <folder>/BASLUS-01040VAG<file>.json -> .bigbag */
    if (!dot || strcmp(dot, ".json") != 0 || (int)(dot - out) + 8 > size)
        return 0;
    strcpy(dot, ".bigbag");
    return 1;
}

static unsigned long long fnv_file(const char* path, long skip, int* ok)
{
    unsigned long long h = 0xCBF29CE484222325ull;
    unsigned char buf[4096];
    size_t n, i;
    FILE* in = fopen(path, "rb");

    *ok = 0;
    if (!in)
        return h;
    if (skip && fseek(in, skip, SEEK_SET) != 0) {
        fclose(in);
        return h;
    }
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
        for (i = 0; i < n; ++i) {
            h ^= buf[i];
            h *= 0x100000001B3ull;
        }
        *ok = 1;
    }
    if (ferror(in))
        *ok = 0;
    fclose(in);
    return h;
}

unsigned long long pc_bigbag_save_digest(int port, int file, int* ok)
{
    char path[1024];
    *ok = 0;
    if (!pc_native_save_file_path(port, file, path, sizeof path))
        return 0;
    return fnv_file(path, 0, ok);
}

unsigned long long pc_bigbag_legacy_digest(int port, int file, int* ok)
{
    char path[1024];
    char* dot;
    *ok = 0;
    if (!pc_native_save_file_path(port, file, path, sizeof path) || !(dot = strrchr(path, '.'))
        || (size_t)(dot - path) + 6 > sizeof path)
        return 0;
    strcpy(dot, ".rsav"); /* the RSAV beside it (save_store.c's format: a 128-byte header, then the game's bytes,
                           * which the old bag file's digest covered) */
    return fnv_file(path, 128, ok);
}

static pc_bigbag auto_bag;
static int auto_held;

void pc_bigbag_auto_hold(const pc_bigbag* b)
{
    auto_bag = *b;
    auto_held = 1;
}

void pc_bigbag_auto_saved(int file)
{
    char path[1024];
    int ok;
    if (!auto_held)
        return;
    auto_held = 0;
    auto_bag.save_digest = pc_bigbag_save_digest(0, file, &ok);
    if (!ok || !pc_bigbag_path(0, file, path, sizeof path) || !pc_bigbag_write(path, &auto_bag))
        pc_bigbag_log("autosave: the bag file could not be written: its items are in the save's storage");
}

static unsigned long long fnv_bytes(const void* data, size_t size)
{
    const unsigned char* p = (const unsigned char*)data;
    unsigned long long h = 0xCBF29CE484222325ull;
    size_t i;
    for (i = 0; i < size; ++i) {
        h ^= p[i];
        h *= 0x100000001B3ull;
    }
    return h;
}

/* memory_card.c converted an old save (a card file's or an RSAV's game bytes, `payload`) to the JSON `json_path`: a bag
 * file written against those bytes, beside the storage sidecar (<card>.container<N> -> <card>.bigbag<N>,
 * <folder>/<name>.container -> <name>.bigbag), is written again beside the JSON against the JSON. */
void pc_bigbag_imported(const char* sidecar_path, const void* payload, unsigned size, const char* json_path,
    const void* json, size_t length)
{
    static pc_bigbag bag;
    char from[1100], to[1100];
    const char* dot = strrchr(sidecar_path, '.');
    const char* jdot = strrchr(json_path, '.');

    if (!dot || strncmp(dot, ".container", 10) != 0 || !jdot || strcmp(jdot, ".json") != 0
        || strlen(sidecar_path) + 8 > sizeof from || strlen(json_path) + 8 > sizeof to)
        return;
    snprintf(from, sizeof from, "%.*s.bigbag%s", (int)(dot - sidecar_path), sidecar_path, dot + 10);
    snprintf(to, sizeof to, "%.*s.bigbag", (int)(jdot - json_path), json_path);
    if (pc_bigbag_read(from, &bag) != 1)
        return;
    if (bag.save_digest != fnv_bytes(payload, size)) {
        pc_bigbag_log("import: the old bag file is for another save: its items stay in storage");
        return;
    }
    bag.save_digest = fnv_bytes(json, length);
    if (pc_bigbag_write(to, &bag))
        pc_bigbag_log("import: the bag file moved along with the save");
    else
        pc_bigbag_log("import: cannot write the bag file beside the JSON save");
}

/* little endian, field by field: "RBAG", u32 version, u32 in_store, u64 digest, 6 x u32 counts, then per item
 * u32 slot, the 64 record bytes, 5 x i32 ref, i32 parent, i32 parent_shield */
enum { ITEM_BYTES = 4 + PC_STORE_REC + 7 * 4, HEAD_BYTES = 4 + 4 + 4 + 8 + PC_BIGBAG_CATEGORIES * 4 };

static unsigned char* put(unsigned char* o, unsigned long long v, int n)
{
    int i;
    for (i = 0; i < n; ++i)
        *o++ = (unsigned char)(v >> (8 * i));
    return o;
}

static unsigned long long get(const unsigned char* p, int n)
{
    unsigned long long v = 0;
    int i;
    for (i = 0; i < n; ++i)
        v |= (unsigned long long)p[i] << (8 * i);
    return v;
}

int pc_bigbag_write(const char* path, const pc_bigbag* b)
{
    static unsigned char buf[HEAD_BYTES + PC_BIGBAG_CATEGORIES * PC_BIGBAG_MAX * ITEM_BYTES];
    unsigned char* o = buf;
    char tmp[1100];
    FILE* f;
    int c, k, i, ok;

    memcpy(o, "RBAG", 4), o += 4;
    o = put(o, PC_BIGBAG_VERSION, 4);
    o = put(o, (unsigned)b->in_store, 4);
    o = put(o, b->save_digest, 8);
    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c)
        o = put(o, (unsigned)b->count[c], 4);
    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c) {
        for (k = 0; k < b->count[c]; ++k) {
            const pc_store_item* it = &b->item[c][k];
            o = put(o, (unsigned)b->slot[c][k], 4);
            memcpy(o, it->rec, PC_STORE_REC), o += PC_STORE_REC;
            for (i = 0; i < 5; ++i)
                o = put(o, (unsigned)it->ref[i], 4);
            o = put(o, (unsigned)it->parent, 4);
            o = put(o, (unsigned)it->parent_shield, 4);
        }
    }
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    f = fopen(tmp, "wb");
    if (!f)
        return 0;
    ok = fwrite(buf, 1, (size_t)(o - buf), f) == (size_t)(o - buf);
    ok = fclose(f) == 0 && ok;
    if (ok)
        ok = pc_replace_file(tmp, path) == 0;
    else
        remove(tmp);
    return ok;
}

int pc_bigbag_read(const char* path, pc_bigbag* b)
{
    static unsigned char buf[HEAD_BYTES + PC_BIGBAG_CATEGORIES * PC_BIGBAG_MAX * ITEM_BYTES + 1];
    static pc_bigbag in;
    FILE* f = fopen(path, "rb");
    const unsigned char* p = buf;
    size_t len, need = HEAD_BYTES;
    int c, k, i;

    if (!f)
        return 0;
    len = fread(buf, 1, sizeof buf, f);
    fclose(f);
    if (len < HEAD_BYTES || memcmp(buf, "RBAG", 4) != 0 || get(buf + 4, 4) != PC_BIGBAG_VERSION)
        return -1;
    memset(&in, 0, sizeof in);
    in.in_store = (int)get(buf + 8, 4);
    in.save_digest = get(buf + 12, 8);
    p = buf + 20;
    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c, p += 4) {
        unsigned n = (unsigned)get(p, 4);
        if (n > PC_BIGBAG_MAX)
            return -1;
        in.count[c] = (int)n;
        need += n * ITEM_BYTES;
    }
    if (len != need)
        return -1;
    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c) {
        for (k = 0; k < in.count[c]; ++k) {
            pc_store_item* it = &in.item[c][k];
            in.slot[c][k] = (int)get(p, 4), p += 4;
            memcpy(it->rec, p, PC_STORE_REC), p += PC_STORE_REC;
            for (i = 0; i < 5; ++i, p += 4)
                it->ref[i] = (int)(unsigned)get(p, 4);
            it->parent = (int)(unsigned)get(p, 4), p += 4;
            it->parent_shield = (int)(unsigned)get(p, 4), p += 4;
            if (in.slot[c][k] < 0 || in.slot[c][k] >= 2 * PC_BIGBAG_MAX || it->parent < 0)
                return -1;
            for (i = 0; i < 5; ++i)
                if (it->ref[i] < 0)
                    return -1;
        }
    }
    /* every reference names an item of the file: weapon -> blade, grip, gems; shield -> gems; parts -> parents */
    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c) {
        for (k = 0; k < in.count[c]; ++k) {
            const pc_store_item* it = &in.item[c][k];
            if (c == 0 && (it->ref[0] > in.count[1] || it->ref[1] > in.count[2] || it->ref[2] > in.count[5]
                              || it->ref[3] > in.count[5] || it->ref[4] > in.count[5]))
                return -1;
            if (c == 3 && (it->ref[0] > in.count[5] || it->ref[1] > in.count[5] || it->ref[2] > in.count[5]))
                return -1;
            if ((c == 1 || c == 2) && it->parent > in.count[0])
                return -1;
            /* nothing else: armor has no references, blades and grips no gems, only gems a shield parent */
            for (i = c == 0 ? 5 : c == 3 ? 3 : 0; i < 5; ++i)
                if (it->ref[i])
                    return -1;
            if ((c == 0 || c == 3 || c == 4) && it->parent)
                return -1;
            if (c != 5 && it->parent_shield)
                return -1;
            if (c == 5 && it->parent > in.count[it->parent_shield ? 3 : 0])
                return -1;
        }
    }
    *b = in;
    return 1;
}
