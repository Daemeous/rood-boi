/* Fixed-point transform evaluation from the actor chain in actor_prepare.c.
 * The projection owns its view inputs, so evaluation does not read game
 * state or use the live GTE registers. At the end the same chain in the world, in floating point (photo_world_pose). */
#include "fixed_angle.h"
#include <math.h>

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

typedef double turn3[3][3];
static void turn_product(const turn3 a, const turn3 b, turn3 out)
{
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
}
/* The turn of an operand: of its angles where it has them (vs_core_mathBuildEulerRotationMatrixQuadrant's order). */
static void pose_turn(const photo_bone_pose* bone, turn3 out)
{
    static double sines[4096 + 1024];
    if (!sines[1024])
        for (int i = 0; i < 4096 + 1024; i++)
            sines[i] = sin(i * (3.14159265358979323846 / 2048.0));
    if (!bone->has_turns) {
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++)
                out[r][c] = bone->rotation[r][c] / 4096.0;
        return;
    }
    const double sx = sines[bone->turns[0]], cx = sines[bone->turns[0] + 1024], sy = sines[bone->turns[1]], cy = sines[bone->turns[1] + 1024],
                 sz = sines[bone->turns[2]], cz = sines[bone->turns[2] + 1024];
    const turn3 m = { { cy * cz, sy * sx * cz - sz * cx, sy * cx * cz + sz * sx }, { cy * sz, sy * sx * sz + cx * cz, sy * cx * sz - sx * cz },
        { -sy, cy * sx, cy * cx } };
    memcpy(out, m, sizeof m);
}
/* A bone that faces the camera (view_tag 7-9, as vs_actors_drawActorModel turns it: vs_core_mathRotationYXZ's order), to the view drawn. */
static int pose_facing(const photo_bone_pose* bone, const render_camera* v, turn3 out)
{
    double eye[3], det = 0;
    for (int a = 0; a < 3; a++) {
        const int b = (a + 1) % 3, c = (a + 2) % 3;
        eye[a] = 0;
        for (int k = 0; k < 3; k++) { /* (the eye: -(rotation^-1) * translation, by cofactors) */
            const int i = (k + 1) % 3, j = (k + 2) % 3;
            const double cofactor = (double)v->rotation[i][b] * v->rotation[j][c] - (double)v->rotation[i][c] * v->rotation[j][b];
            eye[a] -= cofactor * v->translation[k];
            if (!a)
                det += cofactor * v->rotation[k][0];
        }
    }
    if (fabs(det) < 1e-12)
        return 0;
    const double dx = eye[0] / det - bone->pivot[0], dy = eye[1] / det - bone->pivot[1], dz = eye[2] / det - bone->pivot[2];
    const double x = bone->view_tag == 7 ? atan2(-v->rotation[2][1], hypot(v->rotation[2][0], v->rotation[2][2]))
                                         : bone->pitch * (3.14159265358979323846 / 2048.0);
    const double y = -atan2(dz, dx), z = bone->view_tag == 8 ? atan2(dy, hypot(dx, dz)) : 0;
    const double sx = sin(x), cx = cos(x), sy = sin(y), cy = cos(y), sz = sin(z), cz = cos(z);
    const turn3 m = { { sx * sy * sz + cy * cz, sx * sy * cz - cy * sz, cx * sy }, { cx * sz, cx * cz, -sx },
        { sx * cy * sz - sy * cz, sx * cy * cz + sy * sz, cx * cy } };
    memcpy(out, m, sizeof m);
    return 1;
}
int photo_world_pose(const photo_bone_pose* pose, int inherited, int bones, const render_camera* view, const float past[3],
    render_transform* palette)
{
    enum { CHAIN = 3 * RENDER_MAX_BONES }; /* (a weapon in the hand of one who is carried) */
    if (inherited + bones > CHAIN)
        return 0;
    turn3 turn[CHAIN], drawn[CHAIN]; /* (a child turns with the first and hangs on the second: a bone's own scale is its alone) */
    double at[CHAIN][3];
    for (int i = 0; i < inherited + bones; i++) {
        const photo_bone_pose* bone = &pose[i];
        const int place = bone->translation_parent, parent = bone->rotation_parent;
        turn3 local, product;
        if (place == PHOTO_POSE_ZERO || parent == PHOTO_POSE_ZERO)
            return 0;
        for (int a = 0; a < 3; a++) {
            at[i][a] = place < 0 ? bone->translation[a] : at[place][a];
            for (int k = 0; k < 3 && place >= 0; k++)
                at[i][a] += drawn[place][a][k] * bone->translation[k];
        }
        if (bone->view_tag >= 7 && bone->view_tag <= 9) {
            if (!pose_facing(bone, view, local))
                return 0;
        } else
            pose_turn(bone, local);
        if (parent < 0)
            memcpy(product, local, sizeof product);
        else
            turn_product(bone->rotation_uses_draw ? drawn[parent] : turn[parent], local, product);
        if (bone->has_post_rotation) {
            turn3 before, after;
            memcpy(before, product, sizeof before);
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++)
                    after[r][c] = bone->post_rotation[r][c] / 4096.0;
            turn_product(before, after, product);
        }
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++) {
                turn[i][r][c] = product[r][c] * (bone->scale[0][c] / 4096.0) * (bone->scale[1][c] / 4096.0);
                drawn[i][r][c] = turn[i][r][c] * (bone->draw_scale[c] / 4096.0);
            }
    }
    for (int b = 0; b < bones; b++)
        for (int a = 0; a < 3; a++) {
            for (int c = 0; c < 3; c++)
                palette[b].rotation[a][c] = (float)drawn[inherited + b][a][c];
            palette[b].translation[a] = (float)(at[inherited + b][a] + (past ? past[a] : 0));
        }
    return 1;
}
