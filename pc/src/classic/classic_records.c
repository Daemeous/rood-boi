/* The classic look's records (classic_records.h; B12). */
#include "classic_records.h"
#include "../tex_window.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static const char* const FIELD_NAMES[PC_CLASSIC_REC_FIELDS] = { "count", "prim", "flags", "colour", "xy", "uv", "clut", "page", "wh",
    "value", "anchor" };
const char* pc_classic_record_field_name(int field)
{
    return field >= 0 && field < PC_CLASSIC_REC_FIELDS ? FIELD_NAMES[field] : "";
}
static const char* const PRIM_NAMES[PC_CLASSIC_RECS] = { "", "mode", "window", "area_low", "area_high", "offset", "mask", "cache",
    "copy", "poly", "line", "rect", "upload", "read" };
const char* pc_classic_record_prim_name(int prim)
{
    return prim >= 0 && prim < PC_CLASSIC_RECS ? PRIM_NAMES[prim] : "";
}

static pc_classic_record* add(pc_classic_list* s, int prim)
{
    static pc_classic_record spare;
    pc_classic_record* r = s->n < s->max ? &s->out[s->n++] : (++s->lost, &spare);
    memset(r, 0, sizeof *r);
    r->prim = (unsigned char)prim;
    r->anchor = s->anchor;
    r->at = s->at;
    r->item1 = s->item1;
    return r;
}
static void set_mode(pc_classic_list* s, unsigned value)
{
    value &= 0xFFFFFFu;
    if (s->mode == (long long)value)
        return;
    s->mode = (long long)value;
    add(s, PC_CLASSIC_REC_MODE)->value = value;
}
/* The window as its box (tex_window.h). */
static void set_window(pc_classic_list* s, pc_tex_window window)
{
    const unsigned value = window.box;
    if (s->window == (long long)value)
        return;
    s->window = (long long)value;
    add(s, PC_CLASSIC_REC_WINDOW)->value = value;
}
/* A textured polygon draws with its own page: the mode's page bits are its from then on. */
static void polygon_page(pc_classic_list* s, unsigned page)
{
    if (s->mode >= 0)
        s->mode = (long long)(((unsigned long long)s->mode & ~0x1FFull) | (page & 0x1FFu));
}
static int sign11(unsigned v) { return (int)(v & 0x7FFu) - (v & 0x400u ? 0x800 : 0); }

