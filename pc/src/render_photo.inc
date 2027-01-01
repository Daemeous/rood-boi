/* Renderer-owned photo checkpoint. Lists contain palettes and camera/projection
 * data for the picture already drawn, not the game frame at the pause boundary.
 * Deep copies are necessary: photo renders reuse both list IDs and ring slots. */
#include "photo_effects.h"
#include "photo_room.h"

int render_camera_inverse(const render_camera* cam, double inv[3][3]);

static void photo_sparkle_point(const vs_gte_view* view, const double inverse[3][3],
    int x, int y, double depth, float out[3])
{
    double point[3] = {
        (x - view->screen.ofx / 65536.0) * depth / view->screen.h - view->t[0],
        (y - view->screen.ofy / 65536.0) * depth / view->screen.h - view->t[1],
        depth - view->t[2]
    };
    for (int i = 0; i < 3; ++i)
        out[i] = (float)(inverse[i][0] * point[0] + inverse[i][1] * point[1]
            + inverse[i][2] * point[2]);
}

int render_photo_sparkles(const vs_gte_view* view, const weather_sparkle* authored,
    int count, photo_sparkle* out)
{
    render_camera camera = {0};
    double inverse[3][3];
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            camera.rotation[row][col] = view->rot[row][col] / 4096.0f;
    if (view->screen.h <= 0 || !render_camera_inverse(&camera, inverse))
        return 0;
    for (int i = 0; i < count; ++i) {
        const weather_sparkle* sparkle = &authored[i];
        /* The distortion denominator is the authored depth. The old trail
         * endpoint has only x/y, so both samples use that depth. */
        double depth = 3072.0 + 4.0 * sparkle->z;
        out[i].authored = *sparkle;
        photo_sparkle_point(view, inverse, sparkle->x, sparkle->y, depth, out[i].position);
        photo_sparkle_point(view, inverse, sparkle->prev_x, sparkle->prev_y, depth, out[i].previous);
    }
    return count;
}
static uint32_t photo_list_serial;
static render_mesh* photo_meshes;
static int photo_mesh_count;
/* Restored lists may still be replayed until normal game frames replace them.
 * These private meshes are not actor-cache handles, so updating or destroying
 * a live actor mesh during a photo render cannot alter the checkpoint. */
static render_mesh* photo_restored_meshes;
static int photo_restored_mesh_count;
static uint32_t photo_restored_serial;
static void photo_meshes_free(render_mesh** meshes, int* count)
{
    for (int i = 0; i < *count; ++i)
        render_mesh_destroy((*meshes)[i]);
    free(*meshes);
    *meshes = NULL;
    *count = 0;
}
static void photo_meshes_expire(void)
{
    if ((uint32_t)(frame_serial - photo_restored_serial) > TRANSIENT_FRAMES)
        photo_meshes_free(&photo_restored_meshes, &photo_restored_mesh_count);
}

void render_list_room_candidate(uint32_t id, unsigned group, unsigned flags, unsigned traits,
    const render_instance* instance, const photo_room_pose* pose)
{
    draw_list* list = find_list(id);
    if (!list)
        return;
    if (list->room_candidate_count == list->room_candidate_capacity
        && !list_grow(list, ARR_ROOM_CANDIDATES, list->room_candidate_count + 1))
        return;
    room_candidate* out = &list->room_candidates[list->room_candidate_count++];
    out->group = group;
    out->flags = flags;
    out->traits = traits;
    out->pose = *pose;
    out->mesh = instance->mesh;
    memcpy(out->transform.rotation, instance->rotation, sizeof out->transform.rotation);
    memcpy(out->transform.translation, instance->translation, sizeof out->transform.translation);
    out->bias = instance->bias;
    out->subdivision_level = instance->subdivision_level;
}

static int photo_room_group_kept(const room_candidate* group, const draw_list* list,
    const photo_room_selection* selection, unsigned facing)
{
    unsigned hide_flags = selection->whole ? 0x100 : 0x1100;
    unsigned hide_traits = 0;
    if (selection->whole || selection->hide_masks)
        hide_traits |= PHOTO_ROOM_BLACK;
    if (!selection->whole)
        hide_traits |= PHOTO_ROOM_OUTLINER_HIDDEN;
    if (selection->hide_save_points)
        hide_traits |= PHOTO_ROOM_SAVE_POINT;
    return !(group->flags & hide_flags) && !((group->flags >> 15) & list->rules.subdivision & 1)
        && !(group->traits & hide_traits) && ((facing >> 16) || !((group->flags ^ 255) & facing & 255));
}

int render_photo_room_groups(uint32_t id, const photo_matrix* view,
    const photo_room_selection* selection, unsigned* groups, int capacity)
{
    if (!id || !photo_lists)
        return -1;
    const draw_list* list = &photo_lists[id % LIST_RING];
    if (list->id != id || !list->room_candidate_count)
        return -1;
    unsigned facing = photo_room_facing(view->m[2], selection->cutaway && !selection->whole);
    int count = 0;
    for (int i = 0; i < list->room_candidate_count; ++i) {
        const room_candidate* group = &list->room_candidates[i];
        if (!photo_room_group_kept(group, list, selection, facing))
            continue;
        if (count == capacity)
            return -1;
        groups[count++] = group->group;
    }
    return count;
}

