/* A photo render borrows the renderer as well as the game. The latter is held
 * at M, but its displayed image can be M-1 (or an interpolated image). Keep the
 * actual targets AND the recordings/native lists that describe their camera,
 * projection, depth and palettes. Regenerating M cannot restore this picture. */
extern int render_photo_mark(void);
extern void render_photo_restore(void);
extern void render_photo_drop(void);

#include "photo_effects.h"

typedef struct {
    photo_effect_submission submission;
    /* A marker can fall inside a pending triangle batch. Keep both the
     * operation and the vertex cursor without breaking up live batches. */
    int op, vertex, end_op, end_vertex;
} photo_effect_record;

void pc_hw_photo_effect_now(const photo_effect_submission* submission, const void* data)
{
    weather_primitive = submission->item.kind == PC_ITEM_WEATHER;
    recording* rec = recording_now();
    if (rec->photo_effect_incomplete)
        return;
    size_t payload = (size_t)submission->state_bytes + submission->table_bytes;
    size_t needed = rec->photo_effect_bytes + sizeof(photo_effect_record) + payload;
    if (needed > rec->photo_effect_capacity) {
        size_t capacity = rec->photo_effect_capacity ? rec->photo_effect_capacity * 2 : 4096;
        if (capacity < needed)
            capacity = needed;
        unsigned char* grown = realloc(rec->photo_effects, capacity);
        if (!grown) {
            rec->photo_effect_incomplete = 1;
            return;
        }
        rec->photo_effects = grown;
        rec->photo_effect_capacity = capacity;
    }
    photo_effect_record marker = { .submission = *submission, .op = rec->op_count,
        .vertex = rec->vertex_count + batch_count };
    rec->photo_effect_open = rec->photo_effect_bytes + 1;
    unsigned char* dst = rec->photo_effects + rec->photo_effect_bytes;
    memcpy(dst, &marker, sizeof marker);
    memcpy(dst + sizeof marker, data, payload);
    rec->photo_effect_bytes = needed;
}

void pc_hw_photo_effect_end_now(void)
{
    weather_primitive = 0;
    recording* rec = recording_now();
    if (!rec->photo_effect_open)
        return;
    unsigned char* src = rec->photo_effects + rec->photo_effect_open - 1;
    photo_effect_record marker;
    memcpy(&marker, src, sizeof marker);
    marker.end_op = rec->op_count;
    marker.end_vertex = rec->vertex_count + batch_count;
    memcpy(src, &marker, sizeof marker);
    rec->photo_effect_open = 0;
}

typedef struct {
    GLuint fbo, color, normal, albedo, shade, depth;
} photo_target;
static photo_target photo_gl[2], photo_gl_depth[2];
static struct {
    recording frames[3];
    int index, newest, previous, display[4], shown[4], replayed;
    unsigned arrival[3], serial;
    int scene_frame, scene_previous;
    float scene_fraction;
    photo_scene_draw* scene_draws;
    int scene_draw_count, scene_complete;
    float blend, r[3][3], t[3], h, ofx, ofy, fade, fade_rect[4];
    int menu_model, redraw, redraw_origin[2];
    overlay_triangle* overlay; /* overlay_count held triangles, copied */
    int overlay_count;
    uint64_t overlay_cells[32];
    uint32_t stale_cells[16], placed_cells[16];
    uint16_t stale_rows[16][32];
    int occlusion_on, occlusion_rect[4], surface_valid;
    int scale_x, scale_y, vulkan;
    render_camera view;
    int view_valid;
} *photo_picture;

/* The projection and recorded operations must come from the same picture.
 * A live double-buffered picture can show A while the game just drew B.
 * An interpolated picture shows B's operations and palettes at its latched
 * fraction from A. The screenshot targets do not identify these records. */
