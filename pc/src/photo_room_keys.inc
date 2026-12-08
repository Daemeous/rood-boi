/* The room's pre-camera transform and its polygon rules, from
 * room_group_matrices.zig and room_geometry.c. */
#include "blend_style.h"

static photo_matrix photo_room_matrix(const room_candidate* group, const photo_room_projection* view)
{
    const photo_room_pose* pose = &group->pose;
    const photo_matrix* camera = &view->projection.camera;
    photo_matrix result = {0};
    for (int row = 0; row < 3; ++row) {
        int64_t value = 0;
        for (int axis = 0; axis < 3; ++axis)
            value += (int)camera->m[row][axis] * pose->position[axis];
        result.t[row] = (int)((int64_t)view->frame_translation[row] + (value >> 12));
    }
    if (group->flags & 0x400) {
        int roll = view->projection.angles[2];
        int sine = (int)((unsigned)vs_core_mathSineQ12(roll) * view->far_scale) >> 12;
        int cosine = (int)((unsigned)vs_core_mathCosineQ12(roll) * view->far_scale) >> 12;
        result.m[0][0] = result.m[1][1] = cosine;
        result.m[0][1] = -sine;
        result.m[1][0] = sine;
        result.m[2][2] = view->far_scale;
        result.m[0][2] = pose->fixed_axes[0];
        result.m[1][2] = pose->fixed_axes[1];
        result.m[2][0] = pose->fixed_axes[2];
        result.m[2][1] = pose->fixed_axes[3];
    } else {
        const int angles[3] = {pose->angles[0], pose->angles[1], pose->angles[2]};
        short local[3][3];
        photo_pose_yxz(angles, local);
        photo_compose_pose_rotation(camera->m, local, result.m);
    }
    return result;
}

int render_photo_room_instances(uint32_t id, const photo_room_projection* view,
    const photo_room_selection* selection, render_instance* instances, int capacity)
{
    if (!id || !photo_lists || capacity < 0 || (capacity && !instances))
        return -1;
    const draw_list* list = &photo_lists[id % LIST_RING];
    if (list->id != id || !list->room_candidate_count)
        return -1;
    render_camera fixed = {0};
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            fixed.rotation[row][col] = view->projection.camera.m[row][col] / 4096.0f;
    double inverse[3][3];
    if (!render_camera_inverse(&fixed, inverse))
        return -1;
    unsigned facing = photo_room_facing(view->projection.camera.m[2], selection->cutaway && !selection->whole);
    int count = 0;
    for (int i = 0; i < list->room_candidate_count; ++i) {
        const room_candidate* group = &list->room_candidates[i];
        if (!photo_room_group_kept(group, list, selection, facing))
            continue;
        if (count == capacity)
            return -1;
        render_instance* instance = &instances[count++];
        *instance = (render_instance){
            .mesh = group->mesh, .bias = group->bias, .subdivision_level = group->subdivision_level,
            .blend_effect = group->traits & PHOTO_ROOM_SAVE_POINT ? PC_BLEND_EFFECT_SAVE_POINT : 0,
        };
        const photo_room_pose* pose = &group->pose;
        /* Unsnapped groups with no local turn use their authored origin,
         * avoiding seams where adjacent groups share an edge. */
        if (!pc_vertex_snap && !(group->flags & 0x400)
            && !(pose->angles[0] | pose->angles[1] | pose->angles[2])) {
            for (int row = 0; row < 3; ++row) {
                instance->rotation[row][row] = 1;
                instance->translation[row] = pose->position[row];
            }
            continue;
        }
        photo_matrix matrix = photo_room_matrix(group, view);
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) {
                double coefficient = 0;
                for (int axis = 0; axis < 3; ++axis)
                    coefficient += inverse[row][axis] * (matrix.m[axis][col] / 4096.0);
                instance->rotation[row][col] = (float)coefficient;
            }
            double translation = 0;
            for (int axis = 0; axis < 3; ++axis)
                translation += inverse[row][axis] * ((double)matrix.t[axis] - view->projection.camera.t[axis]);
            instance->translation[row] = (float)translation;
        }
    }
    return count;
}

