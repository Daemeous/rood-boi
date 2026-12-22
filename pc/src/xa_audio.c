/* CD-ROM XA audio: the sectors of a stream asset (the ending's ENDING.XA, the intro movie's audio inside TITLE.STR) are decoded here
 * (psx-spx "CDROM XA Audio ADPCM Compression"), mixed through the CD-to-SPU attenuators the game sets (CdMix), resampled from 37.8 or
 * 18.9 kHz to 44.1 kHz and pushed into the software SPU's CD-audio input, which applies the CD volume and enable bits the game writes
 * (audio_spu.cpp). A sector is 2336 bytes from its subheader on (asset_catalog.c). The ending's stream (pc_xa_stream_*) is decoded
 * as the SPU needs it: before each audio slice, sectors until the CD input holds the slice (pc_xa_stream_fill), so the music plays
 * at its own sample rate on the audio's clock, with no drive's sector clock. (That clock, 75 sectors a second, pushed four times
 * the music's rate: the file's every sector is the music's, 2016 frames at 37.8 kHz, and the CD input grew by 3 s a second.)
 * The intro movie's sound comes as it falls due in the movie's time (movie.c). Both start after two fields of silence (prime_cd). */
#include "audio.h"
#include "asset_catalog.h"
#include <stdbool.h>
#include "lua/lua_runtime.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

extern bool pc_xa_replace; /* project_settings.cpp */

enum { FILTER_FILE = 1, FILTER_CHANNEL = 0 };
static struct {
    int checked, asset;
    uint64_t frame; /* derived from the stream's sector index after a restore */
    unsigned frames;
    unsigned char* pcm;
} replacement __attribute__((section(".bss.rood_host")));

static unsigned le16(const unsigned char* p) { return p[0] | (unsigned)p[1] << 8; }
static uint32_t le32(const unsigned char* p) { return le16(p) | (uint32_t)le16(p + 2) << 16; }

static int read_wav(FILE* file)
{
    unsigned char header[12];
    if (fseek(file, 0, SEEK_END))
        return 0;
    long size = ftell(file);
    if (size < 12 || fseek(file, 0, SEEK_SET) ||
        fread(header, 1, sizeof header, file) != sizeof header ||
        memcmp(header, "RIFF", 4) || memcmp(header + 8, "WAVE", 4))
        return 0;
    uint64_t end = 8ull + le32(header + 4);
    if (end < 12 || end > (uint64_t)size)
        return 0;

    long data = -1;
    unsigned bytes = 0;
    int format = 0;
    for (uint64_t offset = 12; offset < end;) {
        unsigned char chunk[8];
        if (end - offset < sizeof chunk || fseek(file, (long)offset, SEEK_SET) ||
            fread(chunk, 1, sizeof chunk, file) != sizeof chunk)
            return 0;
        offset += sizeof chunk;
        unsigned length = le32(chunk + 4);
        uint64_t padded = (uint64_t)length + (length & 1);
        if (padded > end - offset)
            return 0;
        if (!memcmp(chunk, "fmt ", 4)) {
            unsigned char fmt[16];
            if (length < sizeof fmt || fread(fmt, 1, sizeof fmt, file) != sizeof fmt ||
                le16(fmt) != 1 || le16(fmt + 2) != 2 || le32(fmt + 4) != 44100 ||
                le32(fmt + 8) != 44100 * 4 || le16(fmt + 12) != 4 || le16(fmt + 14) != 16)
                return 0;
            format = 1;
        } else if (!memcmp(chunk, "data", 4) && data < 0) {
            data = (long)offset;
            bytes = length;
        }
        offset += padded;
    }
    if (!format || data < 0 || bytes % 4 || fseek(file, data, SEEK_SET))
        return 0;

    unsigned char* pcm = malloc(bytes ? bytes : 1);
    if (!pcm || fread(pcm, 1, bytes, file) != bytes) {
        free(pcm);
        return 0;
    }
    replacement.pcm = pcm;
    replacement.frames = bytes / 4;
    return 1;
}

static void release_replacement(void)
{
    free(replacement.pcm);
    memset(&replacement, 0, sizeof replacement);
}

void pc_xa_close(int asset)
{
    pc_sound_lock();
    if (replacement.checked && replacement.asset == asset)
        release_replacement();
    pc_sound_unlock();
}

static void open_replacement(int asset)
{
    release_replacement();
    replacement.checked = 1;
    replacement.asset = asset;
    if (!pc_xa_replace)
        return;

    const char* path = pc_asset_path(asset);
    if (!path)
        return;
    const char* name = strrchr(path, '/');
    name = name ? name + 1 : path;
    char relative[64];
    int length = snprintf(relative, sizeof relative, "audio/%s.wav", name);
    if (length < 0 || (size_t)length >= sizeof relative)
        return;
    char* found = pc_user_plugin_file(relative);
    if (!found)
        return;
    struct stat st;
    FILE* file = !stat(found, &st) && S_ISREG(st.st_mode) ? fopen(found, "rb") : NULL;
    if (!file || !read_wav(file))
        fprintf(stderr, "[xa] ignored %s: expected a readable 44.1 kHz stereo 16-bit PCM WAV\n", found);
    if (file)
        fclose(file);
    free(found);
}

