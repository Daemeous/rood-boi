/* The image table (image_table.h): the owners of the texture space's rectangles, by name. */
#include "image_table.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Host state, not the game's (a host unit, not a state unit: a snapshot or rewind leaves it alone). Names are copied: a name from the engine
 * library would not outlive a reload. */
enum { IMAGE_MAX = 2048, PENDING_MAX = 256, UNNAMED_LOG = 16, NAME_MAX = 40 };

typedef struct {
    int x, y, w, h;
    unsigned long long id;
    unsigned writes, copies, over, frame;
    unsigned epoch; /* the counters' epoch it was last written in */
    pc_image_kind kind;
    char name[NAME_MAX]; /* "": none */
} image;

typedef struct {
    int x, y, w, h;
    unsigned long long id;
    pc_image_kind kind;
    char name[NAME_MAX]; /* "": taken */
} pending;

static struct {
    image images[IMAGE_MAX];
    int count;
    pending pend[PENDING_MAX];
    unsigned pend_head;
    struct { int x, y, w, h; unsigned frame; } unnamed_log[UNNAMED_LOG];
    pc_image_table_stats stats;
    unsigned epoch; /* moves when the RPC resets the counters */
} table;
/* engine_host.c's reload scan reads the host's writable data for words that address the old engine library: the table holds names and
 * numbers, never a pointer (a name's characters can form an integer in the library's range). */
int pc_image_table_holds(const void* p) { return (const char*)p >= (const char*)&table && (const char*)p < (const char*)(&table + 1); }

unsigned long long pc_image_content_id(const void* payload, size_t bytes)
{
    unsigned long long id = 1469598103934665603ull;
    for (size_t i = 0; payload && i < bytes; i++)
        id = (id ^ ((const unsigned char*)payload)[i]) * 1099511628211ull;
    return id;
}

void pc_image_name(int x, int y, int w, int h, const void* words, pc_image_kind kind, const char* name)
{
    if (w <= 0 || h <= 0 || !name)
        return;
    pending* p = &table.pend[table.pend_head++ % PENDING_MAX];
    p->x = x, p->y = y, p->w = w, p->h = h, p->kind = kind;
    snprintf(p->name, sizeof p->name, "%s", name);
    p->id = pc_image_content_id(words, (size_t)w * (size_t)h * 2);
}

static int covers(int x, int y, int w, int h, const image* e) { return e->x >= x && e->y >= y && e->x + e->w <= x + w && e->y + e->h <= y + h; }
static int meets(int x, int y, int w, int h, const image* e) { return e->x < x + w && x < e->x + e->w && e->y < y + h && y < e->y + e->h; }

/* What a write or a fill covers whole goes; what it covers in part counts one partial overwrite. */
static void overwrite(int x, int y, int w, int h)
{
    int kept = 0;
    for (int i = 0; i < table.count; i++) {
        image* e = &table.images[i];
        if (covers(x, y, w, h, e))
            continue;
        if (meets(x, y, w, h, e))
            ++e->over;
        table.images[kept++] = *e;
    }
    table.count = kept;
}

void pc_image_table_write(int x, int y, int w, int h, const void* words, unsigned frame)
{
    if (w <= 0 || h <= 0)
        return;
    unsigned long long id = pc_image_content_id(words, (size_t)w * (size_t)h * 2);
    pending* named = NULL;
    for (unsigned k = 0; k < PENDING_MAX && k < table.pend_head; k++) { /* (the newest name first: a rectangle named again names its next write) */
        pending* p = &table.pend[(table.pend_head - 1 - k) % PENDING_MAX];
        if (p->name[0] && p->x == x && p->y == y && p->w == w && p->h == h && p->id == id) {
            named = p;
            break;
        }
    }
    ++table.stats.writes;
    if (named)
        ++table.stats.named;
    else {
        int at = (int)(table.stats.unnamed++ % UNNAMED_LOG);
        table.unnamed_log[at].x = x, table.unnamed_log[at].y = y, table.unnamed_log[at].w = w, table.unnamed_log[at].h = h;
        table.unnamed_log[at].frame = frame;
    }
    image* e = NULL;
    for (int i = 0; i < table.count && !e; i++)
        if (table.images[i].x == x && table.images[i].y == y && table.images[i].w == w && table.images[i].h == h)
            e = &table.images[i]; /* (the same place written again: the same image, a new version) */
    if (!e) {
        overwrite(x, y, w, h);
        if (table.count == IMAGE_MAX)
            ++table.stats.dropped;
        else {
            e = &table.images[table.count++];
            memset(e, 0, sizeof *e);
            e->x = x, e->y = y, e->w = w, e->h = h;
        }
    }
    if (e) {
        e->id = id, e->frame = frame, e->epoch = table.epoch, ++e->writes;
        e->kind = named ? named->kind : 0;
        snprintf(e->name, sizeof e->name, "%s", named ? named->name : "");
    }
    if (named)
        named->name[0] = 0; /* (taken) */
}

