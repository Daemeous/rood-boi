#ifndef ROOD_UPLOAD_MODE_H
#define ROOD_UPLOAD_MODE_H

/* The producer describes the next LoadImage before recording its pixels. */
enum {
    PC_UPLOAD_SCREEN_IMAGE = 1,   /* 2D loaded into the shown framebuffer */
    PC_UPLOAD_SCREEN_PICTURE = 2, /* artwork loaded before its framebuffer is shown */
    PC_UPLOAD_ROOM_DIM = 3,       /* a room palette upload advancing the command dim */
};
#ifdef __cplusplus
extern "C" {
#endif
void pc_hwc_upload_mode(int mode) __attribute__((weak));
#ifdef __cplusplus
}
#endif

#define PC_UPLOAD_AS(mode) \
    do { \
        if (pc_hwc_upload_mode) \
            pc_hwc_upload_mode(mode); \
    } while (0)

#endif