static int photo_room_poly_visible(const photo_projected_vertex vertices[4], int count, const int clip[4])
{
    int left = 1, top = 1, right = 1, bottom = 1;
    for (int i = 0; i < count; ++i) {
        int x = (short)vertices[i].xy, y = (short)(vertices[i].xy >> 16);
        left &= x < clip[0], top &= y < clip[1];
        right &= x >= clip[2], bottom &= y >= clip[3];
    }
    return !(left || top || right || bottom);
}

int render_photo_room_keys(uint32_t id, const photo_room_projection* view,
    const photo_room_selection* selection, photo_room_polygon_key* keys, int capacity)
{
    if (!id || !photo_lists || view->far_bucket <= view->near_bucket)
        return -1;
    const draw_list* list = &photo_lists[id % LIST_RING];
    if (list->id != id || !list->room_candidate_count)
        return -1;
    render_rules opaque_rules = list->rules;
    render_rules_free_camera(&opaque_rules);
    unsigned facing = photo_room_facing(view->projection.camera.m[2], selection->cutaway && !selection->whole);
    int used = 0;
    for (int i = 0; i < list->room_candidate_count; ++i) {
        const room_candidate* group = &list->room_candidates[i];
        if (!photo_room_group_kept(group, list, selection, facing))
            continue;
        const mesh_slot* mesh = lookup(group->mesh);
        if (!mesh || mesh->polygons > 65536)
            return -1;
        photo_matrix matrix = photo_room_matrix(group, view);
        for (int p = 0; p < mesh->polygons; ++p) {
            const render_polygon* polygon = &mesh->cpu[p];
            int quad = (polygon->flags & RENDER_POLY_QUAD) != 0;
            int sided = (polygon->flags & RENDER_POLY_DOUBLE_SIDED) != 0;
            int semi = (polygon->code & 2) != 0;
            photo_projected_vertex projected[4];
            unsigned far = 0;
            for (int c = 0; c < 3 + quad; ++c) {
                const float* v = polygon->position[c];
                const short vertex[3] = {(short)v[0], (short)v[1], (short)v[2]};
                projected[c] = photo_project_vertex(&view->projection, &matrix, vertex);
                if (projected[c].depth > far)
                    far = projected[c].depth;
            }
            int area = photo_project_area(projected[0].xy, projected[1].xy, projected[2].xy);
            if (quad && area < 0 && !sided)
                area = photo_project_area(projected[3].xy, projected[2].xy, projected[1].xy);
            if (area < 0 && !sided)
                continue;
            if (!quad && area < 0)
                area = -area;
            if (semi && !photo_room_poly_visible(projected, 3 + quad, view->clip))
                continue;
            int depth = (int)(far >> 2);
            int bucket = depth + group->bias;
            if (!semi && (depth < opaque_rules.near_bucket || bucket < opaque_rules.near_bucket
                    || bucket >= opaque_rules.far_bucket))
                continue;
            int split = list->rules.subdivision && (unsigned)area >= 0x200
                && group->subdivision_level > (int)(far >> 9);
            if (semi) {
                if (depth < view->near_bucket)
                    continue;
                if (!split && (bucket < view->near_bucket || bucket >= view->far_bucket))
                    continue;
                bucket = photo_project_clamp(bucket, view->near_bucket, view->far_bucket - 1);
            }
            if (used == capacity)
                return -1;
            keys[used++] = (photo_room_polygon_key){
                .order = ((uint64_t)(unsigned)(bucket > 0 ? bucket : 0) << 32) | (group->group << 16) | (unsigned)p,
                .translucent = semi, .halve = !split && bucket >= (semi ? view->lod_bucket : opaque_rules.lod_bucket),
            };
        }
    }
    return used;
}