void pc_image_table_fill(int x, int y, int w, int h)
{
    ++table.stats.fills;
    if (w > 0 && h > 0)
        overwrite(x, y, w, h);
}

void pc_image_table_copy(int sx, int sy, int x, int y, int w, int h)
{
    (void)sx, (void)sy;
    ++table.stats.copies;
    int owned = 0;
    for (int i = 0; i < table.count; i++)
        if (meets(x, y, w, h, &table.images[i]))
            ++table.images[i].copies, owned = 1;
    if (!owned)
        ++table.stats.unowned_copies;
}

const char* pc_image_owner_at(int x, int y, pc_image_kind* kind)
{
    const image* best = NULL;
    for (int i = 0; i < table.count; i++) {
        const image* e = &table.images[i];
        if (x >= e->x && x < e->x + e->w && y >= e->y && y < e->y + e->h && (!best || e->frame >= best->frame))
            best = e;
    }
    if (kind)
        *kind = best ? best->kind : 0;
    return best && best->name[0] ? best->name : NULL;
}

void pc_image_table_stats_get(pc_image_table_stats* out)
{
    *out = table.stats;
    out->images = (unsigned)table.count;
}

void pc_image_table_reset(void)
{
    memset(&table, 0, sizeof table);
}

static const char* kind_name(pc_image_kind kind)
{
    return kind == PC_IMAGE_TEXTURE ? "texture" : kind == PC_IMAGE_PALETTE ? "palette" : kind == PC_IMAGE_PICTURE ? "picture" : "";
}

int pc_image_table_json(char* out, int size, int reset)
{
    pc_image_table_stats s;
    pc_image_table_stats_get(&s);
    int n = snprintf(out, (size_t)size, "{\"images\":%u,\"writes\":%u,\"named\":%u,\"unnamed\":%u,\"dropped\":%u,\"fills\":%u,\"copies\":%u,\"unowned_copies\":%u,\"list\":[",
        s.images, s.writes, s.named, s.unnamed, s.dropped, s.fills, s.copies, s.unowned_copies);
    for (int i = 0; i < table.count && n + 240 < size; i++) {
        const image* e = &table.images[i];
        n += snprintf(out + n, (size_t)(size - n), "%s{\"name\":\"%s\",\"kind\":\"%s\",\"rect\":[%d,%d,%d,%d],\"id\":\"%016llx\",\"writes\":%u,\"copies\":%u,\"over\":%u,\"frame\":%u,\"fresh\":%s}",
            i ? "," : "", e->name, kind_name(e->kind), e->x, e->y, e->w, e->h, e->id, e->writes, e->copies, e->over, e->frame, e->epoch == table.epoch ? "true" : "false");
    }
    n += snprintf(out + n, (size_t)(size - n), "],\"unnamed_last\":[");
    unsigned logged = s.unnamed < UNNAMED_LOG ? s.unnamed : UNNAMED_LOG;
    for (unsigned k = 0; k < logged && n + 80 < size; k++) {
        int at = (int)((s.unnamed - logged + k) % UNNAMED_LOG);
        n += snprintf(out + n, (size_t)(size - n), "%s{\"rect\":[%d,%d,%d,%d],\"frame\":%u}", k ? "," : "", table.unnamed_log[at].x, table.unnamed_log[at].y,
            table.unnamed_log[at].w, table.unnamed_log[at].h, table.unnamed_log[at].frame);
    }
    n += snprintf(out + n, (size_t)(size - n), "]}");
    if (reset) { /* (the counters start again; the images stay, marked fresh again when they are written) */
        memset(&table.stats, 0, sizeof table.stats);
        memset(table.unnamed_log, 0, sizeof table.unnamed_log);
        ++table.epoch;
    }
    return n;
}