/* A disc with zero visible faces has no live draw marker. Attach it to
 * the room so a scene checkpoint still owns its complete mesh and pose. */
void render_list_shadow_candidate(uint32_t id, render_mesh mesh, const render_transform* transform, int actor,
    const photo_bone_pose* pose)
{
    draw_list* list = find_list(id);
    if (!list || list->serial != frame_serial || !list->room_candidate_count)
        return;
    if (list->shadow_candidate_count == list->shadow_candidate_capacity
        && !list_grow(list, ARR_SHADOW_CANDIDATES, list->shadow_candidate_count + 1))
        return;
    shadow_candidate* candidate = &list->shadow_candidates[list->shadow_candidate_count++];
    *candidate = (shadow_candidate){ .mesh = mesh, .transform = *transform, .actor = actor };
    memcpy(candidate->pose, pose, sizeof candidate->pose);
}

void render_list_add_actor(uint32_t id, const render_instance* instance, int bucket_shift,
    const photo_projection* projection, const photo_matrix* matrices,
    const photo_model_vertex* vertices, int vertex_count,
    const photo_bone_pose* pose, int inherited, int in_world, int actor_slot, int attachment)
{
    draw_list* list = find_list(id);
    if (!list)
        return;
    int index = list->count;
    render_list_add(id, instance);
    if (list->count == index)
        return;
    list_instance* in = &list->instances[index];
    in->actor_bucket_shift = bucket_shift;
    in->actor_slot = actor_slot;
    in->actor_attachment = attachment;
    int first = list->actor_matrix_count;
    int end = first + in->bones;
    if (end > list->actor_matrix_capacity && !list_grow(list, ARR_ACTOR_MATRICES, end))
        return;
    int vertex_first = list->actor_vertex_count;
    int vertex_end = vertex_first + vertex_count;
    if (vertex_end > list->actor_vertex_capacity && !list_grow(list, ARR_ACTOR_VERTICES, vertex_end))
        return;
    if (vertex_count)
        memcpy(list->actor_vertices + vertex_first, vertices, (size_t)vertex_count * sizeof *vertices);
    list->actor_vertex_count = vertex_end;
    in->actor_vertex_first = vertex_first;
    in->actor_vertex_count = vertex_count;
    memcpy(list->actor_matrices + first, matrices, (size_t)in->bones * sizeof *matrices);
    list->actor_matrix_count = end;
    in->actor_matrix_first = first;
    in->actor_projection = *projection;
    if (pose) {
        int pose_first = list->actor_pose_count;
        int pose_count = inherited + in->bones;
        int pose_end = pose_first + pose_count;
        if (pose_end > list->actor_pose_capacity && !list_grow(list, ARR_ACTOR_POSES, pose_end))
            return;
        memcpy(list->actor_poses + pose_first, pose, (size_t)pose_count * sizeof *pose);
        in->actor_pose_first = pose_first;
        in->actor_pose_inherited = inherited;
        in->actor_in_world = in_world;
        list->actor_pose_count = pose_end;
    }
}

static int photo_presented_instances = -1;

void render_photo_presented_stats(uint32_t id)
{
    const draw_list* room = find_list(id);
    photo_presented_instances = room ? room->count : -1;
}

static void photo_list_free(draw_list* list)
{
    free(list->shadow_candidates);
    free(list->room_candidates);
    free(list->instances);
    free(list->transforms);
    free(list->waves);
    free(list->actor_matrices);
    free(list->actor_poses);
    free(list->actor_vertices);
    free(list->order);
    free(list->translucent);
    free(list->translucent_flags);
    memset(list, 0, sizeof *list);
}
void render_photo_drop(void)
{
    photo_presented_instances = -1;
    if (photo_lists) {
        for (int i = 0; i < PHOTO_LIST_COUNT; ++i)
            photo_list_free(&photo_lists[i]);
        free(photo_lists);
        photo_lists = NULL;
    }
    photo_meshes_free(&photo_meshes, &photo_mesh_count);
}
static int photo_clone_mesh(render_mesh* id, render_mesh* map)
{
    mesh_slot* slot = lookup(*id);
    if (!slot) {
        *id = 0;
        return 1;
    }
    unsigned index = *id & 0xffff;
    if (!map[index]) {
        render_mesh clone = render_mesh_create(slot->cpu, slot->polygons);
        if (!clone)
            return 0;
        photo_meshes[photo_mesh_count++] = clone;
        if ((slot->scope && !render_mesh_emissive_scope(clone, slot->scope))
            || (slot->variant && !render_mesh_variants(clone, slot->variant))
            || (slot->rest && !render_mesh_rest(clone, slot->rest, slot->rest_bones)))
            return 0;
        map[index] = clone;
    }
    *id = map[index];
    return 1;
}

