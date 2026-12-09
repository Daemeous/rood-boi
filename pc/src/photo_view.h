#ifndef ROOD_PHOTO_VIEW_H
#define ROOD_PHOTO_VIEW_H

#include "photo_room.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    render_camera camera;
    photo_room_projection room;
    photo_room_selection room_selection;
    int moved, hidden_layers, hide_actors, hide_attachments;
} photo_view;

int render_camera_inverse(const render_camera* camera, double inverse[3][3]);
int pc_photo_view_matrix(const int eye[3], const int target[3], int roll, int far_scale, photo_matrix* out);
void pc_native_camera_lens(render_camera* camera, int focal, int centre_y);
int pc_float_camera(const int position[4], const int look_at[4], int roll, int far_clip,
    double rotation[3][3], double translation[3]);
int pc_editor_photo_view(photo_view* result);
int pc_photo_view_far_scale(void);
int pc_hw_photo_present(const photo_view* view);
int pc_hw_photo_present_now(const photo_view* view);
int pc_hw_photo_studio_textures(void);
int pc_hw_photo_studio(const render_camera* camera, const uint32_t lists[4], unsigned background);
int pc_hw_photo_studio_now(const render_camera* camera, const uint32_t lists[4], unsigned background);

#ifdef __cplusplus
}
#endif
#endif