static void photo_select_displayed_recording(void)
{
    uint32_t room;
    int replayed = presenting_replay;
    const recording* shown = presenting_replay ? &recordings[newest] : shown_recording(&replayed, &room);
    photo_picture->scene_frame = shown ? (int)(shown - recordings) : -1;
    photo_picture->scene_previous = replayed ? previous : photo_picture->scene_frame;
    photo_picture->scene_fraction = replayed ? present_blend : 1.0f;
}

static int photo_cursor_before(photo_draw_cursor a, photo_draw_cursor b)
{
    return a.op < b.op || (a.op == b.op && a.vertex < b.vertex);
}

static int photo_copy_draw_sequence(void)
{
    const int slot = photo_picture->scene_frame;
    if (slot < 0)
        return 0;
    const recording* frame = &photo_picture->frames[slot];
    if (frame->overflow || frame->photo_effect_incomplete || frame->photo_effect_open)
        return 0;
    /* Each typed operation can split a span into two. Bound by the bytes
     * already owned by the recording before accounting for payload sizes. */
    size_t capacity = 1 + 2 * (frame->photo_effect_bytes / sizeof(photo_effect_record));
    photo_picture->scene_draws = calloc(capacity, sizeof *photo_picture->scene_draws);
    if (!photo_picture->scene_draws)
        return 0;
    photo_scene_draw* draws = photo_picture->scene_draws;
    int used = 0;
    photo_draw_cursor cursor = {0, 0};
    const photo_draw_cursor end = {frame->op_count, frame->vertex_count};
    for (size_t offset = 0; offset < frame->photo_effect_bytes;) {
        photo_effect_record marker;
        size_t remaining = frame->photo_effect_bytes - offset;
        if (remaining < sizeof marker)
            return 0;
        memcpy(&marker, frame->photo_effects + offset, sizeof marker);
        size_t bytes = (size_t)marker.submission.state_bytes + marker.submission.table_bytes;
        if (bytes > remaining - sizeof marker)
            return 0;
        photo_draw_cursor first = {marker.op, marker.vertex};
        photo_draw_cursor next = {marker.end_op, marker.end_vertex};
        if (photo_cursor_before(first, cursor) || photo_cursor_before(next, first)
            || photo_cursor_before(end, next) || first.vertex < cursor.vertex
            || next.vertex < first.vertex || next.vertex > end.vertex)
            return 0;
        if (photo_cursor_before(cursor, first))
            draws[used++] = (photo_scene_draw){ cursor, first, SIZE_MAX };
        draws[used++] = (photo_scene_draw){ first, next, offset };
        cursor = next;
        offset += sizeof marker + bytes;
    }
    if (photo_cursor_before(cursor, end))
        draws[used++] = (photo_scene_draw){ cursor, end, SIZE_MAX };
    photo_picture->scene_draw_count = used;
    return 1;
}

int pc_hw_photo_scene_draw_now(int index, photo_scene_draw* draw)
{
    if (!photo_picture || !photo_picture->scene_complete || index < 0 || index >= photo_picture->scene_draw_count)
        return 0;
    *draw = photo_picture->scene_draws[index];
    return 1;
}

int pc_hw_photo_scene_state_now(photo_scene_state* state)
{
    if (!photo_picture || photo_picture->scene_frame < 0)
        return 0;
    const recording* frame = &photo_picture->frames[photo_picture->scene_frame];
    const recording* previous_frame = &photo_picture->frames[photo_picture->scene_previous];
    *state = (photo_scene_state){ .frame = frame->seq, .previous = previous_frame->seq,
        .fraction = photo_picture->scene_fraction, .operations = frame->op_count,
        .effect_bytes = frame->photo_effect_bytes, .draws = photo_picture->scene_draw_count,
        .complete = photo_picture->scene_complete };
    memcpy(state->rect, photo_picture->shown, sizeof state->rect);
    return 1;
}