static int render_photo_mark_from(const draw_list* source, uint32_t serial)
{
    render_photo_drop();
    photo_lists = calloc(PHOTO_LIST_COUNT, sizeof *photo_lists);
    if (!photo_lists)
        return 0;
    for (int i = 0; i < PHOTO_LIST_COUNT; ++i) {
        const draw_list* src = &source[i];
        draw_list* dst = &photo_lists[i];
        *dst = *src;
        dst->shadow_candidates = NULL;
        dst->room_candidates = NULL;
        dst->instances = NULL;
        dst->transforms = NULL;
        dst->waves = NULL;
        dst->actor_matrices = NULL;
        dst->actor_poses = NULL;
        dst->actor_vertices = NULL;
        dst->order = dst->translucent = NULL;
        dst->translucent_flags = NULL;
#define PHOTO_COPY(member, used, capacity_field) \
        dst->capacity_field = src->used; \
        if (src->used) { \
            dst->member = malloc((size_t)src->used * sizeof *src->member); \
            if (!dst->member) { render_photo_drop(); return 0; } \
            memcpy(dst->member, src->member, (size_t)src->used * sizeof *src->member); \
        }
        PHOTO_COPY(room_candidates, room_candidate_count, room_candidate_capacity)
        PHOTO_COPY(shadow_candidates, shadow_candidate_count, shadow_candidate_capacity)
        PHOTO_COPY(instances, count, capacity)
        PHOTO_COPY(actor_matrices, actor_matrix_count, actor_matrix_capacity)
        PHOTO_COPY(actor_poses, actor_pose_count, actor_pose_capacity)
        PHOTO_COPY(actor_vertices, actor_vertex_count, actor_vertex_capacity)
        PHOTO_COPY(transforms, transform_count, transform_capacity)
        PHOTO_COPY(waves, wave_count, wave_capacity)
        PHOTO_COPY(order, order_used, order_capacity)
        PHOTO_COPY(translucent, translucent_used, translucent_capacity)
        PHOTO_COPY(translucent_flags, translucent_used, translucent_capacity)
#undef PHOTO_COPY
    }
    /* Mesh slots are mutable and may be deleted by actor/effect caches. Clone
     * each unique live handle, including transient effects and skinning data.
     * Some old ring entries already name expired meshes; leave those invalid
     * handles invalid rather than resurrecting geometry which was not live. */
    int original_count = mesh_count;
    render_mesh* map = calloc((size_t)original_count + 1, sizeof *map);
    photo_meshes = calloc((size_t)original_count + 1, sizeof *photo_meshes);
    if (!map || !photo_meshes) {
        free(map);
        render_photo_drop();
        return 0;
    }
    for (int i = 0; i < PHOTO_LIST_COUNT; ++i) {
        draw_list* list = &photo_lists[i];
        for (int j = 0; j < list->count; ++j)
            if (!photo_clone_mesh(&list->instances[j].mesh, map))
                goto failed;
        for (int j = 0; j < list->room_candidate_count; ++j)
            if (!photo_clone_mesh(&list->room_candidates[j].mesh, map))
                goto failed;
        for (int j = 0; j < list->shadow_candidate_count; ++j)
            if (!photo_clone_mesh(&list->shadow_candidates[j].mesh, map))
                goto failed;
    }
    free(map);
    photo_list_serial = serial;
    return 1;

failed:
    free(map);
    render_photo_drop();
    return 0;
}
int render_photo_mark(void)
{
    return render_photo_mark_from(lists, frame_serial);
}

typedef struct {
    draw_list* lists;
    render_mesh* meshes;
    int mesh_count;
    uint32_t serial;
} photo_native_checkpoint;
static photo_native_checkpoint rewind_native_checkpoint;

static photo_native_checkpoint photo_native_take(void)
{
    photo_native_checkpoint checkpoint = { photo_lists, photo_meshes, photo_mesh_count, photo_list_serial };
    photo_lists = NULL;
    photo_meshes = NULL;
    photo_mesh_count = 0;
    return checkpoint;
}

static void photo_native_use(photo_native_checkpoint checkpoint)
{
    photo_lists = checkpoint.lists;
    photo_meshes = checkpoint.meshes;
    photo_mesh_count = checkpoint.mesh_count;
    photo_list_serial = checkpoint.serial;
}

void render_photo_rewind_drop(void)
{
    photo_native_checkpoint held = photo_native_take();
    photo_native_use(rewind_native_checkpoint);
    int instances = photo_presented_instances;
    render_photo_drop();
    photo_presented_instances = instances;
    rewind_native_checkpoint = (photo_native_checkpoint){0};
    photo_native_use(held);
}

int render_photo_rewind_mark(void)
{
    render_photo_rewind_drop();
    photo_native_checkpoint held = photo_native_take();
    int instances = photo_presented_instances;
    int copied = held.lists ? render_photo_mark_from(held.lists, held.serial) : render_photo_mark();
    rewind_native_checkpoint = photo_native_take();
    photo_native_use(held);
    photo_presented_instances = instances;
    return copied;
}
void render_photo_restore(void)
{
    if (!photo_lists)
        return;
    for (int i = 0; i < PHOTO_LIST_COUNT; ++i) {
        photo_list_free(&lists[i]);
        lists[i] = photo_lists[i];
        memset(&photo_lists[i], 0, sizeof photo_lists[i]);
    }
    frame_serial = photo_list_serial;
    photo_meshes_free(&photo_restored_meshes, &photo_restored_mesh_count);
    photo_restored_meshes = photo_meshes;
    photo_restored_mesh_count = photo_mesh_count;
    photo_restored_serial = frame_serial;
    photo_meshes = NULL;
    photo_mesh_count = 0;
    render_photo_drop();
}