enum { SECTOR = 2336, AUDIO_AT = 8, FILE_AT = 0, CHANNEL_AT = 1, SUBMODE_AT = 2, CODING_AT = 3 };

static const int pos_table[4] = { 0, 60, 115, 98 }, neg_table[4] = { 0, 0, -52, -55 };
static int old[2], older[2];
/* Last three input frames (Catmull-Rom history) and the output position. */
static int history[3][2];
static unsigned position; /* in 1/44100 of an input sample, past history[1] */

void pc_xa_reset(int asset)
{
    pc_sound_lock();
    memset(old, 0, sizeof old);
    memset(older, 0, sizeof older);
    memset(history, 0, sizeof history);
    position = 0;
    open_replacement(asset);
    pc_sound_unlock();
}

static short clamp16(int v) { return v < -32768 ? -32768 : v > 32767 ? 32767 : v; }

static int input_frames(int coding)
{
    return 18 * 28 * (((coding >> 4) & 3) == 1 ? 4 : 8) / ((coding & 3) == 1 ? 2 : 1);
}

static unsigned input_rate(int coding)
{
    return ((coding >> 2) & 3) == 1 ? 18900 : 37800;
}

static int ending_audio(const unsigned char* sector)
{
    return (sector[SUBMODE_AT] & 4) && sector[FILE_AT] == FILTER_FILE && sector[CHANNEL_AT] == FILTER_CHANNEL;
}

/* A saved sector and its clock fraction already determine the next PCM span.
 * Count only delivered audio sectors before it (the movie interleaves video).
 * Each XA coding yields an integral number of 44.1 kHz frames per sector. */
static void seek_replacement(int asset, int index, int ending)
{
    open_replacement(asset);
    if (!replacement.pcm)
        return;
    for (int i = 0; i < index && replacement.frame < replacement.frames; ++i) {
        unsigned char sector[SECTOR];
        if (!pc_asset_stream_sector(asset, i, sector))
            break;
        if (ending ? ending_audio(sector) : (sector[SUBMODE_AT] & 4)) {
            int coding = sector[CODING_AT];
            replacement.frame += input_frames(coding) * 44100u / input_rate(coding);
        }
    }
}

static void attenuate(short* out, int l, int r, const unsigned char atv[4])
{
    out[0] = clamp16((l * atv[0] + r * atv[3]) >> 7);
    out[1] = clamp16((r * atv[2] + l * atv[1]) >> 7);
}

/* Decodes an XA audio sector (2336 bytes from the subheader) into interleaved samples:
 * returns frames (stereo pairs, or mono samples) and the channel count. */
int pc_xa_decode_sector(const unsigned char* sector, short* out, int* channels)
{
    int coding = sector[CODING_AT];
    int stereo = (coding & 3) == 1, eight_bit = ((coding >> 4) & 3) == 1;
    int units = eight_bit ? 4 : 8;
    *channels = stereo ? 2 : 1;
    for (int g = 0; g < 18; g++) {
        const unsigned char* group = sector + AUDIO_AT + g * 128;
        for (int u = 0; u < units; u++) {
            int param = group[4 + u];
            int range = param & 0xF, filter = (param >> 4) & 3;
            if (range > 12)
                range = 9; /* reserved ranges act as 9 */
            int ch = stereo ? u & 1 : 0;
            /* Units are interleaved L/R in stereo; mono units follow each other. */
            int base = stereo ? (g * (units / 2) + (u >> 1)) * 28 : (g * units + u) * 28;
            for (int j = 0; j < 28; j++) {
                int t;
                if (eight_bit)
                    t = (signed char)group[16 + u + j * 4] << 8;
                else {
                    int nibble = (group[16 + (u >> 1) + j * 4] >> ((u & 1) * 4)) & 0xF;
                    t = (nibble ^ 8) - 8;
                    t <<= 12;
                }
                int s = (t >> range)
                      + ((old[ch] * pos_table[filter] + older[ch] * neg_table[filter] + 32) >> 6);
                s = clamp16(s);
                older[ch] = old[ch];
                old[ch] = s;
                out[(base + j) * *channels + ch] = s;
            }
        }
    }
    return input_frames(coding);
}

static int catmull(int p0, int p1, int p2, int p3, unsigned t, unsigned scale)
{
    double x = (double)t / scale;
    double v = p1
             + 0.5 * x
                   * (p2 - p0
                       + x * (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3 + x * (3.0 * (p1 - p2) + p3 - p0)));
    return clamp16((int)(v < 0 ? v - 0.5 : v + 0.5));
}

/* Two fields' worth of silence to absorb whole-sector bursts. */
static void prime_cd(void)
{
    static const short silence[1470 * 2];
    if (pc_spu_cd_pending() == 0)
        pc_spu_push_cd(silence, sizeof silence / sizeof silence[0] / 2);
}

/* Plays one XA audio sector through the CD mixer. atv: CD(L)->SPU(L),
 * CD(L)->SPU(R), CD(R)->SPU(R), CD(R)->SPU(L), 0x80 = 100%. */
