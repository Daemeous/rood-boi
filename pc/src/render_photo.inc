/* Renderer-owned photo checkpoint. Lists contain palettes and camera/projection
 * data for the picture already drawn, not the game frame at the pause boundary.
 * Deep copies are necessary: photo renders reuse both list IDs and ring slots. */
#include "photo_effects.h"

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

void render_list_room_candidate(uint32_t id, unsigned group, unsigned flags, const render_instance* instance)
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
    out->mesh = instance->mesh;
    memcpy(out->transform.rotation, instance->rotation, sizeof out->transform.rotation);
    memcpy(out->transform.translation, instance->translation, sizeof out->transform.translation);
    out->bias = instance->bias;
    out->subdivision_level = instance->subdivision_level;
}

/* A disc with zero visible faces has no live draw marker. Attach it to
 * the room so a scene checkpoint still owns its complete mesh and pose. */
void render_list_shadow_candidate(uint32_t id, render_mesh mesh, const render_transform* transform, int actor)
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
    list->shadow_candidates[list->shadow_candidate_count++] = (shadow_candidate){ mesh, *transform, actor };
}

void render_list_add_actor(uint32_t id, const render_instance* instance, int bucket_shift)
{
    draw_list* list = find_list(id);
    if (!list)
        return;
    int index = list->count;
    render_list_add(id, instance);
    if (list->count > index)
        list->instances[index].actor_bucket_shift = bucket_shift;
}

static void photo_list_free(draw_list* list)
{
    free(list->shadow_candidates);
    free(list->room_candidates);
    free(list->instances);
    free(list->transforms);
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
