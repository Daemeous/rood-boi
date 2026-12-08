/* Renderer-owned photo checkpoint. Lists contain palettes and camera/projection
 * data for the picture already drawn, not the game frame at the pause boundary.
 * Deep copies are necessary: photo renders reuse both list IDs and ring slots. */
#include "photo_effects.h"
#include "photo_room.h"

static int camera_inverse(const render_camera* cam, double inv[3][3]);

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
    if (view->screen.h <= 0 || !camera_inverse(&camera, inverse))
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
static draw_list* photo_lists;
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
    if (list->room_candidate_count == list->room_candidate_capacity) {
        int capacity = list->room_candidate_capacity ? list->room_candidate_capacity * 2 : 64;
        room_candidate* grown = realloc(list->room_candidates, (size_t)capacity * sizeof *grown);
        if (!grown)
            return;
        list->room_candidates = grown;
        list->room_candidate_capacity = capacity;
    }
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
    if (list->shadow_candidate_count == list->shadow_candidate_capacity) {
        int capacity = list->shadow_candidate_capacity ? list->shadow_candidate_capacity * 2 : 16;
        shadow_candidate* grown = realloc(list->shadow_candidates, (size_t)capacity * sizeof *grown);
        if (!grown)
            return;
        list->shadow_candidates = grown;
        list->shadow_candidate_capacity = capacity;
    }
    shadow_candidate* candidate = &list->shadow_candidates[list->shadow_candidate_count++];
    *candidate = (shadow_candidate){ .mesh = mesh, .transform = *transform, .actor = actor };
    memcpy(candidate->pose, pose, sizeof candidate->pose);
}

void render_list_add_actor(uint32_t id, const render_instance* instance, int bucket_shift,
    const photo_projection* projection, const photo_matrix* matrices,
    const photo_model_vertex* vertices, int vertex_count,
    const photo_bone_pose* pose, int inherited)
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
    int first = list->actor_matrix_count;
    int end = first + in->bones;
    if (end > list->actor_matrix_capacity) {
        int capacity = list->actor_matrix_capacity * 2;
        if (capacity < end)
            capacity = end;
        photo_matrix* grown = realloc(list->actor_matrices, (size_t)capacity * sizeof *grown);
        if (!grown)
            return;
        list->actor_matrices = grown;
        list->actor_matrix_capacity = capacity;
    }
    int vertex_first = list->actor_vertex_count;
    int vertex_end = vertex_first + vertex_count;
    if (vertex_end > list->actor_vertex_capacity) {
        int capacity = list->actor_vertex_capacity * 2;
        if (capacity < vertex_end)
            capacity = vertex_end;
        photo_model_vertex* grown = realloc(list->actor_vertices, (size_t)capacity * sizeof *grown);
        if (!grown)
            return;
        list->actor_vertices = grown;
        list->actor_vertex_capacity = capacity;
    }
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
        if (pose_end > list->actor_pose_capacity) {
            int capacity = list->actor_pose_capacity * 2;
            if (capacity < pose_end)
                capacity = pose_end;
            photo_bone_pose* grown = realloc(list->actor_poses, (size_t)capacity * sizeof *grown);
            if (!grown)
                return;
            list->actor_poses = grown;
            list->actor_pose_capacity = capacity;
        }
        memcpy(list->actor_poses + pose_first, pose, (size_t)pose_count * sizeof *pose);
        in->actor_pose_first = pose_first;
        in->actor_pose_inherited = inherited;
        list->actor_pose_count = pose_end;
    }
}

static void photo_list_free(draw_list* list)
{
    free(list->shadow_candidates);
    free(list->room_candidates);
    free(list->instances);
    free(list->transforms);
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
    if (photo_lists) {
        for (int i = 0; i < LIST_RING; ++i)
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

int render_photo_mark(void)
{
    render_photo_drop();
    photo_lists = calloc(LIST_RING, sizeof *photo_lists);
    if (!photo_lists)
        return 0;
    for (int i = 0; i < LIST_RING; ++i) {
        const draw_list* src = &lists[i];
        draw_list* dst = &photo_lists[i];
        *dst = *src;
        dst->shadow_candidates = NULL;
        dst->room_candidates = NULL;
        dst->instances = NULL;
        dst->transforms = NULL;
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
    for (int i = 0; i < LIST_RING; ++i) {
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
    photo_list_serial = frame_serial;
    return 1;

failed:
    free(map);
    render_photo_drop();
    return 0;
}
void render_photo_restore(void)
{
    if (!photo_lists)
        return;
    for (int i = 0; i < LIST_RING; ++i) {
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

int render_photo_actor_keys(uint32_t id, const photo_projection* moved,
    uint64_t* opaque, uint64_t* translucent, int capacity, int counts[2], int* markers, int marker_capacity)
{
    counts[0] = counts[1] = 0;
    if (!id || !photo_lists)
        return 0;
    const draw_list* list = &photo_lists[id % LIST_RING];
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
            for (int v = 0; v < in->actor_vertex_count; ++v) {
                const photo_model_vertex* vertex = &list->actor_vertices[in->actor_vertex_first + v];
                int bucket = photo_project_vertex(projection, &matrices[vertex->bone], vertex->position).depth >> 2;
                if (bucket > marker)
                    marker = bucket;
            }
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