static int photo_copy_recordings(void)
{
    for (int i = 0; i < 3; ++i) {
        const recording* src = &recordings[i];
        recording* dst = &photo_picture->frames[i];
        size_t bytes = (size_t)src->op_count * sizeof *src->ops;
        recorded_op* ops = bytes ? malloc(bytes) : NULL;
        if (bytes && !ops)
            return 0;
        if (bytes)
            memcpy(ops, src->ops, bytes);
        unsigned char* effects = src->photo_effect_bytes ? malloc(src->photo_effect_bytes) : NULL;
        if (src->photo_effect_bytes && !effects) {
            free(ops);
            return 0;
        }
        if (effects)
            memcpy(effects, src->photo_effects, src->photo_effect_bytes);
        memcpy(dst, src, sizeof *dst);
        dst->photo_effects = effects;
        dst->photo_effect_capacity = src->photo_effect_bytes;
        dst->ops = ops;
        dst->op_capacity = src->op_count;
        dst->observed = (recorded_image_store){ 0 };
    }
    return 1;
}

static void photo_gl_copy(GLuint from, GLuint to, int colors)
{
    int w = 1024 * pc_hw_scale_x, h = 512 * pc_hw_scale;
    gl_Disable(GL_SCISSOR_TEST);
    gl_BindFramebuffer(GL_READ_FRAMEBUFFER, from);
    gl_BindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
    for (int i = 0; i < colors; ++i) {
        gl_ReadBuffer(all_buffers[i]);
        gl_DrawBuffers(1, &all_buffers[i]);
        gl_BlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    gl_BlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    if (colors) {
        gl_ReadBuffer(GL_COLOR_ATTACHMENT0);
        gl_BindFramebuffer(GL_FRAMEBUFFER, to);
        gl_DrawBuffers(4, all_buffers);
    }
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
}
/* Cheap request-time work: retain the selected target and its view until
 * the host poll can allocate/copy outside a budgeted Lua callback. */
int pc_hw_photo_prepare_now(void)
{ PC_HW_METER(photo_prepare);
    render_camera view = {0};
    if (!pc_hw_active || photo_picture)
        return 0;
    int valid = pc_scene_camera_get(view.rotation, view.translation, &view.h, &view.ofx, &view.ofy);
    photo_restored_camera = view;
    photo_restored_camera_valid = valid;
    photo_preparing = 1;
    return 1;
}
void pc_hw_photo_drop_now(void)
{ PC_HW_METER(photo_drop);
    photo_preparing = 0;
#ifdef ROOD_VULKAN
    if (photo_picture && photo_picture->vulkan)
        pc_vk_hw_photo_drop();
    else
#endif
    if (photo_picture) {
        for (int i = 0; i < 2; ++i) {
            photo_target* p = &photo_gl[i];
            GLuint textures[] = { p->color, p->normal, p->albedo, p->shade, p->depth };
            gl_DeleteTextures(5, textures);
            gl_DeleteFramebuffers(1, &p->fbo);
            gl_DeleteTextures(1, &photo_gl_depth[i].depth);
            gl_DeleteFramebuffers(1, &photo_gl_depth[i].fbo);
        }
        memset(photo_gl, 0, sizeof photo_gl);
        memset(photo_gl_depth, 0, sizeof photo_gl_depth);
    }
    if (photo_picture) {
        for (int i = 0; i < 3; ++i) {
            free(photo_picture->frames[i].ops);
            free(photo_picture->frames[i].photo_effects);
            release_recorded_images(&photo_picture->frames[i].observed);
        }
        free(photo_picture->overlay);
        free(photo_picture->scene_draws);
    }
    free(photo_picture);
    photo_picture = NULL;
    render_photo_drop();
}
int pc_hw_photo_mark_now(void)
{ PC_HW_METER(photo_mark);
    if (photo_picture) {
#ifdef ROOD_VULKAN
        if (photo_picture->vulkan != !!pc_vk_on())
            return 0;
#endif
        /* The picture kept is the one the hold began on, made at the scale that was then: a change of the scale since (the studio asks for its own while it holds)
         * leaves it as it is, and the restore wants that scale back (the studio gives it back when it is left). */
        return pc_hw_active;
    }
    if (!pc_hw_active)
        return 0;
    flush();
    ms_end();
    photo_picture = calloc(1, sizeof *photo_picture);
    if (!photo_picture)
        return 0;
    photo_picture->scale_x = pc_hw_scale_x, photo_picture->scale_y = pc_hw_scale;
    photo_picture->view_valid = pc_scene_camera_get(photo_picture->view.rotation,
        photo_picture->view.translation, &photo_picture->view.h,
        &photo_picture->view.ofx, &photo_picture->view.ofy);
#ifdef ROOD_VULKAN
    photo_picture->vulkan = pc_vk_on();
    if (photo_picture->vulkan) {
        if (!pc_vk_hw_photo_mark()) {
            pc_hw_photo_drop();
            return 0;
        }
    } else
#endif
    {
        while (gl_GetError() != GL_NO_ERROR) {}
        for (int i = 0; i < 2; ++i) {
            photo_target* p = &photo_gl[i];
            make_target(&p->color, &p->fbo);
            make_depth(p->fbo, &p->depth);
            make_gbuffer(p->fbo, &p->normal, &p->albedo, &p->shade);
            if (gl_CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                pc_hw_photo_drop();
                return 0;
            }
            gl_GenFramebuffers(1, &photo_gl_depth[i].fbo);
            make_depth(photo_gl_depth[i].fbo, &photo_gl_depth[i].depth);
            gl_DrawBuffer(GL_NONE);
            gl_ReadBuffer(GL_NONE);
            if (gl_CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                pc_hw_photo_drop();
                return 0;
            }
            photo_gl_copy(i ? replay.fbo : target_fbo, p->fbo, 4);
            photo_gl_copy(i ? before_fbo : room_depth_fbo, photo_gl_depth[i].fbo, 0);
        }
    }
    photo_select_displayed_recording();
    if (!photo_copy_recordings() || !render_photo_mark()
        || (!photo_picture->vulkan && gl_GetError() != GL_NO_ERROR)) {
        pc_hw_photo_drop();
        return 0;
    }
    photo_picture->scene_complete = photo_copy_draw_sequence();
#define KEEP(field, value) photo_picture->field = value
#define COPY(field, value) memcpy(photo_picture->field, value, sizeof photo_picture->field)
    KEEP(index, recording_index); KEEP(newest, newest); KEEP(previous, previous);
    COPY(arrival, arrival); COPY(display, display_rect); COPY(shown, shown_rect);
    KEEP(serial, frame_serial); KEEP(replayed, presenting_replay); KEEP(blend, present_blend);
    COPY(r, replay_r); COPY(t, replay_t); KEEP(h, replay_h); KEEP(ofx, replay_ofx); KEEP(ofy, replay_ofy);
    KEEP(fade, present_fade); COPY(fade_rect, present_fade_rect); KEEP(menu_model, present_menu_model);
    KEEP(redraw, redraw_shown); COPY(redraw_origin, redraw_origin);
    COPY(overlay_cells, overlay_cells); KEEP(overlay_count, overlay_count);
    photo_picture->overlay = overlay_count ? malloc((size_t)overlay_count * sizeof *overlay) : NULL;
    if (overlay_count && !photo_picture->overlay) {
        pc_hw_photo_drop();
        return 0;
    }
    if (overlay_count)
        memcpy(photo_picture->overlay, overlay, (size_t)overlay_count * sizeof *overlay);
    COPY(stale_cells, cstale.missing); COPY(placed_cells, cstale.placed); COPY(stale_rows, cstale.rows);
    KEEP(occlusion_on, occlusion_on); COPY(occlusion_rect, occlusion_rect); KEEP(surface_valid, surface_valid);
#undef COPY
#undef KEEP
    /* The borrowed render can resize and recycle its image pages. Move the
     * original pages into the checkpoint after all fallible work succeeds. */
    for (int i = 0; i < 3; ++i) {
        photo_picture->frames[i].observed = recordings[i].observed;
        recordings[i].observed = (recorded_image_store){ 0 };
    }
    photo_preparing = 0;
    return 1;
}
int pc_hw_photo_restore_now(void)
{ PC_HW_METER(photo_restore);
    if (!photo_picture || !pc_hw_active || photo_picture->scale_x != pc_hw_scale_x || photo_picture->scale_y != pc_hw_scale)
        return 0;
#ifdef ROOD_VULKAN
    if (photo_picture->vulkan != !!pc_vk_on())
        return 0;
#endif
    /* Guest VRAM has already rewound. Resync only the sampled texture before
     * restoring the full-resolution backing targets and recording history. */
    pc_hw_resync(NULL, NULL); /* (the sampled texture from the renderer's texture memory, which the rewind's resync has made the mark's) */
#ifdef ROOD_VULKAN
    if (photo_picture->vulkan) {
        if (!pc_vk_on() || !pc_vk_hw_photo_restore())
            return 0;
    } else
#endif
    {
        for (int i = 0; i < 2; ++i) {
            photo_gl_copy(photo_gl[i].fbo, i ? replay.fbo : target_fbo, 4);
            photo_gl_copy(photo_gl_depth[i].fbo, i ? before_fbo : room_depth_fbo, 0);
        }
    }
    render_photo_restore();
#define RESTORE(value, field) value = photo_picture->field
#define COPY(value, field) memcpy(value, photo_picture->field, sizeof photo_picture->field)
    for (int i = 0; i < 3; ++i) {
        free(recordings[i].ops);
        free(recordings[i].photo_effects);
        release_recorded_images(&recordings[i].observed);
    }
    COPY(recordings, frames);
    for (int i = 0; i < 3; ++i) {
        photo_picture->frames[i].ops = NULL;
        photo_picture->frames[i].photo_effects = NULL;
        photo_picture->frames[i].observed = (recorded_image_store){ 0 };
    }
    RESTORE(recording_index, index); RESTORE(newest, newest); RESTORE(previous, previous);
    COPY(arrival, arrival); COPY(display_rect, display); COPY(shown_rect, shown);
    RESTORE(frame_serial, serial); RESTORE(presenting_replay, replayed); RESTORE(present_blend, blend);
    COPY(replay_r, r); COPY(replay_t, t); RESTORE(replay_h, h); RESTORE(replay_ofx, ofx); RESTORE(replay_ofy, ofy);
    RESTORE(present_fade, fade); COPY(present_fade_rect, fade_rect); RESTORE(present_menu_model, menu_model);
    RESTORE(redraw_shown, redraw); COPY(redraw_origin, redraw_origin);
    COPY(overlay_cells, overlay_cells); RESTORE(overlay_count, overlay_count);
    if (overlay_count && overlay_reserve(overlay_count))
        memcpy(overlay, photo_picture->overlay, (size_t)overlay_count * sizeof *overlay);
    else
        overlay_count = 0, memset(overlay_cells, 0, sizeof overlay_cells);
    COPY(cstale.missing, stale_cells); COPY(cstale.placed, placed_cells); COPY(cstale.rows, stale_rows);
    RESTORE(occlusion_on, occlusion_on); COPY(occlusion_rect, occlusion_rect); RESTORE(surface_valid, surface_valid);
#undef COPY
#undef RESTORE
    /* Keep this actual presentation until a NEW game draw, not until the next
     * paused-window repaint (whose vsync may differ from the original image). */
    photo_restored_camera = photo_picture->view;
    photo_restored_camera_valid = photo_picture->view_valid;
    photo_restored = 1;
    force_replay = 1; /* discard replay memoization from the borrowed renders */
    pc_hw_photo_drop();
    return 1;
}
