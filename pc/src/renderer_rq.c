/* Requests to the renderer (renderer_rq.h). Host state: nothing here is game state. */
#include "renderer_rq.h"
#include "hw_cmd.h"
#include "renderer_frame_state.h"
#include "hw_registry.h"
#include "render_thread.h"
#include <stdlib.h>
#include <string.h>

extern int pc_vk_baked_shadows_active(void) __attribute__((weak));
extern void pc_hw_drain(void) __attribute__((weak));
extern void pc_hw_resync(const uint16_t*) __attribute__((weak));
extern int pc_hw_texmem_view(uint16_t*) __attribute__((weak));
extern int pc_hw_texmem_read(int, int, int, int, uint16_t*) __attribute__((weak));
extern int pc_hw_image_read(unsigned, int, int, int, int, uint16_t*) __attribute__((weak));
extern int pc_hw_cells_stale_outside(void) __attribute__((weak));
extern void render_stats_get(render_stats*) __attribute__((weak));
extern uint32_t render_frame_serial(void) __attribute__((weak));
extern long pc_hw_afterimages_skipped __attribute__((weak));
extern int pc_tex_resource_pairs(void) __attribute__((weak));
extern int pc_tex_resource_dropped(void) __attribute__((weak));
extern int pc_tex_resource_images(void) __attribute__((weak));
extern int pc_vk_gi_mover_entries(void) __attribute__((weak));
extern int pc_hw_restore_holding(void) __attribute__((weak));
extern void pc_hw_restore_counts(unsigned* partial, unsigned* frames) __attribute__((weak));
extern void pc_hw_tex_fills(unsigned long long* pages, unsigned long long* palettes, unsigned long long* refused, unsigned long long* forgotten) __attribute__((weak));
extern unsigned long long pc_hw_palette_reads_released(void) __attribute__((weak));
extern void pc_hw_tex_layers_peak(int* layers, int* images, int* pool) __attribute__((weak));
extern void pc_image_cells_stats(int* areas, int* room_areas, int* areas_most, int* height, unsigned long long* copied, unsigned long long* copied_bytes,
    unsigned long long* refusals, unsigned long long* differ, unsigned long long* gpu_differ) __attribute__((weak));
extern void pc_hw_tex_unresolved(unsigned long long* out) __attribute__((weak));
extern void pc_hw_recording_counts(long long* bytes, unsigned long long* events, unsigned long long* overflows,
    unsigned long long* derived) __attribute__((weak));
static void stats(pc_renderer_stats* s)
{
    memset(s, 0, sizeof *s);
    if (render_stats_get)
        render_stats_get(&s->frame);
    s->frame_serial = render_frame_serial ? render_frame_serial() : 0;
    s->afterimages_skipped = &pc_hw_afterimages_skipped ? pc_hw_afterimages_skipped : 0;
    s->gi_tex_pairs = pc_tex_resource_pairs ? pc_tex_resource_pairs() : 0;
    s->gi_tex_pairs_dropped = pc_tex_resource_dropped ? pc_tex_resource_dropped() : 0;
    s->gi_tex_images = pc_tex_resource_images ? pc_tex_resource_images() : 0;
    s->gi_mover_entries = pc_vk_gi_mover_entries ? pc_vk_gi_mover_entries() : 0;
    s->restore_held = pc_hw_restore_holding ? pc_hw_restore_holding() : 0;
    if (pc_hw_restore_counts)
        pc_hw_restore_counts(&s->restore_partial, &s->restore_frames);
    s->stale_outside = pc_hw_cells_stale_outside ? pc_hw_cells_stale_outside() : 0;
    if (pc_hw_tex_fills)
        pc_hw_tex_fills(&s->page_fills, &s->palette_fills, &s->fills_refused, &s->recordings_forgotten);
    if (pc_hw_palette_reads_released)
        s->palette_reads_released = pc_hw_palette_reads_released();
    if (pc_hw_tex_layers_peak)
        pc_hw_tex_layers_peak(&s->layers_peak, &s->image_layers_peak, &s->layer_pool);
    if (pc_image_cells_stats)
        pc_image_cells_stats(&s->cell_areas, &s->cell_room_areas, &s->cell_areas_peak, &s->cell_rows, &s->cell_copies, &s->cell_bytes, &s->cell_refused, &s->cell_differ,
            &s->cell_gpu_differ);
    if (pc_hw_tex_unresolved)
        pc_hw_tex_unresolved(s->tex_unresolved);
    if (pc_hw_recording_counts)
        pc_hw_recording_counts(&s->recording_bytes, &s->recording_array_events, &s->recording_overflows, &s->derived_openings);
}
extern void pc_hw_capture_target(int, int, int, int, pc_target_capture, pc_rq_readback*) __attribute__((weak));

void pc_rq_run(pc_rq* rq)
{
    rq->result = 0;
    switch (rq->kind) {
    case PC_RQ_CAPTURE:
        if (rq->out) {
            memset(rq->out, 0, rq->out_bytes);
            if (pc_hw_capture_target)
                pc_hw_capture_target(rq->arg[0], rq->arg[1], rq->arg[2], rq->arg[3], rq->arg[4], rq->out);
        }
        break;
    case PC_RQ_DRAIN:
        if (pc_hw_drain)
            pc_hw_drain();
        break;
    case PC_RQ_FRAME_STATE:
        if (rq->out) {
            pc_renderer_frame_state* state = rq->out;
            pc_hw_frame_state(state);
            state->baked_shadows_active = pc_vk_baked_shadows_active ? pc_vk_baked_shadows_active() : 0;
        }
        break;
    case PC_RQ_RESYNC:
        if (pc_hw_resync)
            pc_hw_resync(rq->in);
        break;
    case PC_RQ_TEXMEM_READ:
        rq->result = pc_hw_texmem_read && rq->out ? pc_hw_texmem_read(rq->arg[0], rq->arg[1], rq->arg[2], rq->arg[3], rq->out) : 0;
        break;
    case PC_RQ_TEXMEM_VIEW:
        rq->result = pc_hw_texmem_view && rq->out ? pc_hw_texmem_view(rq->out) : 0;
        break;
    case PC_RQ_IMAGE_READ:
        rq->result = pc_hw_image_read && rq->out ? pc_hw_image_read((unsigned)rq->arg[0], rq->arg[1], rq->arg[2], rq->arg[3], rq->arg[4], rq->out) : 0;
        break;
    case PC_RQ_STATS:
        if (rq->out)
            stats(rq->out), rq->result = 1;
        break;
    }
}
static void run_call(void* arg) { pc_rq_run(arg); }
static unsigned long long pc_rq_counts[16];
const unsigned long long* pc_rq_counts_get(void) { return pc_rq_counts; }
int pc_renderer_rq(pc_rq* rq)
{
    ++pc_rq_counts[(unsigned)rq->kind & 15];
    pc_hwc_flush(); /* (every record and frame posted before it is applied first) */
    pc_rt_call(run_call, rq); /* on the renderer's thread when it is on, else here */
    return rq->result;
}
void pc_rq_readback_free(pc_rq_readback* reply)
{
    for (int i = 0; i < reply->count; i++)
        free(reply->rect[i].pixels);
    reply->count = 0;
}
