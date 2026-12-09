#ifndef ROOD_SNAPSHOT_AUDIO_LAYOUT_H
#define ROOD_SNAPSHOT_AUDIO_LAYOUT_H

#define SNAPSHOT_MUSIC_CHANNELS 32
#define SNAPSHOT_SOUND_EFFECT_CHANNELS 12

/* The game headers use a 32-bit size_t. These offsets are shared with host code. */
typedef struct {
    __SIZE_TYPE__ bytes;
    __SIZE_TYPE__ data_links[10];
    __SIZE_TYPE__ sound_identity;
} snapshot_channel_layout;

typedef struct {
    __SIZE_TYPE__ config_bytes, file_bytes;
    __SIZE_TYPE__ config_links[3];
    __SIZE_TYPE__ identity;
    __SIZE_TYPE__ file_links[23];
} snapshot_sound_file_layout;

#endif