int render_photo_rewind_restore(void)
{
    if (!rewind_native_checkpoint.lists)
        return 0;
    photo_native_checkpoint held = photo_native_take();
    int copied = render_photo_mark_from(rewind_native_checkpoint.lists, rewind_native_checkpoint.serial);
    if (copied)
        render_photo_restore();
    photo_native_use(held);
    return copied;
}

/* Compose the held model-view matrices with the change of view. The
 * original matrices are used directly when only the lens changes. */
#include "photo_actor_pose.inc"
#include "photo_room_keys.inc"

int render_photo_shadow_keys(uint32_t id, const photo_projection* view, int hide_actors,
    uint64_t* keys, int capacity)
{
    if (!id || !photo_lists)
        return -1;
    const draw_list* room = &photo_lists[id % LIST_RING];
    if (room->id != id || !room->room_candidate_count)
        return -1;
    int used = 0;
    for (int i = 0; i < room->shadow_candidate_count; ++i) {
        const shadow_candidate* shadow = &room->shadow_candidates[i];
        if (shadow->actor >= 0 && (hide_actors & (shadow->actor == 0 ? 1 : 2)))
            continue;
        const mesh_slot* mesh = lookup(shadow->mesh);
        photo_matrix matrix;
        if (!mesh || !photo_evaluate_actor_pose(shadow->pose, 1, 1, view, &matrix))
            return -1;
        for (int f = 0; f < mesh->polygons; ++f) {
            photo_projected_vertex projected[3];
            unsigned nearest = 65535;
            for (int v = 0; v < 3; ++v) {
                const float* position = mesh->cpu[f].position[v];
                short vertex[3] = {(short)position[0], (short)position[1], (short)position[2]};
                projected[v] = photo_project_vertex(view, &matrix, vertex);
                if (projected[v].depth < nearest)
                    nearest = projected[v].depth;
            }
            unsigned bucket = (nearest >> 2) - 2;
            if (bucket >= 0x7c0 || photo_project_area(projected[0].xy, projected[1].xy, projected[2].xy) > 0)
                continue;
            if (used == capacity)
                return -1;
            keys[used++] = ((uint64_t)bucket << 32) | ((unsigned)i << 16) | (unsigned)f;
        }
    }
    return used;
}

static int photo_actor_matrices(const draw_list* list, const list_instance* in,
    const photo_projection* projection, photo_matrix out[RENDER_MAX_BONES])
{
    if (in->actor_matrix_first < 0)
        return 0;
    const photo_matrix* source = list->actor_matrices + in->actor_matrix_first;
    const photo_matrix* held = &in->actor_projection.camera;
    const photo_matrix* moved = &projection->camera;
    const photo_projection* captured = &in->actor_projection;
    if (!memcmp(held->m, moved->m, sizeof held->m) && !memcmp(held->t, moved->t, sizeof held->t)
        && (!projection->has_pose_view || (!memcmp(projection->eye, captured->eye, sizeof captured->eye)
            && projection->angles[0] == captured->angles[0]))) {
        memcpy(out, source, (size_t)in->bones * sizeof *out);
        return 1;
    }
    if (in->actor_pose_first < 0)
        return 0;
    return photo_evaluate_actor_pose(list->actor_poses + in->actor_pose_first,
        in->actor_pose_inherited, in->bones, projection, out);
}

uint32_t render_photo_rejected_actors(uint32_t scene_list)
{
    if (!scene_list || !photo_lists)
        return 0;
    const draw_list* scene = &photo_lists[list_slot(scene_list)];
    if (scene->id != scene_list)
        return 0;
    uint32_t id = PHOTO_ACTOR_LIST + scene->serial % PHOTO_ACTOR_FRAMES;
    const draw_list* actors = &photo_lists[list_slot(id)];
    return actors->id == id && actors->serial == scene->serial && actors->count ? id : 0;
}

