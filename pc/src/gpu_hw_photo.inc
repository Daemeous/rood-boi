/* A photo render borrows the renderer as well as the game. The latter is held
 * at M, but its displayed image can be M-1 (or an interpolated image). Keep the
 * actual targets AND the recordings/native lists that describe their camera,
 * projection, depth and palettes. Regenerating M cannot restore this picture. */
extern int render_photo_mark(void);
extern void render_photo_restore(void);
extern void render_photo_drop(void);
extern int render_photo_rewind_mark(void);
extern int render_photo_rewind_restore(void);
extern void render_photo_rewind_drop(void);

typedef struct {
    photo_effect_submission submission;
    /* A marker can fall inside a pending triangle batch. Keep both the
     * operation and the vertex cursor without breaking up live batches. */
    int op, vertex, end_op, end_vertex;
} photo_effect_record;

/* The pending batch's vertices the recording will hold once it is flushed: none when the flush holds it back as overlay
 * text (overlay_hold: recorded later, where it is baked) or draws it into the UI pass (never recorded). A marker counts only
 * these, so its span lies inside the recorded vertices. */
static int photo_batch_recorded(void)
{
    if (!batch_count || ui_pass_fbo)
        return 0;
    if (overlay_on && batch_blend >= BLEND_TEXT && batch_blend < BLEND_TEXT_TARGET)
        return 0;
    return batch_count;
}

void pc_hw_photo_effect_now(const photo_effect_submission* submission, const void* data)
{
    weather_primitive = submission->item.kind == PC_ITEM_WEATHER;
    photo_open_layer = submission->item.photo_layer;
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
        .vertex = rec->vertex_count + photo_batch_recorded() };
    rec->photo_effect_open = rec->photo_effect_bytes + 1;
    unsigned char* dst = rec->photo_effects + rec->photo_effect_bytes;
    memcpy(dst, &marker, sizeof marker);
    memcpy(dst + sizeof marker, data, payload);
    rec->photo_effect_bytes = needed;
}

void pc_hw_photo_effect_end_now(void)
{
    weather_primitive = 0;
    photo_open_layer = 0;
    recording* rec = recording_now();
    if (!rec->photo_effect_open)
        return;
    unsigned char* src = rec->photo_effects + rec->photo_effect_open - 1;
    photo_effect_record marker;
    memcpy(&marker, src, sizeof marker);
    marker.end_op = rec->op_count;
    marker.end_vertex = rec->vertex_count + photo_batch_recorded();
    memcpy(src, &marker, sizeof marker);
    rec->photo_effect_open = 0;
}

static void photo_close_placement(recording* rec)
{
    if (!rec->photo_placement_open)
        return;
    size_t first = rec->photo_placement_open - 1;
    photo_draw_cursor end = {rec->op_count, rec->vertex_count + batch_count};
    for (size_t i = first; i < rec->photo_placement_count; ++i)
        rec->photo_placements[i].end = end;
    rec->photo_placement_open = 0;
}

static void photo_place_opaque(recording* rec, uint32_t list)
{
    if (rec->photo_placement_incomplete || !rec->photo_placement_open)
        return;
    size_t i = rec->photo_placement_open - 1;
    if (i + 1 != rec->photo_placement_count || rec->photo_placements[i].list) {
        rec->photo_placement_incomplete = 1;
        return;
    }
    rec->photo_placements[i].list = list;
    rec->photo_placements[i].native_op = rec->op_count;
}

void pc_hw_photo_placement_now(const void* keys, int count, int first, int total)
{
    recording* rec = recording_now();
    if (rec->photo_placement_incomplete)
        return;
    if (!first) {
        photo_close_placement(rec);
        rec->photo_placement_open = rec->photo_placement_count + 1;
    }
    size_t needed = rec->photo_placement_count + count;
    if (needed > rec->photo_placement_capacity) {
        size_t capacity = rec->photo_placement_capacity * 2;
        if (capacity < needed)
            capacity = needed;
        photo_scene_placement* grown = realloc(rec->photo_placements, capacity * sizeof *grown);
        if (!grown) {
            rec->photo_placement_incomplete = 1;
            return;
        }
        rec->photo_placements = grown;
        rec->photo_placement_capacity = capacity;
    }
    const unsigned char* bytes = keys;
    photo_draw_cursor cursor = { rec->op_count, rec->vertex_count + batch_count };
    for (int i = 0; i < count; ++i) {
        int64_t key;
        memcpy(&key, bytes + i * sizeof key, sizeof key);
        rec->photo_placements[rec->photo_placement_count++] = (photo_scene_placement){
            .key = key, .cursor = cursor, .native_op = -1, .part = first + i, .parts = total };
    }
}

void pc_hw_photo_placement_end_now(void)
{
    photo_close_placement(recording_now());
}

static size_t photo_place_translucent(uint32_t list, int first, int count)
{
    recording* rec = recording_now();
    if (rec->photo_placement_incomplete || !rec->photo_placement_open)
        return rec->photo_placement_count;
    size_t start = rec->photo_placement_open - 1;
    size_t parts = rec->photo_placement_count - start;
    photo_scene_placement* placements = rec->photo_placements + start;
    if (placements[0].list || (parts > 1 && parts != (size_t)count)) {
        rec->photo_placement_incomplete = 1;
        return rec->photo_placement_count;
    }
    for (size_t i = 0; i < parts; ++i) {
        placements[i].list = list;
        placements[i].first = first + (int)i;
        placements[i].count = parts == 1 ? count : 1;
    }
    return start;
}

typedef struct {
    GLuint fbo, color, normal, albedo, shade, depth;
} photo_target;
static photo_target photo_gl[2], photo_gl_depth[2];
typedef struct {
    recording frames[3];
    int index, newest, previous, display[4], shown[4], replayed;
    unsigned arrival[3], serial;
    int scene_frame, scene_previous, scene_rect[4];
    float scene_fraction;
    photo_scene_draw* scene_draws;
    int scene_draw_count, scene_complete;
    float blend, r[3][3], t[3], h, ofx, ofy, fade, fade_rect[4];
    int world, menu_model, redraw, redraw_origin[2];
    overlay_triangle* overlay; /* overlay_count held triangles, copied */
    int overlay_count;
    uint64_t overlay_cells[32];
    uint32_t stale_cells[16], placed_cells[16];
    uint16_t stale_rows[16][32];
    int occlusion_on, occlusion_rect[4], surface_valid;
    int scale_x, scale_y, vulkan;
    render_camera view;
    int view_valid;
} photo_checkpoint;
static photo_checkpoint *photo_picture, *rewind_scene;

/* The projection and recorded operations must come from the same picture.
 * A live double-buffered picture can show A while the game just drew B.
 * An interpolated picture shows B's operations and palettes at its latched
 * fraction from A. The screenshot targets do not identify these records. */
static const recording* photo_displayed_recording(int* replayed)
{
    if (rewind_presented && photo_restored && rewind_scene)
        return &recordings[rewind_scene->scene_frame];
    uint32_t room;
    if (*replayed)
        return &recordings[newest];
    const recording* frame = shown_recording(replayed, &room);
    if (frame)
        return frame;
    /* A credits card can have no native room in its display area. */
    int current_area, previous_area;
    recording_op(&recordings[newest], shown_rect, 0, &current_area);
    recording_op(&recordings[previous], shown_rect, 0, &previous_area);
    if (!current_area && !previous_area)
        return NULL;
    return &recordings[current_area >= previous_area ? newest : previous];
}

