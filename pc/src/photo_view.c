/* Construct the fixed view used by the held room and actor placement rules. */
#include "photo_view.h"
#include "fixed_angle.h"

typedef struct {
    int x, y, z, pad;
} view_vector;

extern int vs_core_mathNormalizeVectorQ12(view_vector*, view_vector*) __attribute__((weak));
extern void vs_core_mathCrossProductQ12(view_vector*, view_vector*, view_vector*) __attribute__((weak));

int pc_photo_view_matrix(const int eye[3], const int target[3], int roll, int far_scale, photo_matrix* out)
{
    if (!vs_core_mathNormalizeVectorQ12 || !vs_core_mathCrossProductQ12)
        return 0;
    view_vector delta = {(eye[0] - target[0]) / 4096, (target[1] - eye[1]) / 4096,
        (target[2] - eye[2]) / 4096, 0};
    if (!(delta.x | delta.z))
        delta.z = 1;
    view_vector forward, right, up = {0, 4096, 0, 0};
    vs_core_mathNormalizeVectorQ12(&delta, &forward);
    vs_core_mathCrossProductQ12(&forward, &up, &right);
    vs_core_mathNormalizeVectorQ12(&right, &right);
    vs_core_mathCrossProductQ12(&right, &forward, &up);
    vs_core_mathNormalizeVectorQ12(&up, &up);

    const short basis[3][3] = {
        { (short)-right.x, (short)right.y, (short)right.z },
        { (short)-up.x, (short)up.y, (short)up.z },
        { (short)-forward.x, (short)forward.y, (short)forward.z },
    };
    const int cosine = vs_core_mathCosineQ12(roll);
    const int sine = vs_core_mathSineQ12(roll);
    const int lens[3][3] = {
        { (cosine * 4608) >> 12, -sine, 0 },
        { (sine * 4608) >> 12, cosine, 0 },
        { 0, 0, 4096 },
    };
    *out = (photo_matrix){0};
    for (int row = 0; row < 3; ++row) {
        int64_t translation = 0;
        for (int col = 0; col < 3; ++col) {
            int rotation = 0;
            for (int k = 0; k < 3; ++k)
                rotation += lens[row][k] * basis[k][col];
            rotation >>= 12;
            translation += (int64_t)rotation * (short)(-eye[col] / 4096);
            out->m[row][col] = (short)photo_project_clamp((int)(((int64_t)rotation * far_scale) >> 12), -32768, 32767);
        }
        out->t[row] = (int)((translation >> 12) * far_scale / 4096);
    }
    return 1;
}