int render_photo_actor_keys(uint32_t id, const photo_projection* moved,
    uint64_t* opaque, uint64_t* translucent, int capacity, int counts[2], int* markers, int marker_capacity)
{
    counts[0] = counts[1] = 0;
    if (!id || !photo_lists)
        return 0;
    const draw_list* list = &photo_lists[list_slot(id)];
    if (list->id != id || !list->rules.objects || list->count > 65536)
        return 0;

    if (markers && marker_capacity < list->count)
        return 0;

    for (int instance = 0; instance < list->count; ++instance) {
        const list_instance* in = &list->instances[instance];
        const photo_projection* projection = moved ? moved : &in->actor_projection;
        mesh_slot* mesh = lookup(in->mesh);
        photo_matrix matrices[RENDER_MAX_BONES];
        if (!mesh || mesh->polygons > 65536 || !photo_actor_matrices(list, in, projection, matrices))
            return 0;
        int marker = 0;
        if (markers) {
            if (!in->actor_vertex_count)
                return 0;
            unsigned depth = 0;
            for (int v = 0; v < in->actor_vertex_count; ++v) {
                const photo_model_vertex* vertex = &list->actor_vertices[in->actor_vertex_first + v];
                unsigned z = photo_project_vertex(projection, &matrices[vertex->bone], vertex->position).depth;
                if (z > depth)
                    depth = z;
            }
            if (!depth) {
                markers[instance] = -1;
                continue;
            }
            marker = (int)(depth >> 2);
        }
        for (int index = 0; index < mesh->polygons; ++index) {
            const render_polygon* polygon = &mesh->cpu[index];
            int quad = (polygon->flags & RENDER_POLY_QUAD) != 0;
            photo_projected_vertex projected[4];
            unsigned sum = 0;
            for (int corner = 0; corner < 3 + quad; ++corner) {
                const float* position = polygon->position[corner];
                short vertex[3] = { (short)position[0], (short)position[1], (short)position[2] };
                projected[corner] = photo_project_vertex(projection, &matrices[polygon->bone[corner]], vertex);
                sum += projected[corner].depth;
            }
            int depth = quad ? (int)(sum >> 4) : (int)(((int64_t)projection->screen.zsf3 * sum) >> 12);
            int bucket = depth + polygon->actor_sort_offset;
            unsigned entry = (unsigned)instance << 16 | (unsigned)index;
            if (in->blend || (polygon->code & 2)) {
                /* Split records have both low model flags set. Their
                 * translucent sort is two-sided and uses no depth bias. */
                int bias = polygon->flags & RENDER_POLY_SPLIT ? 0 : polygon->bias;
                if (depth + bias >= 0x7c0)
                    continue;
                if (!(polygon->flags & (RENDER_POLY_DOUBLE_SIDED | RENDER_POLY_SPLIT))
                    && photo_project_area(projected[0].xy, projected[1].xy, projected[2].xy) <= 0)
                    continue;
                bucket = photo_project_clamp(bucket, 0, 0x7bf);
                if (bucket > marker)
                    marker = bucket;
                if (counts[1] == capacity)
                    return 0;
                translucent[counts[1]++] = ((uint64_t)(unsigned)bucket << 32) | entry;
            } else {
                if (depth + polygon->bias < 0x7c0 && bucket > marker)
                    marker = bucket;
                bucket += in->actor_bucket_shift + 0x10000;
                if (counts[0] == capacity)
                    return 0;
                opaque[counts[0]++] = ((uint64_t)(unsigned)(bucket > 0 ? bucket : 0) << 32) | entry;
            }
        }
        if (markers)
            markers[instance] = photo_project_clamp(marker, 0, 0x7bf);
    }
    return 1;
}

static int photo_compare_room_polygon(const void* a, const void* b)
{
    uint64_t x = ((const photo_room_polygon_key*)a)->order;
    uint64_t y = ((const photo_room_polygon_key*)b)->order;
    return x > y ? -1 : x < y;
}

static photo_room_marker* photo_room_markers;
static int photo_room_marker_count;

int render_photo_scene_original(void)
{
    if (!photo_lists || photo_scene_active)
        return 0;
    photo_scene_active = 1;
    return 1;
}

static int photo_compare_actor_key(const void* a, const void* b)
{
    uint64_t x = *(const uint64_t*)a, y = *(const uint64_t*)b;
    return x > y ? -1 : x < y;
}

static void photo_actor_world_matrix(const photo_matrix* pose, const photo_matrix* camera,
    const double inverse[3][3], render_transform* result)
{
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            double value = 0;
            for (int k = 0; k < 3; ++k)
                value += inverse[row][k] * (pose->m[k][col] / 4096.0);
            result->rotation[row][col] = (float)value;
        }
        double value = 0;
        for (int k = 0; k < 3; ++k)
            value += inverse[row][k] * ((double)pose->t[k] - camera->t[k]);
        result->translation[row] = (float)value;
    }
}

static int photo_fixed_inverse(const photo_matrix* matrix, double inverse[3][3])
{
    render_camera camera = {0};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            camera.rotation[r][c] = matrix->m[r][c] / 4096.0f;
    return render_camera_inverse(&camera, inverse);
}

/* A palette composed in the world is the same from everywhere, but for a bone that faces the camera (and what hangs on it). */
static void photo_actor_facing(const draw_list* held, const list_instance* in, const photo_projection* view, render_transform* transforms)
{
    const photo_bone_pose* pose = held->actor_poses + in->actor_pose_first;
    int facing = 0;
    for (int i = 0; i < in->actor_pose_inherited + in->bones; ++i)
        facing |= pose[i].view_tag >= 7;
    if (!facing)
        return;
    render_camera camera = held->camera;
    render_transform old[RENDER_MAX_BONES], moved[RENDER_MAX_BONES];
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c)
            camera.rotation[r][c] = view->camera.m[r][c] / 4096.0f;
        camera.translation[r] = (float)view->camera.t[r];
    }
    if (!photo_world_pose(pose, in->actor_pose_inherited, in->bones, &held->camera, NULL, old)
        || !photo_world_pose(pose, in->actor_pose_inherited, in->bones, &camera, NULL, moved))
        return;
    for (int b = 0; b < in->bones; ++b)
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c)
                transforms[b].rotation[r][c] += moved[b].rotation[r][c] - old[b].rotation[r][c];
            transforms[b].translation[r] += moved[b].translation[r] - old[b].translation[r];
        }
}

