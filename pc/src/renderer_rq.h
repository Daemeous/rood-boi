/* Requests to the renderer (T1 R4e): what the game side asks of it and waits for. The one-way stream is the hw_cmd records; a request is
 * the other kind, with a reply. pc_renderer_rq applies every record pending first (the caller's order is the renderer's), runs the
 * request on the renderer's side (pc_rq_run) and returns once the reply is in the caller's `out`. Today it all runs on the caller; the
 * renderer thread (the overlay worker's) posts the request to its mailbox and blocks until it has run, in the order of everything posted
 * before it. The caller owns `in` and `out` and both stay valid until it returns. */
#ifndef PC_RENDERER_RQ_H
#define PC_RENDERER_RQ_H
#include <stddef.h>
#include <stdint.h>
typedef enum {
    PC_RQ_CAPTURE,      /* arg x, y, w, h, mode (2: the target's own 8-bit pixels, w * h * 4 bytes in the reply's first rectangle, nothing in the renderer changes; 3: the 16-bit pixels in the reply alone, nothing in the renderer changes; 0: the 16-bit pixels, which the renderer's texture memory takes too, as a read of the frame by the game does): the rectangle read back from the target as it is, whole and as asked (a screenshot, a checkpoint, the game's own read of the frame: pc_frame_read); no stale area is touched; out: pc_rq_readback */
    PC_RQ_DRAIN,        /* every record applied and the GPU idle (the snapshot, rewind and photo fences) */
    PC_RQ_FRAME_STATE,  /* out: pc_renderer_frame_state: the shown picture's flags, fade and emissive lists (the header fill's) */
    PC_RQ_RESYNC,       /* the renderer's state rebuilt after a restore (pc_hw_resync); in: a texture memory (a state's or a mark's, which the renderer's store is rebuilt from as cells; NULL: its own) ; in2: a state file's picture of the target (RGBA8, 1024 x 512) put over it, the cells the game's mask says were drawn in stale again, or NULL */
    PC_RQ_TEXMEM_READ,  /* arg x, y, w, h; out: w * h halfwords, the rectangle of the renderer's texture memory read from the provider's 16-bit layers (wrapping, mask bit included); result 1, or 0 with no renderer */
    PC_RQ_TEXMEM_FEED,  /* in: 1024 x 512 halfwords: the renderer's texture memory rebuilt from this image (its layers and VRAM), the target and the recordings left alone (a photo mark's restore: the target is the render's picture, which photo.cpp puts back and then resyncs the sampled copy); result 1, or 0 with no renderer */
    PC_RQ_TEXMEM_VIEW,  /* out: 1024 x 512 halfwords, the renderer's texture memory read from the texture provider's layers (mask bit included); result 1, or 0 with no renderer */
} pc_rq_kind;
typedef struct pc_rq {
    pc_rq_kind kind;
    int arg[8];
    const void* in;
    size_t in_bytes;
    const void* in2; /* a second input (a resync's picture of the target) */
    void* out;
    size_t out_bytes;
    int result;
} pc_rq;
/* What a read-back brings: the rectangles the caller asked for (the renderer never writes the game's memory). The
 * pixels are malloc'd by the renderer, rows tightly packed, and freed by pc_rq_readback_free. A call reads back at most MAX_STALE (8). */
typedef struct {
    int count;
    struct {
        int x, y, w, h;
        uint16_t* pixels;
    } rect[8];
} pc_rq_readback;
int pc_renderer_rq(pc_rq* rq);
void pc_rq_run(pc_rq* rq); /* the renderer's side: the one handler table */
/* The game side frees a reply once it has what it wanted of it (a screenshot's, a frame read's): the game keeps no image of VRAM. */
void pc_rq_readback_free(pc_rq_readback* reply);
#endif
