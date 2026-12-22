#ifndef ROOD_UPLOAD_MODE_H
#define ROOD_UPLOAD_MODE_H

/* An upload carries its presentation role along with the pixels. */
typedef enum {
    PC_UPLOAD_TEXTURE = 0,
    PC_UPLOAD_SCREEN_IMAGE,   /* 2D loaded into the shown framebuffer */
    PC_UPLOAD_SCREEN_PICTURE, /* artwork loaded before its framebuffer is shown */
    PC_UPLOAD_ROOM_DIM,       /* a room palette upload advancing the command dim or restore */
} pc_upload_role;

/* What an upload is, for the image table (image_table.h): its name says which, this says what kind of object it becomes (T5). */
typedef enum {
    PC_IMAGE_TEXTURE = 1, /* texels (4-bit, 8-bit or direct colour: the draws that sample it say which, until the loaders say) */
    PC_IMAGE_PALETTE,     /* colours: one or more palette rows */
    PC_IMAGE_PICTURE,     /* a picture put into the frame buffer (a screen, a backdrop, a movie frame) */
} pc_image_kind;

#endif