static void photo_actor_palette(const draw_list* held, const list_instance* in,
    const photo_projection* view, const double moved_inverse[3][3], render_transform* transforms)
{
    if (in->actor_in_world) {
        photo_actor_facing(held, in, view, transforms);
        return;
    }
    photo_matrix matrices[RENDER_MAX_BONES];
    double held_inverse[3][3];
    const photo_matrix* old_camera = &in->actor_projection.camera;
    if (!photo_actor_matrices(held, in, view, matrices) || !photo_fixed_inverse(old_camera, held_inverse))
        return;
    for (int b = 0; b < in->bones; ++b) {
        render_transform old, moved;
        photo_actor_world_matrix(&held->actor_matrices[in->actor_matrix_first + b], old_camera, held_inverse, &old);
        photo_actor_world_matrix(&matrices[b], &view->camera, moved_inverse, &moved);
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c)
                transforms[b].rotation[r][c] += moved.rotation[r][c] - old.rotation[r][c];
            transforms[b].translation[r] += moved.translation[r] - old.translation[r];
        }
    }
}

int render_photo_move_actors(uint32_t id, const photo_projection* view, int hide, int attachments, int* opaque_bucket,
    photo_room_marker** markers)
{
    *opaque_bucket = -1;
    *markers = NULL;
    const draw_list* held = photo_lists ? &photo_lists[list_slot(id)] : NULL;
    if (!photo_scene_active || !held || held->id != id || !held->rules.objects || !held->count
        || photo_moved_actors[list_slot(id)])
        return -1;
    int polygons = 0;
    for (int i = 0; i < held->count; ++i) {
        const mesh_slot* mesh = lookup(held->instances[i].mesh);
        if (!mesh || mesh->polygons > INT32_MAX - polygons)
            return -1;
        polygons += mesh->polygons;
    }
    if (!polygons)
        return -1;
    double moved_inverse[3][3];
    if (!photo_fixed_inverse(&view->camera, moved_inverse))
        return -1;

    int result = -1, used[2];
    uint64_t* opaque = malloc((size_t)polygons * sizeof *opaque);
    uint64_t* translucent = malloc((size_t)polygons * sizeof *translucent);
    int* bounds = malloc((size_t)held->count * sizeof *bounds);
    draw_list* moved = calloc(1, sizeof *moved);
    if (!moved || !opaque || !translucent || !bounds
        || !render_photo_actor_keys(id, view, opaque, translucent, polygons, used, bounds, held->count))
        goto done;

    moved->id = held->id;
    moved->serial = held->serial;
    moved->camera = held->camera;
    moved->rules = held->rules;
    render_rules_free_camera(&moved->rules);
    moved->count = moved->capacity = held->count;
    moved->transform_count = moved->transform_capacity = held->transform_count;
    moved->instances = malloc((size_t)moved->count * sizeof *moved->instances);
    moved->transforms = malloc((size_t)moved->transform_count * sizeof *moved->transforms);
    if (!moved->instances || !moved->transforms)
        goto done;
    memcpy(moved->instances, held->instances, (size_t)held->count * sizeof *held->instances);
    memcpy(moved->transforms, held->transforms, (size_t)held->transform_count * sizeof *held->transforms);
    for (int i = 0; i < held->count; ++i) {
        list_instance* in = &moved->instances[i];
        unsigned mask = in->actor_slot == 0 ? 1u : 2u;
        if (bounds[i] < 0 || (in->actor_slot >= 0 && (hide & mask) && (!in->actor_attachment || attachments))) {
            bounds[i] = -1;
            in->mesh = 0;
            continue;
        }
        if (bounds[i] > *opaque_bucket)
            *opaque_bucket = bounds[i];
        photo_actor_palette(held, in, view, moved_inverse, moved->transforms + in->first);
    }

    int active[2] = {0, 0};
    for (int i = 0; i < used[0]; ++i)
        if (bounds[(opaque[i] >> 16) & 0xffff] >= 0)
            opaque[active[0]++] = opaque[i];
    for (int i = 0; i < used[1]; ++i)
        if (bounds[(translucent[i] >> 16) & 0xffff] >= 0)
            translucent[active[1]++] = translucent[i];
    used[0] = active[0];
    used[1] = active[1];
    if (held->order_used || (id >= PHOTO_ACTOR_LIST && pc_native_actor_order)) {
        qsort(opaque, (size_t)used[0], sizeof *opaque, photo_compare_actor_key);
        moved->order = malloc((size_t)used[0] * sizeof *moved->order);
        if (!moved->order && used[0])
            goto done;
        moved->order_used = moved->order_capacity = used[0];
        for (int i = 0; i < used[0]; ++i)
            moved->order[i] = (uint32_t)opaque[i];
    }
    if (used[1]) {
        moved->translucent = malloc((size_t)used[1] * sizeof *moved->translucent);
        moved->translucent_flags = calloc((size_t)used[1], sizeof *moved->translucent_flags);
        *markers = malloc((size_t)used[1] * sizeof **markers);
        if (!moved->translucent || !moved->translucent_flags || !*markers)
            goto done;
        moved->translucent_used = moved->translucent_capacity = used[1];
    }
    qsort(translucent, (size_t)used[1], sizeof *translucent, photo_compare_actor_key);
    result = 0;
    for (int i = 0; i < used[1]; ++i) {
        int bucket = (int)(translucent[i] >> 32);
        if (!result || (*markers)[result - 1].bucket != bucket)
            (*markers)[result++] = (photo_room_marker){bucket, i, 0};
        ++(*markers)[result - 1].count;
        moved->translucent[i] = (uint32_t)translucent[i];
    }
    photo_moved_actors[list_slot(id)] = moved;
    moved = NULL;

done:
    if (moved) {
        photo_list_free(moved);
        free(moved);
    }
    if (result < 0) {
        free(*markers);
        *markers = NULL;
    }
    free(bounds);
    free(translucent);
    free(opaque);
    return result;
}

