/* Requests to the renderer (T1 R4e): what the game side asks of it and waits for. The one-way stream is the hw_cmd records; a request is
 * the other kind, with a reply. pc_renderer_rq applies every record pending first (the caller's order is the renderer's), runs the
 * request on the renderer's side (pc_rq_run) and returns once the reply is in the caller's `out`. Today it all runs on the caller; the
 * renderer thread (the overlay worker's) posts the request to its mailbox and blocks until it has run, in the order of everything posted
 * before it. The caller owns `in` and `out` and both stay valid until it returns. */
#ifndef PC_RENDERER_RQ_H
#define PC_RENDERER_RQ_H
#include <stddef.h>
#include <stdint.h>
#include "render.h"
typedef enum {
    PC_CAPTURE_GAME_FRAME, /* Packed 16-bit pixels, also stored in the texture provider. */
    PC_CAPTURE_DISPLAY,    /* Packed 16-bit pixels in the reply. */
} pc_target_capture;

typedef enum {
    PC_RQ_CAPTURE,      /* args x, y, w, h, pc_target_capture; out: pc_rq_readback */
    PC_RQ_DRAIN,        /* every record applied and the GPU idle (the snapshot, rewind and photo fences) */
    PC_RQ_FRAME_STATE,  /* out: pc_renderer_frame_state: the shown picture's flags, fade and emissive lists (the header fill's) */
    PC_RQ_RESYNC,       /* the renderer's state rebuilt after a restore (pc_hw_resync); in: a texture memory (a state's or a mark's, which the renderer's store is rebuilt from as cells; NULL: its own) */
    PC_RQ_TEXMEM_READ,  /* arg x, y, w, h; out: w * h halfwords, the rectangle of the renderer's texture memory read from the provider's 16-bit layers (wrapping, mask bit included); result 1, or 0 with no renderer */
    PC_RQ_TEXMEM_VIEW,  /* out: 1024 x 512 halfwords, the renderer's texture memory read from the texture provider's layers (mask bit included); result 1, or 0 with no renderer */
    PC_RQ_STATS,        /* out: pc_renderer_stats (RPC render_stats: what the renderer counts, every record before it applied) */
    PC_RQ_IMAGE_READ,   /* arg id, x, y, w, h; out: w * h halfwords, the rectangle of a host image (tex_provider.h pc_tex_image_read); result 1, or 0 with no renderer or no such image or rectangle */
} pc_rq_kind;
typedef struct pc_rq {
    pc_rq_kind kind;
    int arg[8];
    const void* in;
    size_t in_bytes;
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
/* RPC render_stats' renderer-side counts, read on the renderer's side (PC_RQ_STATS): never from the game thread while it runs. */
typedef struct {
    render_stats frame;        /* the last finished frame's (render.c render_stats_get) */
    uint32_t frame_serial;     /* render.c render_frame_serial */
    long afterimages_skipped;  /* gpu_hw.c: the game's afterimage left out of free-camera views */
    int gi_tex_pairs, gi_tex_pairs_dropped; /* gpu_hw.c: (page, palette) pairs kept as resources for the rays, refused at the cap */
    int gi_mover_entries;      /* vk_rt.inc: the movers' acceleration structures in use */
    int restore_held;          /* gpu_hw.c: the image of before a restore still kept */
    unsigned restore_partial;  /* gpu_hw.c: the frames finished since the last restore that were begun before it */
    unsigned restore_frames;   /* gpu_hw.c: the frames finished since the last restore */
    int stale_outside;         /* gpu_hw.c: stale cells meeting no frame in use */
    unsigned long long page_fills, palette_fills; /* gpu_hw.c: the GPU's copies of a page or a palette made again */
    unsigned long long palette_reads_released; /* gpu_hw.c: draws that read a palette colour its owner gave up, with no write since */
    unsigned long long fills_refused, recordings_forgotten; /* gpu_hw.c: fills with every layer or slot kept; the replay's frames let go */
    int layers_peak, image_layers_peak, layer_pool; /* gpu_hw.c pc_hw_tex_layers_peak: the page pool's layers in use at most, the host images' */
    int gi_tex_images; /* gpu_hw.c: the host images (twins) the rays' last table made current */
    int cell_areas, cell_room_areas, cell_areas_peak, cell_rows; /* image_cells.c: the key cells' areas in use (the rooms' images' of them) and at most, the image's rows */
    unsigned long long cell_copies, cell_bytes, cell_refused, cell_differ, cell_gpu_differ; /* ... the rows copied from the space and their bytes, the card's refusals */
    unsigned long long tex_unresolved[5]; /* gpu_hw.c pc_hw_tex_unresolved: what drew without its texture resources made current, by reader (UNRESOLVED_*) */
    long long recording_bytes; /* gpu_hw.c: the bytes the frame recordings' arrays hold (fitted to the frames' measured need) */
    unsigned long long recording_array_events, recording_overflows; /* their allocations, reallocations and frees; frames that lost draws */
    unsigned long long derived_openings; /* frames drawn again from the opening of the frame before (theirs lost) */
} pc_renderer_stats;
int pc_renderer_rq(pc_rq* rq);
void pc_rq_run(pc_rq* rq); /* the renderer's side: the one handler table */
/* The game side frees a reply once it has what it wanted of it (a screenshot's, a frame read's): the game keeps no image of VRAM. */
void pc_rq_readback_free(pc_rq_readback* reply);
#endif
