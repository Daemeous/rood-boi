#ifndef ROOD_GLYPH_WORKER_H
#define ROOD_GLYPH_WORKER_H

/* ui_text.c's glyph fields made ahead of use on a thread of their own (glyph_worker.c), so the render thread never
 * spends a frame on one it does not draw yet. The render thread posts the list of glyphs to make and takes what is
 * made; the glyph table stays the render thread's alone. The worker runs at idle priority and sleeps when its list
 * is done. What it reads (the font handles) must stay alive and unchanged until the process ends. */

typedef struct {
    const void* font;   /* the caller's font handle, read only */
    unsigned key;       /* the caller's name for the result */
    unsigned codepoint;
    int msdf;           /* ui_text_field msdf: the three-channel field too */
} pc_glyph_item;

typedef struct {
    unsigned key;
    void* made; /* the make function's result */
    double ms;  /* what making it took */
} pc_glyph_made;

/* make runs on the worker: from the item alone (no other state), the result handed back through take. drop frees a
 * result that nobody takes (a list replaced, the process ending). */
typedef void* (*pc_glyph_make_fn)(const pc_glyph_item* item, double* ms);
typedef void (*pc_glyph_drop_fn)(void* made);

/* A new list under `serial`, replacing the one being made (its results not taken yet are dropped): the worker starts
 * at its first item. The first call starts the thread. */
void pc_glyph_worker_post(const pc_glyph_item* items, int count, unsigned serial, pc_glyph_make_fn make, pc_glyph_drop_fn drop);
/* Up to `max` results made under `serial`, oldest first; how many. */
int pc_glyph_worker_take(pc_glyph_made* out, int max, unsigned serial);
/* 1 while the list posted last is not all made. */
int pc_glyph_worker_busy(void);
/* Stop and join the thread (also at exit): it finishes the glyph it is making, at most one glyph's time. */
void pc_glyph_worker_stop(void);

#endif