/* Native effect patches retain every cell, including ones outside the
 * original depth range. Evaluate their corners with the same Q12 camera
 * arithmetic used by the retained room. */
int render_photo_effect_depth(uint32_t id, int entry, const photo_projection* view)
{
    const draw_list* list = photo_lists ? &photo_lists[list_slot(id)] : NULL;
    if (!list || list->id != id || entry < 0 || entry >= list->translucent_used
        || list->rules.effects != RENDER_EFFECTS_OVERLAY)
        return -1;
    uint32_t polygon = list->translucent[entry];
    unsigned instance = polygon >> 16;
    if (instance >= (unsigned)list->count)
        return -1;
    const list_instance* in = &list->instances[instance];
    const mesh_slot* mesh = lookup(in->mesh);
    polygon &= 0xffff;
    if (!mesh || polygon >= (unsigned)mesh->polygons)
        return -1;
    const render_polygon* face = &mesh->cpu[polygon];
    int count = face->flags & RENDER_POLY_QUAD ? 4 : 3, sum = 0;
    for (int c = 0; c < count; ++c) {
        if (face->bone[c] >= in->bones)
            return -1;
        const render_transform* tr = &list->transforms[in->first + face->bone[c]];
        double z = view->camera.t[2];
        for (int i = 0; i < 3; ++i) {
            double world = tr->translation[i];
            for (int k = 0; k < 3; ++k)
                world += tr->rotation[i][k] * face->position[c][k];
            z += view->camera.m[2][i] * world / 4096.0;
        }
        /* Native meshes store the inverse-projected world points as float.
         * Keep an integral fixed depth integral after that round trip. */
        if (fabs(z - round(z)) < 0.0001)
            z = round(z);
        sum += (int)fmax(0.0, fmin(floor(z), 65535.0)) >> 2;
    }
    return sum / count;
}

int render_photo_is_actor_shadow(uint32_t room, uint32_t list, int first)
{
    if (!photo_scene_active || !list || first < 0)
        return 0;
    const draw_list* held_room = &photo_lists[list_slot(room)];
    const draw_list* held_list = &photo_lists[list_slot(list)];
    if (held_room->id != room || held_list->id != list || held_list->rules.effects != RENDER_EFFECTS_SHADOWS
        || first >= held_list->translucent_used)
        return 0;
    unsigned instance = held_list->translucent[first] >> 16;
    if (instance >= (unsigned)held_list->count)
        return 0;
    for (int i = 0; i < held_room->shadow_candidate_count; ++i)
        if (held_room->shadow_candidates[i].mesh == held_list->instances[instance].mesh)
            return 1;
    return 0;
}

uint32_t render_photo_move_shadows(uint32_t room, const photo_projection* view, int hide,
    photo_room_marker** markers, int* count)
{
    *markers = NULL;
    *count = 0;
    if (!photo_scene_active || !room || photo_moved_shadows.id)
        return 0;
    const draw_list* held = &photo_lists[list_slot(room)];
    if (held->id != room || !held->shadow_candidate_count)
        return 0;
    int faces = 0;
    for (int i = 0; i < held->shadow_candidate_count; ++i) {
        const mesh_slot* mesh = lookup(held->shadow_candidates[i].mesh);
        if (!mesh || mesh->polygons > INT32_MAX - faces)
            return 0;
        faces += mesh->polygons;
    }
    if (!faces)
        return 0;

    uint64_t* keys = malloc((size_t)faces * sizeof *keys);
    if (!keys)
        return 0;
    int used = render_photo_shadow_keys(room, view, hide, keys, faces);
    if (used <= 0) {
        free(keys);
        return 0;
    }
    draw_list* moved = &photo_moved_shadows;
    moved->camera = held->camera;
    moved->rules.effects = RENDER_EFFECTS_SHADOWS;
    moved->rules.far_bucket = 1 << 20;
    moved->rules.lod_bucket = INT32_MAX;
    for (int i = 0; i < held->shadow_candidate_count; ++i) {
        const shadow_candidate* shadow = &held->shadow_candidates[i];
        render_instance instance = {.mesh = shadow->mesh};
        memcpy(instance.rotation, shadow->transform.rotation, sizeof instance.rotation);
        memcpy(instance.translation, shadow->transform.translation, sizeof instance.translation);
        list_add_instance(moved, &instance, 0);
    }
    moved->translucent = malloc((size_t)used * sizeof *moved->translucent);
    moved->translucent_flags = malloc((size_t)used * sizeof *moved->translucent_flags);
    *markers = malloc((size_t)used * sizeof **markers);
    if (!moved->translucent || !moved->translucent_flags || !*markers || moved->count != held->shadow_candidate_count) {
        photo_list_free(moved);
        free(*markers);
        *markers = NULL;
        free(keys);
        return 0;
    }
    qsort(keys, (size_t)used, sizeof *keys, photo_compare_actor_key);
    moved->translucent_used = moved->translucent_capacity = used;
    for (int i = 0; i < used; ++i) {
        int bucket = (int)(keys[i] >> 32);
        moved->translucent[i] = (uint32_t)keys[i];
        moved->translucent_flags[i] = RENDER_TRANSLUCENT_DECIDED;
        if (!*count || (*markers)[*count - 1].bucket != bucket)
            (*markers)[(*count)++] = (photo_room_marker){bucket, i, 0};
        ++(*markers)[*count - 1].count;
    }
    free(keys);
    moved->id = PHOTO_ACTOR_LIST + PHOTO_ACTOR_FRAMES;
    return moved->id;
}

