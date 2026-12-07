#pragma once

enum {
    PC_SOUND_STREAM_BUFFER_A = 0x1100,
    PC_SOUND_STREAM_BUFFER_B = 0x2100,
    PC_SOUND_STREAM_CHANNEL_BYTES = 0x800,
};

/* Start, stop and refill all run under the driver's sound lock. */
void pc_sound_stream_start(const unsigned int* header);
void pc_sound_stream_stop(void);
unsigned pc_sound_stream_watch_block(void);
unsigned pc_sound_stream_bytes_left(void);
void pc_sound_stream_advance(void);

/* Register writes and voice ownership stay with the game driver. */
void vs_audio_cutsceneSetRepeatAddresses(unsigned left, unsigned right);
void vs_audio_cutsceneStopStream(void);
