/* Fixed-point transform evaluation from the actor chain in actor_prepare.c.
 * The projection owns its view inputs, so evaluation does not read game
 * state or use the live GTE registers. */
#include "fixed_angle.h"

extern int vs_gte_rsqrt(int) __attribute__((weak));

static void photo_pose_yxz(const int turns[3], short m[3][3])
{
    int sx = vs_core_mathSineQ12(turns[0]), cx = vs_core_mathCosineQ12(turns[0]);
    int sy = 2 * vs_core_mathSineQ12(turns[1]), cy = 2 * vs_core_mathCosineQ12(turns[1]);
    int sz = 2 * vs_core_mathSineQ12(turns[2]), cz = 2 * vs_core_mathCosineQ12(turns[2]);
    int sy_sz = (sy * sz) >> 12, cy_sz = (cy * sz) >> 12;
    int sy_cz = (sy * cz) >> 12, cy_cz = (cy * cz) >> 12;
    m[0][0] = (((sx * sy_sz) >> 12) + cy_cz) >> 2;
    m[0][1] = (((sx * sy_cz) >> 12) - cy_sz) >> 2;
    m[0][2] = (cx * sy) >> 13;
    m[1][0] = (cx * sz) >> 13;
    m[1][1] = (cx * cz) >> 13;
    m[1][2] = -sx;
    m[2][0] = (((sx * cy_sz) >> 12) - sy_cz) >> 2;
    m[2][1] = (((sx * cy_cz) >> 12) + sy_sz) >> 2;
    m[2][2] = (cx * cy) >> 13;
}

static void photo_pose_view_rotation(const photo_bone_pose* pose,
    const photo_projection* view, short rotation[3][3])
{
    int turns[3] = { pose->pitch, 0, 0 };
    if (pose->view_tag == 7)
        turns[0] = view->angles[0];
    int dx = view->eye[0] - pose->pivot[0], dz = view->eye[2] - pose->pivot[2];
    turns[1] = -vs_core_mathAtan2Angle(dz, dx);
    if (pose->view_tag == 8) {
        unsigned horizontal_squared = (unsigned)dx * dx + (unsigned)dz * dz;
        int distance = vs_gte_rsqrt((int)horizontal_squared);
        turns[2] = vs_core_mathAtan2Angle(view->eye[1] - pose->pivot[1], distance);
    }
    for (int axis = 0; axis < 3; ++axis)
        turns[axis] &= 4095;
    photo_pose_yxz(turns, rotation);
}

static void photo_scale_pose_rotation(short m[3][3], const short scale[3])
{
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            m[row][col] = (short)(((int)m[row][col] * scale[col]) >> 12);
}

static void photo_compose_pose_rotation(const short left[3][3], const short right[3][3], short out[3][3])
{
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) {
            int64_t coefficient = 0;
            for (int k = 0; k < 3; ++k)
                coefficient += (int)left[row][k] * right[k][col];
            out[row][col] = (short)(coefficient >> 12);
        }
}

static int photo_evaluate_actor_pose(const photo_bone_pose* pose, int inherited, int bones,
    const photo_projection* view, photo_matrix* out)
{
    int count = inherited + bones;
    photo_matrix rotation_chain[count];
    photo_matrix draw_chain[count];
    const photo_matrix zero = {0};
    for (int bone = 0; bone < count; ++bone) {
        const photo_bone_pose* local = &pose[bone];
        int t_parent = local->translation_parent, r_parent = local->rotation_parent;
        if (t_parent < PHOTO_POSE_ZERO || t_parent >= bone || r_parent < PHOTO_POSE_ZERO || r_parent >= bone)
            return 0;
        const photo_matrix* position = t_parent == PHOTO_POSE_ZERO ? &zero :
            t_parent == PHOTO_POSE_VIEW ? &view->camera : &draw_chain[t_parent];
        const photo_matrix* rotation = r_parent == PHOTO_POSE_ZERO ? &zero :
            r_parent == PHOTO_POSE_VIEW ? &view->camera :
            local->rotation_uses_draw ? &draw_chain[r_parent] : &rotation_chain[r_parent];
        short local_rotation[3][3];
        memcpy(local_rotation, local->rotation, sizeof local_rotation);
        if (local->view_tag >= 7 && local->view_tag <= 9) {
            if (!view->has_pose_view || (local->view_tag == 8 && !vs_gte_rsqrt))
                return 0;
            photo_pose_view_rotation(local, view, local_rotation);
        }

        photo_matrix* next = &rotation_chain[bone];
        next->pad = 0;
        for (int row = 0; row < 3; ++row) {
            int64_t translation = 0;
            for (int k = 0; k < 3; ++k)
                translation += (int)position->m[row][k] * local->translation[k];
            next->t[row] = (int)((int64_t)position->t[row] + (translation >> 12));
        }
        photo_compose_pose_rotation(rotation->m, local_rotation, next->m);
        if (local->has_post_rotation) {
            memcpy(local_rotation, next->m, sizeof local_rotation);
            photo_compose_pose_rotation(local_rotation, local->post_rotation, next->m);
        }
        photo_scale_pose_rotation(next->m, local->scale[0]);
        photo_scale_pose_rotation(next->m, local->scale[1]);
        draw_chain[bone] = *next;
        photo_scale_pose_rotation(draw_chain[bone].m, local->draw_scale);
    }
    memcpy(out, draw_chain + inherited, (size_t)bones * sizeof *out);
    return 1;
}
