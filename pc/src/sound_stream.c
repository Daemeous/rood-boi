/* AKAO cutscene and effect streams. The SPU still plays the game's original
 * voices from two alternating halves of SPU RAM. A stereo half holds the
 * left and right chunks consecutively. The game owns the source in its heap
 * and stops the stream before releasing that data. */
#include "audio.h"
#include "sound_stream.h"
#include "snapshot.h"

enum { STREAM_END_BLOCK = 0x1030 };

/* build_boot.py puts this in the generic snapshot/rewind statics alongside
 * the driver state. The core's save state contains RAM and the decoding
 * positions. The watched block describes what to do on the next read. */
static struct {
    const unsigned char* chunk;
    const unsigned char* loop;
    unsigned bytes_left;
    unsigned loop_bytes;
    unsigned watch_block;
    unsigned channels;
} stream;
/* (the chunk read next and the loop's start are places in the game's heap: a state file names them, so a state taken while a
 * stream plays resumes with the heap elsewhere) */
PC_SNAPSHOT_POINTERS(stream.chunk, 1);
PC_SNAPSHOT_POINTERS(stream.loop, 1);

void pc_sound_stream_start(const unsigned int* header)
{
    const unsigned char* data = (const unsigned char*)(header + 16);
    unsigned flags = header[6];
    unsigned bytes = header[4]; /* bytes per channel, including the two initial chunks */
    unsigned chunk_size = PC_SOUND_STREAM_CHANNEL_BYTES;

    pc_sound_stream_stop();
    stream.channels = (flags & 1) ? 2 : 1;
    if (flags & 2) {
        stream.loop = data + header[5];
        stream.loop_bytes = bytes - header[5] / stream.channels;
    }

    if (stream.channels == 2) {
        pc_spu_upload(PC_SOUND_STREAM_BUFFER_A, data, 4 * chunk_size);
    } else {
        pc_spu_upload(PC_SOUND_STREAM_BUFFER_A, data, chunk_size);
        pc_spu_upload(PC_SOUND_STREAM_BUFFER_B, data + chunk_size, chunk_size);
    }

    if (bytes > 2 * chunk_size) {
        stream.chunk = data + 2 * chunk_size * stream.channels;
        stream.bytes_left = bytes - 2 * chunk_size;
        stream.watch_block = PC_SOUND_STREAM_BUFFER_B;
    } else {
        stream.watch_block = STREAM_END_BLOCK;
    }
}

void pc_sound_stream_stop(void)
{
    stream.chunk = stream.loop = 0;
    stream.bytes_left = stream.loop_bytes = 0;
    stream.watch_block = 0;
    stream.channels = 0;
}

unsigned pc_sound_stream_watch_block(void) { return stream.watch_block; }
unsigned pc_sound_stream_bytes_left(void) { return stream.bytes_left; }

void pc_sound_stream_advance(void)
{
    if (stream.watch_block == STREAM_END_BLOCK) {
        vs_audio_cutsceneStopStream();
        return;
    }
    if (!stream.bytes_left)
        return;

    unsigned refill = stream.watch_block == PC_SOUND_STREAM_BUFFER_B
        ? PC_SOUND_STREAM_BUFFER_A : PC_SOUND_STREAM_BUFFER_B;
    unsigned chunk_size = PC_SOUND_STREAM_CHANNEL_BYTES * stream.channels;
    pc_spu_upload(refill, stream.chunk, chunk_size);

    if (stream.bytes_left > PC_SOUND_STREAM_CHANNEL_BYTES) {
        stream.bytes_left -= PC_SOUND_STREAM_CHANNEL_BYTES;
        stream.chunk += chunk_size;
    } else if (stream.loop) {
        stream.chunk = stream.loop;
        stream.bytes_left = stream.loop_bytes;
    } else {
        stream.bytes_left = 0;
        stream.watch_block = STREAM_END_BLOCK;
        vs_audio_cutsceneSetRepeatAddresses(STREAM_END_BLOCK, STREAM_END_BLOCK);
        return;
    }

    stream.watch_block = refill;
    vs_audio_cutsceneSetRepeatAddresses(refill,
        refill + (stream.channels - 1) * PC_SOUND_STREAM_CHANNEL_BYTES);
}