void render_photo_scene_end(void)
{
    photo_scene_active = 0;
    for (int i = 0; i < PHOTO_LIST_COUNT; ++i) {
        if (photo_moved_actors[i]) {
            photo_list_free(photo_moved_actors[i]);
            free(photo_moved_actors[i]);
            photo_moved_actors[i] = NULL;
        }
    }
    photo_list_free(&photo_moved_room);
    photo_list_free(&photo_moved_shadows);
    free(photo_room_markers);
    photo_room_markers = NULL;
    photo_room_marker_count = 0;
}

int render_photo_scene_begin(uint32_t id, const photo_room_projection* view, const photo_room_selection* selection,
    const photo_room_marker** markers)
{
    *markers = NULL;
    if (!photo_lists || !id || photo_scene_active)
        return -1;
    const draw_list* held = &photo_lists[list_slot(id)];
    if (held->id != id || !held->room_candidate_count)
        return -1;
    int max_groups = held->room_candidate_count, max_polygons = 0;
    for (int i = 0; i < max_groups; ++i) {
        const mesh_slot* mesh = lookup(held->room_candidates[i].mesh);
        if (!mesh || mesh->polygons > INT32_MAX - max_polygons)
            return -1;
        max_polygons += mesh->polygons;
    }
    if (!max_polygons)
        return -1;
    render_instance* instances = malloc((size_t)max_groups * sizeof *instances);
    unsigned* groups = malloc((size_t)max_groups * sizeof *groups);
    photo_room_polygon_key* keys = malloc((size_t)max_polygons * sizeof *keys);
    int result = -1;
    if (!instances || !groups || !keys)
        goto done;
    int n = render_photo_room_instances(id, view, selection, instances, max_groups);
    int listed = render_photo_room_groups(id, &view->projection.camera, selection, groups, max_groups);
    int used = render_photo_room_keys(id, view, selection, keys, max_polygons);
    if (n < 0 || n != listed || used < 0)
        goto done;

    int translucent = 0;
    for (int i = 0; i < used; ++i)
        if (keys[i].translucent)
            keys[translucent++] = keys[i];
    qsort(keys, (size_t)translucent, sizeof *keys, photo_compare_room_polygon);
    draw_list* moved = &photo_moved_room;
    moved->id = id;
    moved->serial = held->serial;
    moved->camera = held->camera;
    moved->rules = held->rules;
    render_rules_free_camera(&moved->rules);
    memcpy(moved->tint, held->tint, sizeof moved->tint);
    memcpy(moved->uv_effects, held->uv_effects, sizeof moved->uv_effects);
    moved->uv_effect_count = held->uv_effect_count;
    for (int i = 0; i < n; ++i)
        list_add_instance(moved, &instances[i], 0);
    if (moved->count != n)
        goto done;

    if (translucent) {
        moved->translucent = malloc((size_t)translucent * sizeof *moved->translucent);
        moved->translucent_flags = malloc((size_t)translucent * sizeof *moved->translucent_flags);
        photo_room_markers = malloc((size_t)translucent * sizeof *photo_room_markers);
        if (!moved->translucent || !moved->translucent_flags || !photo_room_markers)
            goto done;
    }
    moved->translucent_used = moved->translucent_capacity = translucent;
    for (int i = 0; i < translucent; ++i) {
        uint64_t key = keys[i].order;
        int group = (key >> 16) & 0xffff;
        int instance = 0;
        while (instance < n && groups[instance] != (unsigned)group)
            ++instance;
        if (instance == n)
            goto done;
        moved->translucent[i] = (uint32_t)instance << 16 | (key & 0xffff);
        moved->translucent_flags[i] = RENDER_TRANSLUCENT_DECIDED | (keys[i].halve ? RENDER_TRANSLUCENT_HALVE : 0);
        int bucket = (int)(key >> 32);
        if (!photo_room_marker_count || photo_room_markers[photo_room_marker_count - 1].bucket != bucket)
            photo_room_markers[photo_room_marker_count++] = (photo_room_marker){bucket, i, 0};
        ++photo_room_markers[photo_room_marker_count - 1].count;
    }
    photo_scene_active = 1;
    *markers = photo_room_markers;
    result = photo_room_marker_count;

done:
    if (result < 0)
        render_photo_scene_end();
    free(keys);
    free(groups);
    free(instances);
    return result;
}
