#ifndef ROOD_UPLOAD_MODE_H
#define ROOD_UPLOAD_MODE_H

/* An upload carries its presentation role along with the pixels. */
typedef enum {
    PC_UPLOAD_TEXTURE = 0,
    PC_UPLOAD_SCREEN_IMAGE,   /* 2D loaded into the shown framebuffer */
    PC_UPLOAD_SCREEN_PICTURE, /* artwork loaded before its framebuffer is shown */
    PC_UPLOAD_ROOM_DIM,       /* a room palette upload advancing the command dim or restore */
} pc_upload_role;

#endif