static unsigned item_rgb(const pc_item* it, int i)
{
    return (unsigned)it->rgb[i][0] | (unsigned)it->rgb[i][1] << 8 | (unsigned)it->rgb[i][2] << 16;
}
void pc_classic_item_records(const pc_item* it, pc_classic_list* s)
{
    const unsigned semi = it->flags & PC_ITEM_SEMI ? PC_CLASSIC_REC_SEMI : 0u;
    const int textured_poly = it->kind == PC_ITEM_POLY && (it->flags & PC_ITEM_TEXTURED);
    if (it->kind == PC_ITEM_NONE || it->kind == PC_ITEM_BUBBLE || it->kind == PC_ITEM_PRIM)
        return; /* (many: their readers take their own items) */
    if (pc_item_window(it))
        set_window(s, *pc_item_window(it));
    if (textured_poly && (it->flags & PC_ITEM_BEFORE))
        set_mode(s, it->before);
    else if (it->kind != PC_ITEM_AREA && it->kind != PC_ITEM_MODE_SET && it->kind != PC_ITEM_MASK && it->kind != PC_ITEM_COPY
        && it->kind != PC_ITEM_NATIVE && it->mode != PC_ITEM_INHERIT && !(it->flags & PC_ITEM_BRACKET) && !textured_poly)
        set_mode(s, it->mode);
    if (it->flags & PC_ITEM_BRACKET) /* (dither off around it: a line keeps its page) */
        set_mode(s, it->kind == PC_ITEM_LINE ? it->mode & 0x1FFu : 0u);
    pc_classic_record* r;
    switch (it->kind) {
    case PC_ITEM_MODE_SET:
        if (it->mode != PC_ITEM_INHERIT) /* (INHERIT: a texture window alone) */
            set_mode(s, it->mode);
        break;
    case PC_ITEM_NATIVE: /* (a native list's marker: no command the GPU takes) */
        break;
    case PC_ITEM_COPY:
        add(s, PC_CLASSIC_REC_CACHE);
        r = add(s, PC_CLASSIC_REC_COPY);
        r->x[0] = it->x[0], r->y[0] = it->y[0], r->x[1] = it->x[1], r->y[1] = it->y[1];
        r->w = (unsigned short)it->w, r->h = (unsigned short)it->h;
        break;
    case PC_ITEM_MASK:
        add(s, PC_CLASSIC_REC_MASK)->value = it->x[0] ? 1u : 0u;
        break;
    case PC_ITEM_AREA:
        r = add(s, PC_CLASSIC_REC_AREA_LOW);
        r->x[0] = (short)(it->x[0] & 0x3FF), r->y[0] = (short)(it->y[0] & 0x3FF);
        r = add(s, PC_CLASSIC_REC_AREA_HIGH);
        r->x[0] = (short)((it->x[0] + it->w - 1) & 0x3FF), r->y[0] = (short)((it->y[0] + it->h - 1) & 0x3FF);
        if (it->flags & PC_ITEM_OFFSET) {
            r = add(s, PC_CLASSIC_REC_OFFSET);
            r->x[0] = (short)sign11((unsigned)it->x[1]), r->y[0] = (short)sign11((unsigned)it->y[1]);
        }
        break;
    case PC_ITEM_LINE:
        r = add(s, PC_CLASSIC_REC_LINE);
        r->verts = 2, r->flags = (unsigned char)(semi | (it->flags & PC_ITEM_SHADED ? PC_CLASSIC_REC_SHADED : 0u));
        for (int i = 0; i < 2; i++)
            r->x[i] = it->x[i], r->y[i] = it->y[i];
        r->rgb[0] = item_rgb(it, 0);
        if (it->flags & PC_ITEM_SHADED)
            r->rgb[1] = item_rgb(it, 1);
        break;
    case PC_ITEM_TILE:
        r = add(s, PC_CLASSIC_REC_RECT);
        r->flags = (unsigned char)semi, r->rgb[0] = item_rgb(it, 0);
        r->x[0] = it->x[0], r->y[0] = it->y[0], r->w = (unsigned short)it->w, r->h = (unsigned short)it->h;
        break;
    case PC_ITEM_SPRITE: {
        const int raw = (it->flags & PC_ITEM_RAW) != 0;
        r = add(s, PC_CLASSIC_REC_RECT);
        r->flags = (unsigned char)(semi | PC_CLASSIC_REC_TEXTURED | (raw ? PC_CLASSIC_REC_RAW : 0u));
        r->rgb[0] = raw ? 0u : item_rgb(it, 0);
        r->x[0] = it->x[0], r->y[0] = it->y[0], r->w = (unsigned short)it->w, r->h = (unsigned short)it->h;
        r->u[0] = it->u[0], r->v[0] = it->v[0], r->clut = it->clut;
        break;
    }
    case PC_ITEM_SCREEN: /* (as the flat polygon it is) */
    case PC_ITEM_POLY: {
        const int verts = it->verts == 4 ? 4 : 3, textured = (it->flags & PC_ITEM_TEXTURED) != 0, shaded = (it->flags & PC_ITEM_SHADED) != 0;
        const int raw = (it->flags & PC_ITEM_RAW) != 0;
        r = add(s, PC_CLASSIC_REC_POLY);
        r->verts = (unsigned char)verts;
        r->flags = (unsigned char)(semi | (raw ? PC_CLASSIC_REC_RAW : 0u) | (textured ? PC_CLASSIC_REC_TEXTURED : 0u)
            | (shaded ? PC_CLASSIC_REC_SHADED : 0u));
        for (int i = 0; i < verts; i++) {
            r->x[i] = it->x[i], r->y[i] = it->y[i];
            if (i == 0 || shaded)
                r->rgb[i] = item_rgb(it, i);
            if (textured)
                r->u[i] = it->u[i], r->v[i] = it->v[i];
        }
        if (textured && raw && !shaded)
            r->rgb[0] = 0; /* (setShadeTex 1: the texture as it is) */
        if (textured) {
            r->clut = it->clut, r->page = (unsigned short)it->mode;
            polygon_page(s, it->mode);
        }
        break;
    }
    }
    if (it->flags & PC_ITEM_BRACKET)
        set_mode(s, 0x200u);
    if (it->flags & PC_ITEM_AFTER)
        set_mode(s, it->after);
}