static void play_sector(int asset, int index, const unsigned char* sector, const unsigned char atv[4], int ending)
{
    static short decoded[18 * 224 * 2];
    static int input[18 * 224 + 3][2];
    /* The full span is rewritten before each push. Only the CD queue
     * needs to save samples that are still pending. */
    static short output[18 * 224 * 7 / 3 * 2] __attribute__((section(".bss.rood_host")));
    if (!replacement.checked || replacement.asset != asset)
        seek_replacement(asset, index, ending);
    int channels, frames = pc_xa_decode_sector(sector, decoded, &channels);
    unsigned rate = input_rate(sector[CODING_AT]);
    memcpy(input, history, sizeof history);
    for (int i = 0; i < frames; i++) {
        int l = decoded[i * channels], r = decoded[i * channels + channels - 1];
        short mixed[2];
        attenuate(mixed, l, r, atv);
        input[i + 3][0] = mixed[0];
        input[i + 3][1] = mixed[1];
    }
    /* Output sample n sits at input index 1 + position / 44100 of `input`
     * (history[0..2] are indices 0..2); it needs its neighbours on both sides. */
    int n = 0;
    for (;;) {
        unsigned k = 1 + position / 44100, t = position % 44100;
        if (k + 2 > (unsigned)frames + 2)
            break;
        if (replacement.pcm) {
            uint64_t frame = replacement.frame++;
            int l = 0, r = 0;
            if (frame < replacement.frames) {
                const unsigned char* pcm = replacement.pcm + frame * 4;
                l = (int16_t)le16(pcm);
                r = (int16_t)le16(pcm + 2);
            }
            attenuate(output + n * 2, l, r, atv);
        } else {
            for (int c = 0; c < 2; c++)
                output[n * 2 + c] = catmull(input[k - 1][c], input[k][c], input[k + 1][c], input[k + 2][c], t, 44100);
        }
        ++n;
        position += rate;
    }
    position -= frames * 44100;
    memcpy(history, input + frames, sizeof history);
    if (!ending)
        prime_cd(); /* the movie's sectors come due by the field, in bursts: a lead-in whenever the input runs dry */
    pc_spu_push_cd(output, n);
}

void pc_xa_play_sector(int asset, int index, const unsigned char* sector, const unsigned char atv[4])
{
    play_sector(asset, index, sector, atv, 0);
}

/* ---- the CD mixer and the ending's stream ---------------------------------------------------------------------------------- */
static unsigned char atv[4] = { 0x80, 0, 0x80, 0 }; /* CD(L)->L, CD(L)->R, CD(R)->R, CD(R)->L; 0x80 = 100% */

/* What the game last set (CdMix); movie.c plays the movie's sectors with it. */
void pc_xa_attenuation(const unsigned char a[4])
{
    pc_sound_lock();
    memcpy(atv, a, 4);
    pc_sound_unlock();
}
void pc_xa_attenuation_get(unsigned char a[4]) { memcpy(a, atv, 4); }

static struct {
    int asset, index; /* the stream asset, the next sector's index in it; asset < 0: not playing */
} stream = { .asset = -1 };

/* The ending's music: the asset from its first sector, the decoder fresh, two fields of silence first (the start's latency, so the
 * music lands where it always has against the credits). */
void pc_xa_stream_start(int asset)
{
    pc_sound_lock();
    stream.asset = asset;
    stream.index = 0;
    pc_xa_reset(asset);
    prime_cd();
    pc_sound_unlock();
}

/* Stops the stream, and the CD input with it. */
void pc_xa_stream_stop(void)
{
    pc_sound_lock();
    pc_xa_close(stream.asset);
    stream.asset = -1;
    pc_spu_clear_cd();
    pc_sound_unlock();
}

/* Under the sound lock, before the SPU renders `frames` (pc_audio_slice, on the audio thread with a device, else the field's
 * slices): the stream's next sectors until the CD input holds them. A sector of another file or channel is passed over. */
void pc_xa_stream_fill(int frames)
{
    while (stream.asset >= 0 && pc_spu_cd_pending() < frames) {
        unsigned char sector[SECTOR];
        if (!pc_asset_stream_sector(stream.asset, stream.index++, sector)) {
            pc_xa_close(stream.asset);
            stream.asset = -1; /* the end of the data: what is decoded plays on */
            break;
        }
        if (ending_audio(sector))
            play_sector(stream.asset, stream.index - 1, sector, atv, 1);
    }
}

/* Called under the sound lock, including by the SPU status RPC. */
int pc_xa_stream_index(void) { return stream.asset < 0 ? -1 : stream.index; }

/* snapshot.c and state_rewind.c, under the lock with the restored stream state.
 * Recover ending PCM before the audio thread can tick. The movie opens and
 * seeks its WAV at the next audio sector, on the game thread. */
void pc_stream_release(void)
{
    pc_sound_lock();
    release_replacement();
    pc_asset_stream_close();
    if (stream.asset >= 0)
        seek_replacement(stream.asset, stream.index, 1);
    pc_sound_unlock();
}
