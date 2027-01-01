#ifndef ROOD_PHOTO_ACTOR_POSE_H
#define ROOD_PHOTO_ACTOR_POSE_H

enum { PHOTO_POSE_VIEW = -1, PHOTO_POSE_ZERO = -2 };

/* The two inheritance chains are different. A child translates through
 * its parent's drawn matrix but normally rotates through its unscaled one. */
typedef struct photo_bone_pose {
    short rotation[3][3];
    short translation[3];
    short scale[2][3]; /* sequential scale stages before inheritance */
    short draw_scale[3]; /* applied only to the drawn matrix */
    short translation_parent, rotation_parent;
    unsigned char rotation_uses_draw, view_tag;
    short pitch, pivot[3];
    short post_rotation[3][3];
    unsigned char has_post_rotation;
    unsigned char has_turns; /* `rotation` is of these turns (4096 to one: z, then y, then x), rounded */
    short turns[3];
} photo_bone_pose;

/* Register a prepared chain before any submission can use it as a parent.
 * The caller supplies only the pre-composition operands, and how far past its whole units the root is drawn (`past`; NULL: where the
 * pose it hangs on is). */
void pc_photo_actor_pose(const void* matrices, const void* parent, const photo_bone_pose* bones, int count, const float past[3]);
void pc_photo_actor_view(int eye[3], int angles[3]);

/* The same material family used for a visible submission. Keep the
 * rejected draw's mesh and pose without issuing a marker. */
enum {
    PHOTO_ACTOR_FLAT,
    PHOTO_ACTOR_COLORED,
    PHOTO_ACTOR_FLAT_OVERRIDES,
    PHOTO_ACTOR_COLORED_OVERRIDES,
};
void pc_photo_actor_rejected(int kind, const void* object, const void* model, const void* color,
    unsigned texture);

#endif