static unsigned pixels_hash(const void* pixels, int w, int h)
{
    const unsigned char* b = pixels;
    unsigned hash = 2166136261u;
    for (long i = 0, n = pixels && w > 0 && h > 0 ? (long)w * h * 2 : 0; i < n; i++)
        hash = (hash ^ b[i]) * 16777619u;
    return hash;
}
static pc_classic_record* transfer(pc_classic_list* s, int prim, int x, int y, int w, int h)
{
    pc_classic_record* r = add(s, prim);
    r->x[0] = (short)x, r->y[0] = (short)y, r->w = (unsigned short)w, r->h = (unsigned short)h;
    return r;
}
void pc_classic_upload_record(pc_classic_list* s, int x, int y, int w, int h, const void* pixels)
{
    transfer(s, PC_CLASSIC_REC_UPLOAD, x, y, w, h)->value = pixels_hash(pixels, w, h);
}
void pc_classic_read_record(pc_classic_list* s, int x, int y, int w, int h) { transfer(s, PC_CLASSIC_REC_READ, x, y, w, h); }

/* ---- compare ---- */

static int differs(const pc_classic_record* a, const pc_classic_record* b, int field)
{
    switch (field) {
    case PC_CLASSIC_REC_FIELD_PRIM: return a->prim != b->prim || a->verts != b->verts;
    case PC_CLASSIC_REC_FIELD_FLAGS: return a->flags != b->flags;
    case PC_CLASSIC_REC_FIELD_COLOUR: return memcmp(a->rgb, b->rgb, sizeof a->rgb) != 0;
    case PC_CLASSIC_REC_FIELD_XY: return memcmp(a->x, b->x, sizeof a->x) || memcmp(a->y, b->y, sizeof a->y);
    case PC_CLASSIC_REC_FIELD_UV: return memcmp(a->u, b->u, sizeof a->u) || memcmp(a->v, b->v, sizeof a->v);
    case PC_CLASSIC_REC_FIELD_CLUT: return a->clut != b->clut;
    case PC_CLASSIC_REC_FIELD_PAGE: return a->page != b->page;
    case PC_CLASSIC_REC_FIELD_WH: return a->w != b->w || a->h != b->h;
    case PC_CLASSIC_REC_FIELD_VALUE: return a->value != b->value;
    case PC_CLASSIC_REC_FIELD_ANCHOR: return a->anchor != b->anchor;
    }
    return 0;
}
int pc_classic_record_compare(const pc_classic_record* game, int game_count, const pc_classic_record* lua, int lua_count,
    pc_classic_record_diff* diff)
{
    pc_classic_record_diff d = { -1, 0, 0 };
    const int n = game_count < lua_count ? game_count : lua_count;
    for (int i = 0; i < n; i++)
        for (int f = PC_CLASSIC_REC_FIELD_PRIM; f < PC_CLASSIC_REC_FIELDS; f++)
            if (differs(&game[i], &lua[i], f)) {
                d.fields |= 1u << f;
                if (d.index < 0)
                    d.index = i, d.field = f;
            }
    if (game_count != lua_count) {
        d.fields |= 1u << PC_CLASSIC_REC_FIELD_COUNT;
        if (d.index < 0)
            d.index = n, d.field = PC_CLASSIC_REC_FIELD_COUNT;
    }
    if (diff)
        *diff = d;
    return d.index >= 0;
}

