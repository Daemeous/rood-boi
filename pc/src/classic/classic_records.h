/* The classic look's records (B12): what a draw puts on the screen, one record a primitive, in the order the GPU takes them, with the
 * draw state it is drawn with (a draw mode or a texture window that does not change is no record). rood.classic's draw of an element and
 * the game's own drawing of it are compared as records: kind, corners, texels, colours, page and palette, size, the state's value and the
 * anchor, each a named field. A draw item gives its records from its fields, while it lives; a transfer (an upload, a read) is one.
 * Pure C: probed on synthetic lists (pc/tests/classic_parity_probe.c). */
#ifndef PC_CLASSIC_RECORDS_H
#define PC_CLASSIC_RECORDS_H
#include "classic_parity.h" /* pc_classic_list */
#include "../draw_items.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    PC_CLASSIC_REC_NONE,
    PC_CLASSIC_REC_MODE,        /* the draw mode set (value: its bits) */
    PC_CLASSIC_REC_WINDOW,      /* the texture window set (value: its box, tex_window.h) */
    PC_CLASSIC_REC_AREA_LOW,    /* the draw area's top left (x[0], y[0]) */
    PC_CLASSIC_REC_AREA_HIGH,   /* its bottom right */
    PC_CLASSIC_REC_OFFSET,      /* the drawing offset */
    PC_CLASSIC_REC_MASK,        /* the mask bits (value) */
    PC_CLASSIC_REC_CACHE,       /* the texture cache cleared */
    PC_CLASSIC_REC_COPY,        /* a copy inside VRAM: from (x[0], y[0]) to (x[1], y[1]), w x h */
    PC_CLASSIC_REC_POLY,        /* a polygon of verts corners */
    PC_CLASSIC_REC_LINE,        /* a line of two points */
    PC_CLASSIC_REC_RECT,        /* a tile or a sprite (textured), w x h */
    PC_CLASSIC_REC_UPLOAD,      /* an upload: its rectangle, value the hash of its pixels */
    PC_CLASSIC_REC_READ,        /* a read: its rectangle */
    PC_CLASSIC_RECS
};
enum { PC_CLASSIC_REC_SEMI = 1, PC_CLASSIC_REC_RAW = 2, PC_CLASSIC_REC_SHADED = 4, PC_CLASSIC_REC_TEXTURED = 8 };

typedef struct {
    unsigned char prim, verts, flags;
    signed char anchor;
    unsigned short at;          /* where in its capture (diagnostics, not compared) */
    unsigned short clut, page;  /* a textured primitive's palette and (a polygon's) page */
    unsigned short w, h;
    short x[4], y[4];
    unsigned char u[4], v[4];
    unsigned rgb[4];            /* 0xBBGGRR per corner (one for a flat primitive; none for an unmodulated texture) */
    unsigned value;
    int item1;                  /* 1 + the draw item it is of when its placement gives the anchor where the frame ends, else 0 (not compared) */
} pc_classic_record;

/* A list being made: the records, the draw state the GPU holds after them (-1: none set yet), and what the next ones are stamped with. */
struct pc_classic_list {
    pc_classic_record* out;
    int n, max, lost;           /* lost: how many did not fit (a list that lost any equals no other: classic_parity.c) */
    long long mode, window;     /* (not long: the game units that make a list are built with 8 bytes for it, the host units that fill one have Windows' 4) */
    signed char anchor;
    unsigned short at;
    int item1;
};
static inline pc_classic_list pc_classic_list_of(pc_classic_record* out, int max)
{
    pc_classic_list list = { out, 0, max, 0, -1, -1, 0, 0, 0 };
    return list;
}

enum {
    PC_CLASSIC_REC_FIELD_COUNT, /* the number of records */
    PC_CLASSIC_REC_FIELD_PRIM,  /* the kind and its corners */
    PC_CLASSIC_REC_FIELD_FLAGS,
    PC_CLASSIC_REC_FIELD_COLOUR,
    PC_CLASSIC_REC_FIELD_XY,
    PC_CLASSIC_REC_FIELD_UV,
    PC_CLASSIC_REC_FIELD_CLUT,
    PC_CLASSIC_REC_FIELD_PAGE,
    PC_CLASSIC_REC_FIELD_WH,
    PC_CLASSIC_REC_FIELD_VALUE,
    PC_CLASSIC_REC_FIELD_ANCHOR,
    PC_CLASSIC_REC_FIELDS
};
const char* pc_classic_record_field_name(int field);
const char* pc_classic_record_prim_name(int prim);

/* The records of one item (draw_items.h) added to the list, after the draw state it holds. */
void pc_classic_item_records(const pc_item* it, pc_classic_list* list);
/* A transfer's record: an upload's (value: the hash of its pixels), a read's. */
void pc_classic_upload_record(pc_classic_list* list, int x, int y, int w, int h, const void* pixels);
void pc_classic_read_record(pc_classic_list* list, int x, int y, int w, int h);

typedef struct {
    int index;        /* the first differing record; -1 none */
    int field;        /* PC_CLASSIC_REC_FIELD_* */
    unsigned fields;  /* every field that differs anywhere (a bit each) */
} pc_classic_record_diff;
/* 0 when the two lists are the same, else 1 and the first difference. */
int pc_classic_record_compare(const pc_classic_record* game, int game_count, const pc_classic_record* lua, int lua_count,
    pc_classic_record_diff* diff);
/* JSON of records: [{"prim":"rect","flags":["textured"],"xy":[[x,y]],...}]; the length written (at most size - 1). */
int pc_classic_records_json(const pc_classic_record* r, int count, char* out, int size);

#ifdef __cplusplus
}
#endif
#endif