/* At the first mark a real room draw can be finished in the back buffer
 * before a display flip exists. Keep its draw area as the scene's source
 * and checkpoint the displayed targets separately for camera release. */
static const recording* photo_scene_recording(int* replayed, int rect[4])
{
    memcpy(rect, shown_rect, sizeof shown_rect);
    const recording* frame = photo_displayed_recording(replayed);
    if (frame && frame->op_count) {
        if (rewind_presented && photo_restored && rewind_scene)
            memcpy(rect, rewind_scene->scene_rect, sizeof rewind_scene->scene_rect);
        return frame;
    }
    static const int everywhere[4] = { -4096, -4096, 8192, 8192 };
    int overlap;
    const recording* drawn = &recordings[newest];
    const recorded_op* room = recording_op(drawn, everywhere, 1, &overlap);
    if (!room)
        return NULL;
    int area[4];
    op_area(room, area);
    rect[0] = area[0], rect[1] = area[1];
    if (rect[2] <= 0 || rect[2] > area[2])
        rect[2] = area[2];
    if (rect[3] <= 0 || rect[3] > area[3])
        rect[3] = area[3];
    *replayed = 0;
    return drawn;
}

static void photo_select_displayed_recording(void)
{
    int replayed = presenting_replay;
    const recording* shown = photo_scene_recording(&replayed, photo_picture->scene_rect);
    photo_picture->scene_frame = shown ? (int)(shown - recordings) : -1;
    photo_picture->scene_previous = rewind_presented && photo_restored && rewind_scene
        ? rewind_scene->scene_previous : replayed ? previous : photo_picture->scene_frame;
    photo_picture->scene_fraction = rewind_presented && photo_restored && rewind_scene
        ? rewind_scene->scene_fraction : replayed ? present_blend : 1.0f;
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
    if (frame->overflow || frame->photo_effect_incomplete || frame->photo_effect_open
        || frame->photo_placement_incomplete)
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

/* A copy of the `bytes` at `from` (NULL for none; `*failed` set when not made). */
static void* photo_copy_of(const void* from, size_t bytes, int* failed)
{
    void* copy = bytes ? malloc(bytes) : NULL;
    if (bytes && !copy)
        *failed = 1;
    else if (copy)
        memcpy(copy, from, bytes);
    return copy;
}
/* The recording's own arrays let go (its pointers left as they were). */
static void photo_free_recording_arrays(recording* frame)
{
    free(frame->ops);
    free(frame->photo_effects);
    release_recorded_images(&frame->observed);
    free(frame->photo_placements);
    free(frame->vertices);
    free(frame->triangles);
    free(frame->write_rect);
    free(frame->groups);
    free(frame->slots);
}
/* The recording's arrays let go to another: none left in it. */
static void photo_give_up_arrays(recording* frame)
{
    frame->ops = NULL;
    frame->photo_effects = NULL;
    frame->observed = (recorded_image_store){ 0 };
    frame->photo_placements = NULL;
    frame->vertices = NULL;
    frame->triangles = NULL;
    frame->write_rect = NULL;
    frame->groups = frame->by_surface = frame->slot_used = NULL;
    frame->slots = NULL;
}
static int photo_copy_recordings(recording target[3], const recording source[3])
{
    for (int i = 0; i < 3; ++i) {
        const recording* src = &source[i];
        recording* dst = &target[i];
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
        size_t placement_bytes = src->photo_placement_count * sizeof *src->photo_placements;
        photo_scene_placement* placements = placement_bytes ? malloc(placement_bytes) : NULL;
        if (placement_bytes && !placements) {
            free(effects);
            free(ops);
            return 0;
        }
        if (placements)
            memcpy(placements, src->photo_placements, placement_bytes);
        /* (the draws and the surface groups, each to its use: the copy is fitted again as it opens) */
        int failed = 0;
        hw_vertex* vertices = photo_copy_of(src->vertices, (size_t)src->vertex_count * sizeof *src->vertices, &failed);
        recorded_triangle* triangles = photo_copy_of(src->triangles, (size_t)src->triangle_count * sizeof *src->triangles, &failed);
        int(*write_rect)[5] = photo_copy_of(src->write_rect, (size_t)src->writes * sizeof *src->write_rect, &failed);
        uint32_t* slots = photo_copy_of(src->slots, (size_t)src->slot_capacity * sizeof *src->slots, &failed);
        int* groups = src->grouped ? malloc(2 * (size_t)src->grouped * sizeof *groups) : NULL;
        failed |= src->grouped && !groups;
        if (failed) {
            free(groups);
            free(slots);
            free(write_rect);
            free(triangles);
            free(vertices);
            free(placements);
            free(effects);
            free(ops);
            return 0;
        }
        if (groups) {
            memcpy(groups, src->by_surface, (size_t)src->grouped * sizeof *groups);
            memcpy(groups + src->grouped, src->slot_used, (size_t)src->slot_used_count * sizeof *groups);
        }
        memcpy(dst, src, sizeof *dst);
        dst->vertices = vertices, dst->vertex_capacity = src->vertex_count;
        dst->triangles = triangles, dst->triangle_capacity = src->triangle_count;
        dst->write_rect = write_rect, dst->write_capacity = src->writes;
        dst->slots = slots;
        dst->groups = dst->by_surface = groups, dst->group_capacity = src->grouped;
        dst->slot_used = groups ? groups + src->grouped : NULL;
        dst->photo_effects = effects;
        dst->photo_effect_capacity = src->photo_effect_bytes;
        dst->photo_placements = placements;
        dst->photo_placement_capacity = src->photo_placement_count;
        dst->ops = ops;
        dst->op_capacity = src->op_count;
        dst->observed = (recorded_image_store){ 0 };
    }
    return 1;
}

static void photo_free_recordings(recording frames[3])
{
    for (int i = 0; i < 3; ++i)
        photo_free_recording_arrays(&frames[i]);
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
static int photo_recording_complete(const recording* frame)
{
    return frame && frame->op_count && !frame->overflow
        && !frame->photo_effect_incomplete && !frame->photo_effect_open && !frame->photo_placement_incomplete;
}

int pc_hw_photo_has_displayed_room_now(void)
{
    if (!pc_hw_active || (rewind_presented && !photo_restored))
        return 0;
    int replayed = presenting_replay;
    const recording* frame = photo_displayed_recording(&replayed);
    int overlap;
    return photo_recording_complete(frame) && recording_room_list(frame, shown_rect, &overlap);
}

int pc_hw_photo_needs_frame_now(void)
{
    if (!pc_hw_active)
        return 0;
    int rect[4], replayed = presenting_replay;
    return !photo_scene_recording(&replayed, rect);
}

/* Cheap request-time work: retain the selected target and its view until
 * the host poll can allocate/copy outside a budgeted Lua callback. */
int pc_hw_photo_prepare_now(int require_scene)
{ PC_HW_METER(photo_prepare);
    render_camera view = {0};
    if (!pc_hw_active)
        return 0;
    if (photo_picture)
        return !require_scene || photo_picture->scene_complete;
    if (require_scene) {
        int rect[4], replayed = presenting_replay;
        const recording* frame = photo_scene_recording(&replayed, rect);
        /* Frame interpolation rejects overlapping screen writes. The held
         * scene owns the native lists and fixed spans separately, with a
         * copy of the original target to restore on exit. */
        if (!photo_recording_complete(frame))
            return 0;
    }
    int valid = pc_scene_camera_get(view.rotation, view.translation, &view.h, &view.ofx, &view.ofy);
    photo_restored_camera = view;
    photo_restored_camera_valid = valid;
    photo_preparing = 1;
    return 1;
}
void pc_hw_photo_drop_now(void)
{ PC_HW_METER(photo_drop);
    photo_preparing = 0;
    if (photo_studio_lists[0]) {
        ++caster_serial;
        emissive_frame = UINT32_MAX;
    }
    memset(photo_studio_lists, 0, sizeof photo_studio_lists);
    free(photo_studio_game_textures);
    photo_studio_game_textures = NULL;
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
        photo_free_recordings(photo_picture->frames);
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
    if (!photo_copy_recordings(photo_picture->frames, recordings) || !render_photo_mark()
        || (!photo_picture->vulkan && gl_GetError() != GL_NO_ERROR)) {
        pc_hw_photo_drop();
        return 0;
    }
    photo_picture->scene_complete = photo_copy_draw_sequence();
#define KEEP(field, value) photo_picture->field = value
#define COPY(field, value) memcpy(photo_picture->field, value, sizeof photo_picture->field)
    KEEP(index, recording_index); KEEP(newest, newest); KEEP(previous, previous);
    COPY(arrival, arrival); COPY(display, display_rect); COPY(shown, shown_rect);
    KEEP(world, present_world);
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
    if (!photo_picture || !pc_hw_active)
        return 0;
    if (photo_studio_game_textures)
        pc_hw_texmem_feed(photo_studio_game_textures);
    if ((photo_studio_lists[0] || photo_studio_game_textures)
        && (photo_picture->scale_x != pc_hw_scale_x || photo_picture->scale_y != pc_hw_scale))
        apply_scale(photo_picture->scale_x, photo_picture->scale_y);
    if (photo_picture->scale_x != pc_hw_scale_x || photo_picture->scale_y != pc_hw_scale)
        return 0;
#ifdef ROOD_VULKAN
    if (photo_picture->vulkan != !!pc_vk_on())
        return 0;
#endif
    /* Rebuild the sampled texture from the game's texture store before
     * restoring the full-resolution backing targets and their recordings. */
    resync_texture_memory(NULL);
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
    photo_free_recordings(recordings);
    COPY(recordings, frames);
    for (int i = 0; i < 3; ++i)
        photo_give_up_arrays(&photo_picture->frames[i]);
    RESTORE(recording_index, index); RESTORE(newest, newest); RESTORE(previous, previous);
    COPY(arrival, arrival); COPY(display_rect, display); COPY(shown_rect, shown);
    RESTORE(present_world, world);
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

typedef struct {
    int64_t key;
    int op, first, count;
    uint32_t list;
} photo_range_draw;

typedef struct {
    uint32_t list;
    int op, bucket, count;
    photo_room_marker* markers;
    int64_t order;
} photo_actor_draw;

static int photo_range_order(const void* a, const void* b)
{
    const photo_range_draw* x = a;
    const photo_range_draw* y = b;
    if (x->key != y->key)
        return x->key < y->key ? -1 : 1;
    if (x->op != y->op)
        return x->op < y->op ? -1 : 1;
    return x->first < y->first ? -1 : x->first > y->first;
}

#define PHOTO_SLOT_STRIDE (INT64_C(1) << 34)

static photo_actor_draw* photo_actor_placements(const recording* frame, const photo_view* view,
    int room_op, uint32_t room_list, int* count, size_t* capacity)
{
    *count = 0;
    if (!view->moved)
        return NULL;
    photo_actor_draw* draws = calloc((size_t)frame->op_count + 1, sizeof *draws);
    if (!draws)
        return NULL;
    int64_t nearest_actor = PHOTO_SLOT_STRIDE / 2;
    for (size_t i = 0; i < frame->photo_placement_count; ++i) {
        const photo_scene_placement* placed = &frame->photo_placements[i];
        if (placed->native_op < 0 || placed->count || render_list_objects(placed->list) != 1)
            continue;
        photo_actor_draw* draw = &draws[*count];
        int n = render_photo_move_actors(placed->list, &view->room.projection, view->hide_actors,
            view->hide_attachments, &draw->bucket, &draw->markers);
        if (n < 0)
            continue;
        draw->list = placed->list;
        draw->op = placed->native_op;
        draw->order = placed->key & (PHOTO_SLOT_STRIDE - 1);
        draw->count = n;
        nearest_actor = draw->order;
        ++*count;
        *capacity += n;
    }
    uint32_t rejected = render_photo_rejected_actors(room_list);
    if (rejected) {
        photo_actor_draw* draw = &draws[*count];
        int n = render_photo_move_actors(rejected, &view->room.projection, view->hide_actors,
            view->hide_attachments, &draw->bucket, &draw->markers);
        if (n >= 0) {
            draw->list = rejected;
            draw->op = room_op;
            draw->order = nearest_actor;
            draw->count = n;
            ++*count;
            *capacity += n + 1;
        }
    }
    return draws;
}

typedef struct {
    uint32_t list;
    int first, count, tail, op;
    const unsigned char* rank;
    photo_patch_placement placement;
} photo_patch_draw;

static int photo_patch_placements(const recording* frame, int default_op, photo_patch_draw* out,
    int capacity, size_t* draws)
{
    int count = 0;
    for (size_t offset = 0; offset < frame->photo_effect_bytes;) {
        photo_effect_record effect;
        memcpy(&effect, frame->photo_effects + offset, sizeof effect);
        const unsigned char* data = frame->photo_effects + offset + sizeof effect;
        offset += sizeof effect + effect.submission.state_bytes + effect.submission.table_bytes;
        const pc_item* item = &effect.submission.item;
        if (item->kind != PC_ITEM_PRIM || effect.submission.state_bytes != sizeof(photo_patch_placement)
            || item->native_count <= 0 || (unsigned)item->native_count != effect.submission.table_bytes)
            continue;
        *draws += item->native_count;
        if (!out)
            continue;
        if (count >= capacity)
            return -1;
        photo_patch_draw* patch = &out[count++];
        *patch = (photo_patch_draw){.list = item->native_list, .first = item->native_first,
            .count = item->native_count, .tail = item->flags != 0, .op = default_op,
            .rank = data + sizeof patch->placement};
        memcpy(&patch->placement, data, sizeof patch->placement);
        for (size_t i = 0; i < frame->photo_placement_count; ++i) {
            const photo_scene_placement* p = &frame->photo_placements[i];
            if (p->list == patch->list && p->native_op >= 0 && p->first >= patch->first
                && p->first - patch->first < patch->count) {
                patch->op = p->native_op;
                break;
            }
        }
    }
    return count;
}

static int64_t photo_moved_patch_key(const photo_patch_draw* patch, int cell, const photo_projection* view)
{
    const photo_patch_placement* place = &patch->placement;
    int depth = render_photo_effect_depth(patch->list, patch->first + patch->rank[cell], view);
    if (depth < 0)
        return INT64_MAX;
    depth += place->add;
    if (depth >= 0x800 || depth <= place->near_depth)
        return INT64_MAX;
    switch (place->mode) {
    case 1: depth = 0x7fe; break;
    case 2: depth = -15; break;
    case 3: depth = -13; break;
    case 4: depth = -11; break;
    case 5:
        if (depth - 16 > place->near_depth)
            depth -= 16;
        break;
    }
    return (place->slot + (int64_t)depth) * place->slot_stride + place->order
        + (patch->tail ? cell : (1 << 14) - 1 - cell);
}

static int photo_range_plan(const recording* frame, const recorded_op* room,
    const photo_room_marker* room_ranges, int room_count, const photo_actor_draw* actors, int actor_count,
    photo_range_draw* ranges, int room_op, const photo_view* view, const photo_patch_draw* patches, int patch_count,
    uint32_t shadow_list, const photo_room_marker* shadow_ranges, int shadow_count)
{
    int n = 0;
    int64_t room_order = 0, shadow_order = 0;
    int shadow_op = room_op;
    for (size_t i = 0; i < frame->photo_placement_count; ++i) {
        const photo_scene_placement* placed = &frame->photo_placements[i];
        if (placed->native_op < 0) {
            if (!placed->part && photo_cursor_before(placed->cursor, placed->end))
                ranges[n++] = (photo_range_draw){.key = placed->key, .op = -1, .first = (int)i};
            continue;
        }
        if (view->moved && placed->list == (uint32_t)room->first && placed->count) {
            room_order = placed->key & (PHOTO_SLOT_STRIDE - 1);
            continue;
        }
        if (shadow_list && placed->count && render_photo_is_actor_shadow((uint32_t)room->first, placed->list, placed->first)) {
            shadow_order = placed->key & (PHOTO_SLOT_STRIDE - 1);
            shadow_op = placed->native_op;
            continue;
        }
        int patch = 0;
        while (patch < patch_count) {
            const photo_patch_draw* source = &patches[patch];
            if (source->list == placed->list && placed->first >= source->first
                && placed->first - source->first < source->count)
                break;
            ++patch;
        }
        if (patch < patch_count)
            continue;
        int actor = 0;
        while (actor < actor_count && actors[actor].list != placed->list)
            ++actor;
        if (actor < actor_count)
            continue;
        ranges[n++] = (photo_range_draw){placed->key, placed->native_op, placed->first, placed->count, placed->list};
    }
    for (int i = 0; i < room_count; ++i) {
        const photo_room_marker* marker = &room_ranges[i];
        ranges[n++] = (photo_range_draw){ -(int64_t)marker->bucket * PHOTO_SLOT_STRIDE + room_order,
            room_op, marker->first, marker->count, (uint32_t)room->first };
    }
    for (int a = 0; a < actor_count; ++a) {
        const photo_actor_draw* actor = &actors[a];
        if (actor->bucket >= 0)
            ranges[n++] = (photo_range_draw){.op = actor->op, .list = actor->list,
                .key = -(int64_t)actor->bucket * PHOTO_SLOT_STRIDE + actor->order};
        for (int i = 0; i < actor->count; ++i) {
            const photo_room_marker* marker = &actor->markers[i];
            ranges[n++] = (photo_range_draw){ -(int64_t)marker->bucket * PHOTO_SLOT_STRIDE + actor->order + 1,
                actor->op, marker->first, marker->count, actor->list };
        }
    }
    for (int p = 0; p < patch_count; ++p) {
        const photo_patch_draw* patch = &patches[p];
        for (int cell = 0; cell < patch->count; ++cell) {
            int64_t key = photo_moved_patch_key(patch, cell, &view->room.projection);
            if (key != INT64_MAX)
                ranges[n++] = (photo_range_draw){key, patch->op, patch->first + patch->rank[cell], 1, patch->list};
        }
    }
    for (int i = 0; i < shadow_count; ++i) {
        const photo_room_marker* marker = &shadow_ranges[i];
        ranges[n++] = (photo_range_draw){ -(int64_t)marker->bucket * PHOTO_SLOT_STRIDE + shadow_order,
            shadow_op, marker->first, marker->count, shadow_list };
    }
    return n;
}

/* Frame camera changes rotate the authored sky basis while its translation
 * stays centred on the eye. The dome was already loaded by the live draw. */
/* Where an effect's drawing area (x, y, w, h) and draw offset (x, y) lie in the target: its frame placed with the frames it was drawn with. */
static void photo_draw_area(const photo_effect_draw_state* d, int clip[4], int offset[2])
{
    const int at[4] = { d->offset[0], d->offset[1], 0, 0 };
    int o[4];
    frame_rect_in(&d->frames, d->frame, d->clip, clip);
    frame_rect_in(&d->frames, d->frame, at, o);
    offset[0] = o[0], offset[1] = o[1];
}
static int photo_draw_sky_sphere(const recording* frame, const photo_scene_draw* span, const photo_view* view)
{
    if (!view->moved || span->effect_offset == SIZE_MAX)
        return 0;
    const unsigned char* payload = frame->photo_effects + span->effect_offset;
    photo_effect_record record;
    memcpy(&record, payload, sizeof record);
    if (record.submission.item.kind != PC_ITEM_SKY || record.submission.state_bytes != offsetof(pc_sky_state, tile))
        return 0;
    pc_sky_state sky = {0};
    memcpy(&sky, payload + sizeof record, record.submission.state_bytes);
    if (sky.kind != SKY_SPHERE)
        return 0;
    double old_inverse[3][3];
    render_camera old_camera = {0};
    memcpy(old_camera.rotation, frame->r, sizeof old_camera.rotation);
    if (!render_camera_inverse(&old_camera, old_inverse))
        return 0;
    short old_rotation[3][3];
    memcpy(old_rotation, sky.view.rot, sizeof old_rotation);
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            float component = 0;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    component += view->camera.rotation[row][i] * old_inverse[i][j] * old_rotation[j][col];
            sky.view.rot[row][col] = (short)photo_project_clamp((int)lroundf(component), -32768, 32767);
        }
        sky.view.t[row] = 0;
    }
    pc_item polygons[SKY_DOME_TRIS];
    int count = pc_photo_sky_sphere(&sky, polygons, SKY_DOME_TRIS);
    if (!count)
        return 0;
    hw_vertex vertices[3 * SKY_DOME_TRIS];
    int used = 0, clip[4], offset[2];
    photo_draw_area(&record.submission.draw, clip, offset);
    for (int i = count - 1; i >= 0; --i) {
        const pc_item* item = &polygons[i];
        for (int c = 0; c < 3; ++c) {
            vertices[used++] = (hw_vertex){
                .x = item->x[c] + offset[0],
                .y = item->y[c] + offset[1],
                .r = item->rgb[c][0], .g = item->rgb[c][1], .b = item->rgb[c][2],
            };
        }
    }
    draw_batch(replay.fbo, vertices, used, 4, clip);
    return 1;
}

extern int pc_weather_moved_drop_hidden(int, int, int, const int*);
/* The weather on a moved view (T24, "the box": pc/docs/plans/2026-12-05-t24-effects.md). The held frame's drops, flakes and streaks are
 * screen places at the game's camera, so a moved view leaves them out (photo_draw_fixed_span) and draws the box about the moved camera's
 * eye instead, on the pool's held clock, whole: a held picture is a function of its view, not of how many renders came before it (no
 * handover runs here; the game's blend is not touched). An unmoved view is the held frame as it was. A particle is culled as the game
 * culls its kind (weather_native.inc box_on_view: the window, the depths) and made as the game's builders make it (weather_native.inc
 * weather_build_*): a drop a line from its place to a wind step back, through the narrowed projection; a flake one or two tiles and a
 * streak a widened quad down to the place 192 lower, through the unnarrowed projection and then compressed about the centre as the
 * view's 2D (PC_VIEW_WORLD) is. All three are additive. */
typedef struct {
    const photo_projection* projection;
    photo_projection wide; /* the unnarrowed projection */
    int clip[4], offset[2], blend, draw; /* the record's drawing area, the draw blend, 0: only count */
    int used;
    hw_vertex vertices[6 * 256];
} photo_weather_batch;

static void photo_weather_flush(photo_weather_batch* b)
{
    if (b->used)
        draw_batch(replay.fbo, b->vertices, b->used, b->blend, b->clip);
    b->used = 0;
}

static void photo_weather_begin(photo_weather_batch* b, const photo_projection* projection, const photo_effect_draw_state* draw,
    int mode, int drawing)
{
    b->projection = projection;
    b->wide = *projection;
    b->wide.narrowing = 0;
    photo_draw_area(draw, b->clip, b->offset);
    b->blend = BLEND_WORLD_SCREEN + ((mode >> 5) & 3);
    b->draw = drawing;
    b->used = 0;
}

/* A quad of four corners (the game's order: 0 1 2, 1 3 2) and their colours, in the view's 2D space. */
static void photo_weather_quad(photo_weather_batch* b, const float x[4], const float y[4], const unsigned char rgb[4][3])
{
    static const int order[] = { 0, 1, 2, 1, 3, 2 };
    if (b->used + 6 > (int)(sizeof b->vertices / sizeof b->vertices[0]))
        photo_weather_flush(b);
    for (int i = 0; i < 6; ++i) {
        const int c = order[i];
        b->vertices[b->used++] = (hw_vertex){ .x = x[c] + b->offset[0], .y = y[c] + b->offset[1],
            .r = rgb[c][0], .g = rgb[c][1], .b = rgb[c][2], .flags = FLAG_SEMI };
    }
}

/* The unnarrowed projection's x compressed about the centre, as the narrowed 3D is. */
static float photo_weather_compress(const photo_weather_batch* b, float x)
{
    const float centre = (float)b->projection->centre_x / 65536.0f;
    return centre + (x - centre) * (float)(PC_VIEW_ONE - b->projection->narrowing) / (float)PC_VIEW_ONE;
}

static int photo_weather_on_view(const photo_weather_batch* b, int kind, photo_projected_vertex v)
{
    int edges[2];
    const int x = (short)v.xy, y = (short)(v.xy >> 16), depth = (int)(v.depth >> 2);
    pc_view_world_span(kind == 1 ? 0 : b->projection->narrowing, edges);
    if (y < 1 || y > 239 || depth >= 2048)
        return 0;
    return x > edges[0] && x < edges[1] && depth > (kind == 4 ? 64 : 4);
}

/* One particle, a game's item or a box's (weather_box_item): 1 when it is on the view (drawn unless the batch only counts). */
static int photo_weather_particle(photo_weather_batch* b, const pc_item* in)
{
    const int kind = in->verts == WEATHER_DROP ? 1 : in->verts == WEATHER_STREAK ? 4 : 2;
    const short pos[3] = { in->x[0], in->y[0], in->x[1] };
    const photo_projection* projection = kind == 1 ? b->projection : &b->wide;
    const photo_projected_vertex a = photo_project_vertex(projection, &projection->camera, pos);
    if (!photo_weather_on_view(b, kind, a))
        return 0;
    if (!b->draw)
        return 1;
    const float ax = (short)a.xy, ay = (short)(a.xy >> 16);
    if (kind == 1) {
        static const unsigned char colour[4][3] = { { 96, 96, 128 }, { 96, 96, 128 }, { 32, 32, 100 }, { 32, 32, 100 } };
        const short back[3] = { in->x[2], in->y[2], in->x[3] };
        const photo_projected_vertex t = photo_project_vertex(projection, &projection->camera, back);
        const float x[2] = { ax, (short)t.xy }, y[2] = { ay, (short)(t.xy >> 16) };
        const float dx = x[1] - x[0], dy = y[1] - y[0], length = hypotf(dx, dy);
        if (!t.depth || length < 1 || pc_weather_moved_drop_hidden(pos[0], pos[1], pos[2], b->projection->eye))
            return 1;
        float qx[4], qy[4];
        for (int c = 0; c < 4; ++c) {
            const int end = c >> 1;
            const float side = c & 1 ? 0.5f : -0.5f;
            qx[c] = x[end] - dy / length * side, qy[c] = y[end] + dx / length * side;
        }
        photo_weather_quad(b, qx, qy, colour);
    } else if (kind == 4) {
        static const unsigned char colour[4][3] = { { 32, 8, 32 }, { 192, 64, 64 }, { 0, 0, 0 }, { 32, 8, 32 } };
        const short low[3] = { pos[0], (short)(pos[1] + 192), pos[2] };
        const photo_projected_vertex l = photo_project_vertex(projection, &projection->camera, low);
        const int x1 = (short)a.xy, y1 = (short)(a.xy >> 16), x2 = (short)l.xy, y2 = (short)(l.xy >> 16);
        const int dx = (x2 - x1) / 32, dy = (y2 - y1) / 32;
        const float qx[4] = { (float)(x1 + dx + dy), (float)x1, (float)x2, (float)(x1 + dx - dy) };
        const float qy[4] = { (float)(y1 + dy - dx), (float)y1, (float)y2, (float)(dx + (y1 + dy)) };
        float cx[4];
        for (int c = 0; c < 4; ++c)
            cx[c] = photo_weather_compress(b, qx[c]);
        photo_weather_quad(b, cx, qy, colour);
    } else {
        const int flags = in->y[2];
        const unsigned char grey = (unsigned char)in->y[3];
        const unsigned char colour[4][3] = { { grey, grey, grey }, { grey, grey, grey }, { grey, grey, grey }, { grey, grey, grey } };
        for (int tile = 0; tile < 2; ++tile) {
            if (!(flags & (1 << tile)))
                continue;
            const float x = tile ? ax + in->y[1] : ax, y = tile ? ay + in->x[2] : ay;
            const float size = flags & (4 << tile) ? 2.0f : 1.0f;
            const float qx[4] = { photo_weather_compress(b, x), photo_weather_compress(b, x + size),
                photo_weather_compress(b, x), photo_weather_compress(b, x + size) };
            const float qy[4] = { y, y, y + size, y + size };
            photo_weather_quad(b, qx, qy, colour);
        }
    }
    return 1;
}

/* The held frame's pool record (the box's state), if it has one. */
static int photo_weather_pool(const recording* frame, photo_effect_record* pool_record, weather_pool* pool)
{
    for (size_t i = 0; i < frame->photo_effect_bytes;) {
        photo_effect_record record;
        memcpy(&record, frame->photo_effects + i, sizeof record);
        const unsigned char* data = frame->photo_effects + i + sizeof record;
        i += sizeof record + record.submission.state_bytes + record.submission.table_bytes;
        const pc_item* item = &record.submission.item;
        if (item->kind == PC_ITEM_WEATHER && item->verts == WEATHER_POOL && record.submission.state_bytes == sizeof(photo_weather_view)
            && record.submission.table_bytes == sizeof(weather_pool)) {
            *pool_record = record;
            memcpy(pool, data + sizeof(photo_weather_view), sizeof *pool);
            return 1;
        }
    }
    return 0;
}

static void photo_draw_weather(const recording* frame, const photo_view* view)
{
    static photo_weather_batch batch;
    const photo_projection* projection = &view->room.projection;
    photo_effect_record pool_record;
    weather_pool pool;
    if (!photo_weather_pool(frame, &pool_record, &pool))
        return;
    int total, measure, drawn = 0, reference = -1;
    pc_weather_photo_view(view->moved, &total, &measure);
    if (view->moved && (pool.kind == 1 || pool.kind == 2 || pool.kind == 4)) {
        const double eye[] = { projection->eye[0], projection->eye[1], projection->eye[2] };
        const double size = fmax((double)pc_weather_box_size, 256.0);
        for (int pass = 0; pass < (measure ? 2 : 1); ++pass) {
            const int n = pass ? WEATHER_BOX_REF_N : total;
            int seen = 0;
            photo_weather_begin(&batch, projection, &pool_record.submission.draw, weather_box_page(pool.kind), !pass);
            for (int p = 0; p < n; ++p) {
                short pos[3], back[3];
                pc_item in;
                if (!weather_box_position(pool.kind, p, pass ? WEATHER_BOX_REF_SIZE : size, &pool, eye, pos))
                    continue;
                for (int k = 0; k < 3; ++k)
                    back[k] = (short)(pos[k] - pool.vel[k]);
                weather_box_item(pool.kind, p, pos, back, &in);
                seen += photo_weather_particle(&batch, &in);
            }
            photo_weather_flush(&batch);
            if (pass)
                reference = seen;
            else
                drawn = seen;
        }
    }
    pc_weather_photo_drawn(drawn, reference);
}

/* A photo layer (draw_items.h PC_ITEM_PHOTO_*, pc_photo_layer_of) hidden by the PC_PHOTO_HIDE_* flags: the items' and the records' one test. */
static int photo_layer_hidden(int layer, int hidden)
{
    switch (layer) {
    case PC_ITEM_PHOTO_HUD: return (hidden & PC_PHOTO_HIDE_HUD) != 0;
    case PC_ITEM_PHOTO_TIMER: return (hidden & PC_PHOTO_HIDE_HUD) && pc_photo_hud_timer;
    case PC_ITEM_PHOTO_WORD: return (hidden & PC_PHOTO_HIDE_HUD) && pc_photo_hud_words;
    case PC_ITEM_PHOTO_GAME2D: return (hidden & PC_PHOTO_HIDE_GAME2D) != 0;
    }
    return 0;
}

static void photo_draw_fixed_span(const recording* frame, const photo_scene_draw* span, const photo_view* view, int hidden)
{
    if ((hidden || view->moved) && span->effect_offset != SIZE_MAX) {
        photo_effect_record record;
        memcpy(&record, frame->photo_effects + span->effect_offset, sizeof record);
        if (view->moved && record.submission.item.kind == PC_ITEM_WEATHER /* (photo_draw_weather draws the box about the moved camera instead) */
            && (record.submission.item.verts == WEATHER_DROP || record.submission.item.verts == WEATHER_SPLASH
                || record.submission.item.verts == WEATHER_FLAKE || record.submission.item.verts == WEATHER_STREAK))
            return;
        if (photo_layer_hidden(record.submission.item.photo_layer, hidden))
            return;
    }
    if (photo_draw_sky_sphere(frame, span, view))
        return;
    for (int o = span->first.op; o < frame->op_count && o <= span->end.op; ++o) {
        const recorded_op* op = &frame->ops[o];
        int clip[4];
        op_area(op, clip);
        if (op->fill) {
            if (op->fill == 1 && o < span->end.op)
                fill_target(replay.fbo, clip[0], clip[1], clip[2], clip[3], op->first, op->count, op->blend);
            continue;
        }
        int first = op->first > span->first.vertex ? op->first : span->first.vertex;
        int last = op->first + op->count < span->end.vertex ? op->first + op->count : span->end.vertex;
        if (last <= first)
            continue;
        int run = first;
        for (int v = first; v < last; v += 3) {
            const recorded_triangle* tri = &frame->triangles[v / 3];
            const hw_vertex* vertices = frame->vertices + v;
            int afterimage = 0;
            if (view->moved && (vertices[0].flags & FLAG_TEXTURED)) {
                int uv[6] = { vertices[0].u, vertices[0].v, vertices[1].u, vertices[1].v,
                    vertices[2].u, vertices[2].v };
                afterimage = other_frame_sample(uv, 4, vertices[0].tpage, clip, vertices[0].z <= 0);
                pc_hw_afterimages_skipped += afterimage;
            }
            if (afterimage || ((hidden & PC_PHOTO_HIDE_GAME2D) && tri->wire)) {
                if (v > run)
                    draw_batch(replay.fbo, frame->vertices + run, v - run, op->blend, clip);
                run = v + 3;
            }
        }
        if (last > run)
            draw_batch(replay.fbo, frame->vertices + run, last - run, op->blend, clip);
    }
}

static void photo_draw_fixed_between(const recording* frame, const photo_view* view,
    photo_draw_cursor first, photo_draw_cursor end, int hidden)
{
    for (int i = 0; i < photo_picture->scene_draw_count; ++i) {
        photo_scene_draw span = photo_picture->scene_draws[i];
        if (!photo_cursor_before(span.first, end))
            break;
        if (photo_cursor_before(span.first, first))
            span.first = first;
        if (photo_cursor_before(end, span.end))
            span.end = end;
        if (photo_cursor_before(span.first, span.end))
            photo_draw_fixed_span(frame, &span, view, hidden);
    }
}

static void photo_draw_ordered(const recording* frame, const photo_view* view, float fraction,
    photo_range_draw* ranges, int count, int hidden)
{
    qsort(ranges, (size_t)count, sizeof *ranges, photo_range_order);
    for (int i = 0; i < count;) {
        const photo_range_draw* range = &ranges[i++];
        if (range->op < 0) {
            const photo_scene_placement* placed = &frame->photo_placements[range->first];
            photo_draw_fixed_between(frame, view, placed->cursor, placed->end, hidden);
            continue;
        }
        const recorded_op* op = &frame->ops[range->op];
        uint32_t list = range->list;
        int clip[4], origin[2];
        op_area(op, clip), op_origin(op, origin);
        if (!range->count) {
            draw_native(replay.fbo, list, clip, origin[0], origin[1], op->window,
                (int)op->mask, &view->camera, fraction);
            continue;
        }
        int length = range->count;
        while (i < count && ranges[i].list == list && ranges[i].op == range->op
            && ranges[i].count && ranges[i].first == range->first + length)
            length += ranges[i++].count;
        draw_translucent(replay.fbo, list, range->first, length, clip, origin[0], origin[1],
            op->window, (int)op->mask, &view->camera, fraction);
    }
}

static void photo_present_ui_records(int hidden)
{
    /* The original records are restored from the photo checkpoint on exit. */
    for (int i = 0; i < 3; ++i) {
        const recording* held = &photo_picture->frames[i];
        recording* presented = &recordings[i];
        presented->ui_count = 0;
        presented->shape_count = held->shape_count; /* (the shapes its records index: pc_ui_shapes) */
        memcpy(presented->shapes, held->shapes, (size_t)held->shape_count * sizeof *held->shapes);
        for (int j = 0; j < held->ui_count; ++j) {
            const pc_ui_record* item = &held->ui[j];
            if (photo_layer_hidden(pc_photo_layer_of(item->kind), hidden))
                continue;
            presented->ui[presented->ui_count++] = *item;
        }
    }
    /* The text held for the window (the overlay, restored from the checkpoint on exit) without its hidden layers. */
    overlay_count = 0;
    for (int i = 0; i < photo_picture->overlay_count; ++i)
        if (!photo_layer_hidden(photo_picture->overlay[i].photo_layer, hidden) && overlay_reserve(overlay_count + 1))
            overlay[overlay_count++] = photo_picture->overlay[i];
    /* The replay target's texture handle and game serial are unchanged.
     * The compositor must copy this camera's new image into its UI target. */
    ui_image.valid = 0;
    ui_overlay_selected = 0;
}

static void photo_publish_view(const photo_view* view, const int rect[4])
{
    photo_present_ui_records(view->hidden_layers);
    photo_restored_camera = view->camera;
    photo_restored_camera_valid = 1;
    photo_restored = 1;
    presenting_replay = 1;
    present_blend = photo_picture->scene_fraction;
    memcpy(replay_r, view->camera.rotation, sizeof replay_r);
    memcpy(replay_t, view->camera.translation, sizeof replay_t);
    replay_h = view->camera.h;
    replay_ofx = view->camera.ofx;
    replay_ofy = view->camera.ofy;
    memcpy(shown_rect, rect, sizeof shown_rect);
}

int pc_hw_photo_present_now(const photo_view* requested)
{
    if (!photo_picture || !photo_picture->scene_complete || photo_picture->scale_x != pc_hw_scale_x
        || photo_picture->scale_y != pc_hw_scale)
        return 0;
    const recording* frame = &photo_picture->frames[photo_picture->scene_frame];
    const int* rect = photo_picture->scene_rect;
    if (rect[2] <= 0 || rect[3] <= 0 || !frame->op_count)
        return 0;
    int overlap;
    const recorded_op* room_op = recording_op(frame, rect, 1, &overlap);
    photo_view view = *requested;
    if (!view.moved)
        view.camera = photo_picture->view;
    if (!room_op) {
        if (recording_op(frame, rect, 2, &overlap))
            return 0; /* an object view needs its native lists */
        const photo_draw_cursor begin = {0, 0}, end = {frame->op_count, frame->vertex_count};
        flush();
        ms_end();
        sync_blend_format();
        surface_valid = occlusion_on = 0;
        fill_target(replay.fbo, rect[0], rect[1], rect[2], rect[3], 0, 0, 0);
        photo_draw_fixed_between(frame, &view, begin, end, view.hidden_layers);
        ms_end();
        photo_publish_view(&view, rect);
        return 1;
    }
    if (!frame->photo_placement_count)
        return 0;
    int room_area[4], room_origin[2];
    op_area(room_op, room_area), op_origin(room_op, room_origin);
    view.room.clip[0] = room_area[0] - room_origin[0];
    view.room.clip[1] = room_area[1] - room_origin[1];
    view.room.clip[2] = view.room.clip[0] + room_area[2];
    view.room.clip[3] = view.room.clip[1] + room_area[3];
    const photo_room_marker* room_markers = NULL;
    int room_count = view.moved
        ? render_photo_scene_begin((uint32_t)room_op->first, &view.room, &view.room_selection, &room_markers)
        : render_photo_scene_original() ? 0 : -1;
    if (room_count < 0)
        return 0;
    int actor_count, room_index = (int)(room_op - frame->ops);
    size_t capacity = (size_t)room_count + frame->photo_placement_count;
    photo_actor_draw* actors = photo_actor_placements(frame, &view, room_index, (uint32_t)room_op->first,
        &actor_count, &capacity);
    photo_room_marker* shadow_ranges = NULL;
    int shadow_count = 0;
    uint32_t shadow_list = view.moved ? render_photo_move_shadows((uint32_t)room_op->first, &view.room.projection,
        view.hide_actors, &shadow_ranges, &shadow_count) : 0;
    capacity += shadow_count;
    /* The metadata stream is bounded by the retained frame's byte count. */
    size_t patch_capacity = frame->photo_effect_bytes / sizeof(photo_effect_record);
    photo_patch_draw* patches = view.moved && patch_capacity ? malloc(patch_capacity * sizeof *patches) : NULL;
    int patch_count = patches ? photo_patch_placements(frame, room_index, patches, (int)patch_capacity, &capacity) : 0;
    photo_range_draw* ranges = malloc(capacity * sizeof *ranges);
    int n = ranges && patch_count >= 0 ? photo_range_plan(frame, room_op, room_markers, room_count,
        actors, actor_count, ranges, room_index, &view, patches, patch_count, shadow_list, shadow_ranges, shadow_count) : 0;
    for (int i = 0; i < actor_count; ++i)
        free(actors[i].markers);
    free(actors);
    free(shadow_ranges);
    free(patches);
    if (!ranges || patch_count < 0) {
        free(ranges);
        render_photo_scene_end();
        return 0;
    }
    float fraction = photo_picture->scene_fraction;
    const int hidden = view.hidden_layers & (PC_PHOTO_HIDE_HUD | PC_PHOTO_HIDE_GAME2D);
    flush();
    ms_end();
    sync_blend_format();
    surface_valid = occlusion_on = 0;
    fill_target(replay.fbo, rect[0], rect[1], rect[2], rect[3], 0, 0, 0);
    const photo_draw_cursor begin = {0, 0};
    const photo_draw_cursor end = {frame->op_count, frame->vertex_count};
    const photo_scene_placement* placements = frame->photo_placements;
    photo_draw_fixed_between(frame, &view, begin, placements[0].cursor, hidden);
    if (n)
        photo_draw_ordered(frame, &view, fraction, ranges, n, hidden);
    photo_draw_weather(frame, &view);
    photo_draw_fixed_between(frame, &view, placements[frame->photo_placement_count - 1].end, end, hidden);
    free(ranges);
    ms_end();
    render_photo_presented_stats((uint32_t)room_op->first);
    render_photo_scene_end();
    photo_publish_view(&view, rect);
    return 1;
}

int pc_hw_photo_studio_now(const render_camera* camera, const uint32_t lists[4], unsigned background)
{
    if (!photo_picture || !lists[0])
        return 0;
    const int* clip = photo_picture->shown;
    flush();
    ms_end();
    sync_blend_format();
    surface_valid = occlusion_on = 0;
    fill_target(replay.fbo, clip[0], clip[1], clip[2], clip[3], 0, 0, 0);
    const int xs[] = { 0, 1, 0, 1, 0, 1 }, ys[] = { 0, 0, 1, 0, 1, 1 };
    hw_vertex backdrop[6];
    for (int i = 0; i < 6; ++i)
        backdrop[i] = (hw_vertex){ .x = clip[0] + xs[i] * clip[2], .y = clip[1] + ys[i] * clip[3],
            .r = background & 255, .g = background >> 8 & 255, .b = background >> 16 & 255 };
    draw_batch(replay.fbo, backdrop, 6, -1, clip);
    for (int i = 0; i < 4; ++i) {
        if (!lists[i])
            continue;
        draw_native(replay.fbo, lists[i], clip, clip[0], clip[1], 0, 0, camera, 1.0f);
    }
    for (int i = 0; i < 4; ++i) {
        int count = lists[i] ? render_list_translucent_count(lists[i]) : 0;
        if (count)
            draw_translucent(replay.fbo, lists[i], 0, count, clip, clip[0], clip[1], 0, 0, camera, 1.0f);
    }
    ms_end();
    for (int i = 0; i < 3; ++i)
        recordings[i].ui_count = 0;
    overlay_count = 0;
    memset(overlay_cells, 0, sizeof overlay_cells);
    ui_overlay_selected = ui_image.valid = 0;
    present_fade = present_menu_model = 0;
    present_world = 1;
    studio_caster_count = 0;
    for (int i = 1; i < 4; ++i)
        if (lists[i])
            render_list_triangles(lists[i], collect_caster, &studio_caster_count);
    ++caster_serial;
    memcpy(photo_studio_lists, lists, sizeof photo_studio_lists);
    photo_restored_camera = *camera;
    photo_restored_camera_valid = 1;
    memcpy(replay_r, camera->rotation, sizeof replay_r);
    memcpy(replay_t, camera->translation, sizeof replay_t);
    replay_h = camera->h, replay_ofx = camera->ofx, replay_ofy = camera->ofy;
    memcpy(shown_rect, clip, sizeof shown_rect);
    photo_restored = presenting_replay = 1;
    present_blend = 1.0f;
    return 1;
}

int pc_hw_photo_studio_textures_now(void)
{
    if (!photo_picture)
        return 0;
    emissive_frame = UINT32_MAX;
    if (!photo_studio_game_textures) {
        photo_studio_game_textures = malloc(1024 * 512 * sizeof *photo_studio_game_textures);
        if (!photo_studio_game_textures)
            return 0;
        pc_tex_read(renderer_view(), 0, 0, 1024, 512, photo_studio_game_textures);
    }
    return 1;
}

/* The explicit RPC mark has one retained scene. Take marks continue to use
 * their normal game frames to build the scene as the sequencer advances. */
void pc_hw_photo_rewind_drop_now(void)
{
    if (rewind_scene) {
        photo_free_recordings(rewind_scene->frames);
        free(rewind_scene);
        rewind_scene = NULL;
    }
    render_photo_rewind_drop();
    rewind_presented = 0;
}

void pc_hw_photo_rewind_mark_now(void)
{
    photo_checkpoint* next = NULL;
    if (pc_hw_active)
        next = calloc(1, sizeof *next);
    if (!next) {
        pc_hw_photo_rewind_drop_now();
        return;
    }
    flush();
    if (photo_picture) {
        next->index = photo_picture->index;
        next->newest = photo_picture->newest;
        next->previous = photo_picture->previous;
        next->serial = photo_picture->serial;
        next->scene_frame = photo_picture->scene_frame;
        memcpy(next->scene_rect, photo_picture->scene_rect, sizeof next->scene_rect);
        next->scene_previous = photo_picture->scene_previous;
        next->scene_fraction = photo_picture->scene_fraction;
        next->view = photo_picture->view;
        next->view_valid = photo_picture->view_valid;
        memcpy(next->display, photo_picture->display, sizeof next->display);
        memcpy(next->shown, photo_picture->shown, sizeof next->shown);
    } else {
        int replayed = presenting_replay;
        const recording* selected = photo_scene_recording(&replayed, next->scene_rect);
        next->scene_frame = selected ? (int)(selected - recordings) : -1;
        next->scene_previous = rewind_presented && photo_restored && rewind_scene
            ? rewind_scene->scene_previous : replayed ? previous : next->scene_frame;
        next->scene_fraction = rewind_presented && photo_restored && rewind_scene
            ? rewind_scene->scene_fraction : replayed ? present_blend : 1.0f;
        next->index = recording_index;
        next->newest = newest;
        next->previous = previous;
        next->serial = frame_serial;
        next->view_valid = pc_scene_camera_get(next->view.rotation, next->view.translation,
            &next->view.h, &next->view.ofx, &next->view.ofy);
        memcpy(next->display, display_rect, sizeof next->display);
        memcpy(next->shown, shown_rect, sizeof next->shown);
    }
    const int still_restored = rewind_presented;
    pc_hw_photo_rewind_drop_now();
    if (next->scene_frame < 0 || !photo_copy_recordings(next->frames, photo_picture ? photo_picture->frames : recordings)
        || !render_photo_rewind_mark()) {
        photo_free_recordings(next->frames);
        free(next);
        return;
    }
    rewind_scene = next;
    rewind_presented = still_restored;
}

void pc_hw_photo_rewind_restore_now(void)
{
    if (!rewind_scene || !pc_hw_active)
        return;
    recording* frames = calloc(3, sizeof *frames);
    if (!frames)
        return;
    if (!photo_copy_recordings(frames, rewind_scene->frames) || !render_photo_rewind_restore()) {
        photo_free_recordings(frames);
        free(frames);
        return;
    }
    /* The abandoned timeline can have reused a recorded physical texture slot: the mark's draws are resolved again, to the resources made
     * from the restored texture memory (their handles written again), as one prepared pass, and kept (tex_resolve). */
    tex_pass_begin();
    for (int i = 0; i < 3; ++i) {
        recording* frame = &frames[i];
        for (int v = 0; v + 2 < frame->vertex_count; v += 3) {
            hw_vertex* t = &frame->vertices[v];
            if ((t->flags & FLAG_TEXTURED) && (t->window & (WINDOW_RESOURCE | WINDOW_CAPTURE)) && !tex_resolve(t))
                t[0].window &= ~WINDOW_RESOURCE, t[1].window &= ~WINDOW_RESOURCE, t[2].window &= ~WINDOW_RESOURCE;
        }
    }
    tex_pass_end();
    tex_rewound(); /* (the frames keep their numbers, from before the restore: tex_frame keeps nothing older than this pass for them) */
    photo_free_recordings(recordings);
    memcpy(recordings, frames, sizeof recordings);
    free(frames);
    recording_index = rewind_scene->index;
    newest = rewind_scene->newest;
    previous = rewind_scene->previous;
    frame_serial = rewind_scene->serial;
    memcpy(display_rect, rewind_scene->display, sizeof display_rect);
    memcpy(shown_rect, rewind_scene->shown, sizeof shown_rect);
    photo_restored_camera = rewind_scene->view;
    photo_restored_camera_valid = rewind_scene->view_valid;
    presenting_replay = 0;
    rewind_presented = photo_restored = 1;
    ui_image.valid = 0;
}
#ifdef ROOD_VULKAN
/* A held photo's and the rewind's frames and text, moved with the 2D atlas's images (refactor_atlas). */
static void remap_ui_photo(void)
{
    photo_checkpoint* held[2] = { photo_picture, rewind_scene };
    for (int c = 0; c < 2; c++)
        if (held[c] && (c == 0 || held[1] != held[0])) {
            for (int i = 0; i < 3; i++)
                remap_ui_recording(&held[c]->frames[i]);
            remap_ui_text(held[c]->overlay, held[c]->overlay_count);
        }
}
#endif