/* The oracle's digest of the texture memory (snapshot.c), by name: each image's place (images.h, pc_image_home_at) hashed under its name, then
 * the rest of the space that no image's place covers ("unnamed"); the cells a primitive drew in or a frame read brought are left out of both
 * (FNV-1a). Every word the space holds outside those cells is in the digest once at least: an image's own place, or the rest. */
extern int pc_image_home_at(int i, const char** name, int* x, int* y, int* w, int* h) __attribute__((weak)); /* (boot_sdk.c: not in the studio) */
static int image_home_at(int i, const char** name, int* x, int* y, int* w, int* h)
{
    return pc_image_home_at ? pc_image_home_at(i, name, x, y, w, h) : 0;
}
/* (boot_runtime.c: the words read, less the cells a primitive drew in or a frame read brought; weak: the image table's unit test has no
 * texture memory) */
extern uint64_t pc_vram_rect_digest(int x0, int y0, int w, int h, const unsigned char* skip) __attribute__((weak));
static uint64_t fnv_text(uint64_t h, const char* s)
{
    for (; *s; s++)
        h = (h ^ (unsigned char)*s) * 1099511628211ull;
    return (h ^ 0) * 1099511628211ull;
}
static uint64_t fnv_u64(uint64_t h, uint64_t v)
{
    for (int i = 0; i < 8; i++)
        h = (h ^ (v >> (8 * i) & 0xFF)) * 1099511628211ull;
    return h;
}
/* The unnamed rest. The words the images cover are taken from the image table at each hash: the images the host places come and go with
 * the rooms and the models (a mask made once would leave a released image's words in no digest, and hash equal states apart by when the
 * first hash ran). */
static unsigned char vram_named_mask[1024 * 512 / 8]; /* (host memory, as the table: a hash leaves the saved state as it was) */
static uint64_t vram_unnamed_digest(void)
{
    const char* name;
    int ix, iy, iw, ih;
    memset(vram_named_mask, 0, sizeof vram_named_mask);
    for (int i = 0; image_home_at(i, &name, &ix, &iy, &iw, &ih); i++)
        for (int y = iy; y < iy + ih && y < 512; y++)
            for (int x = ix; x < ix + iw && x < 1024; x++)
                vram_named_mask[(y * 1024 + x) >> 3] |= (unsigned char)(1u << (x & 7));
    return pc_vram_rect_digest(0, 0, 1024, 512, vram_named_mask);
}
uint64_t pc_vram_images_digest(uint64_t h)
{
    const char* name;
    int x, y, w, hh;
    for (int i = 0; image_home_at(i, &name, &x, &y, &w, &hh); i++)
        h = fnv_u64(fnv_text(h, name), pc_vram_rect_digest(x, y, w, hh, NULL));
    return fnv_u64(fnv_text(h, "unnamed"), vram_unnamed_digest());
}
/* RPC snapshot {action: hash, images: true}: each image's digest by name and the unnamed rest's, as a JSON object. */
int pc_vram_images_json(char* out, int size)
{
    const char* name;
    int x, y, w, h, used = snprintf(out, (size_t)size, "{");
    for (int i = 0; used < size && image_home_at(i, &name, &x, &y, &w, &h); i++)
        used += snprintf(out + used, (size_t)(size - used), "\"%s\":\"%016llx\",", name,
            (unsigned long long)pc_vram_rect_digest(x, y, w, h, NULL));
    if (used < size)
        used += snprintf(out + used, (size_t)(size - used), "\"unnamed\":\"%016llx\"}",
            (unsigned long long)vram_unnamed_digest());
    return used < size ? used : -1;
}
