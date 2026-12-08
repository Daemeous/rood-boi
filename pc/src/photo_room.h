#ifndef ROOD_PHOTO_ROOM_H
#define ROOD_PHOTO_ROOM_H

#include "photo_projection.h"
#include "render.h"
#include <math.h>

/* The editor uses the view's backward horizontal direction to select the
 * game's three cutaway sectors. A vertical view has no facing sector. */
static inline unsigned photo_room_facing(const short forward[3], int cutaway)
{
    double x = -forward[0], z = -forward[2];
    if (!cutaway || (x == 0 && z == 0))
        return 0x10000;
    double turns = atan2(x, z) / (2 * 3.14159265358979323846);
    int yaw = ((int)floor(turns * 4096 + 0.5) + 4096) & 0xfff;
    unsigned left = 1u << (((0x9c0 - yaw) & 0xfff) >> 9);
    unsigned right = 1u << (((0x840 - yaw) & 0xfff) >> 9);
    unsigned front = 1u << (((0x900 - yaw) & 0xfff) >> 9);
    return left | right | front;
}

enum {
    PHOTO_ROOM_BLACK = 1,
    PHOTO_ROOM_OUTLINER_HIDDEN = 2,
    PHOTO_ROOM_SAVE_POINT = 4,
};

typedef struct {
    int whole, cutaway, hide_masks, hide_save_points;
} photo_room_selection;

typedef struct photo_room_pose {
    short position[3], angles[3];
    short fixed_axes[4]; /* camera-facing groups leave m02, m12, m20, m21 alone */
} photo_room_pose;

typedef struct {
    photo_projection projection;
    int frame_translation[3]; /* the frame view, independent of projection.camera.t */
    int far_scale, near_bucket, far_bucket, lod_bucket;
    int clip[4]; /* left, top, right, bottom */
} photo_room_projection;

typedef struct {
    uint64_t order; /* sort descending: depth bucket, group, polygon */
    unsigned char translucent;
    unsigned char halve;
} photo_room_polygon_key;

/* Unsorted keys for the selected room groups. A negative result indicates
 * incomplete inputs or insufficient space. */
int render_photo_room_keys(uint32_t list, const photo_room_projection* view,
    const photo_room_selection* selection, photo_room_polygon_key* keys, int capacity);

/* Returns group IDs in room draw order, or -1 if the room or space is
 * missing. Free-camera draws suspend gameplay wall fades. */
int render_photo_room_groups(uint32_t list, const photo_matrix* view,
    const photo_room_selection* selection, unsigned* groups, int capacity);

/* Build the selected room's instances in the moved view, or return -1 if
 * the held room, view or storage is unavailable. The instances own their
 * world transforms and refer to meshes owned by the held scene. */
int render_photo_room_instances(uint32_t list, const photo_room_projection* view,
    const photo_room_selection* selection, render_instance* instances, int capacity);

typedef struct {
    int bucket, first, count;
} photo_room_marker;

/* Consume the room's retained copies while the renderer draws this image. */
int render_photo_scene_begin(uint32_t list, const photo_room_projection* view,
    const photo_room_selection* selection, const photo_room_marker** markers);
int render_photo_scene_original(void);
uint32_t render_photo_move_shadows(uint32_t room, const photo_projection* view, int hide_actors,
    photo_room_marker** markers, int* count);
int render_photo_effect_depth(uint32_t list, int entry, const photo_projection* view);
int render_photo_is_actor_shadow(uint32_t room, uint32_t list, int first);
int render_photo_move_actors(uint32_t list, const photo_projection* view, int hide, int attachments, int* opaque_bucket,
    photo_room_marker** markers);
void render_photo_presented_stats(uint32_t room);
void render_photo_scene_end(void);

#endif