/* ---- JSON ---- */

typedef struct {
    char* out;
    int size, used;
} text;
static void put(text* t, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(text* t, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int room = t->size - t->used, n = room > 0 ? vsnprintf(t->out + t->used, (size_t)room, fmt, ap) : 0;
    va_end(ap);
    if (n > 0)
        t->used += n < room ? n : room - 1;
}
int pc_classic_records_json(const pc_classic_record* r, int count, char* out, int size)
{
    text t = { out, size, 0 };
    if (size > 0)
        out[0] = 0;
    put(&t, "[");
    for (int i = 0; i < count; i++) {
        const pc_classic_record* q = &r[i];
        const int points = q->prim == PC_CLASSIC_REC_POLY || q->prim == PC_CLASSIC_REC_LINE ? q->verts
            : q->prim == PC_CLASSIC_REC_COPY ? 2 : 1;
        put(&t, "%s{\"prim\":\"%s\",\"at\":%d,\"anchor\":%d", i ? "," : "", PRIM_NAMES[q->prim < PC_CLASSIC_RECS ? q->prim : 0], q->at,
            q->anchor);
        if (q->flags)
            put(&t, ",\"flags\":[%s%s%s%s]", q->flags & PC_CLASSIC_REC_SEMI ? "\"semi\"," : "", q->flags & PC_CLASSIC_REC_RAW ? "\"raw\"," : "",
                q->flags & PC_CLASSIC_REC_SHADED ? "\"shaded\"," : "", q->flags & PC_CLASSIC_REC_TEXTURED ? "\"textured\"" : "\"\"");
        if (q->prim >= PC_CLASSIC_REC_AREA_LOW && q->prim != PC_CLASSIC_REC_MASK && q->prim != PC_CLASSIC_REC_CACHE) {
            put(&t, ",\"xy\":[");
            for (int k = 0; k < points; k++)
                put(&t, "%s[%d,%d]", k ? "," : "", q->x[k], q->y[k]);
            put(&t, "]");
        }
        if (q->flags & PC_CLASSIC_REC_TEXTURED) {
            put(&t, ",\"uv\":[");
            for (int k = 0; k < points; k++)
                put(&t, "%s[%d,%d]", k ? "," : "", q->u[k], q->v[k]);
            put(&t, "],\"clut\":%u", q->clut);
            if (q->prim == PC_CLASSIC_REC_POLY)
                put(&t, ",\"page\":%u", q->page);
        }
        if (q->prim == PC_CLASSIC_REC_POLY || q->prim == PC_CLASSIC_REC_LINE || q->prim == PC_CLASSIC_REC_RECT) {
            const int colours = q->flags & PC_CLASSIC_REC_SHADED ? points : 1;
            put(&t, ",\"colour\":[");
            for (int k = 0; k < colours; k++)
                put(&t, "%s\"#%02x%02x%02x\"", k ? "," : "", q->rgb[k] & 0xFF, q->rgb[k] >> 8 & 0xFF, q->rgb[k] >> 16 & 0xFF);
            put(&t, "]");
        }
        if (q->w || q->h)
            put(&t, ",\"wh\":[%u,%u]", q->w, q->h);
        if (q->prim == PC_CLASSIC_REC_MODE || q->prim == PC_CLASSIC_REC_WINDOW || q->prim == PC_CLASSIC_REC_MASK
            || q->prim == PC_CLASSIC_REC_UPLOAD)
            put(&t, ",\"value\":\"0x%08x\"", q->value);
        put(&t, "}");
    }
    put(&t, "]");
    return t.used;
}
