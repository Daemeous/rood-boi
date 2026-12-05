/* CD-ROM XA audio: the sectors of a stream asset (the ending's ENDING.XA, the intro movie's audio inside TITLE.STR) are decoded here
 * (psx-spx "CDROM XA Audio ADPCM Compression"), mixed through the CD-to-SPU attenuators the game sets (CdMix), resampled from 37.8 or
 * 18.9 kHz to 44.1 kHz and pushed into the software SPU's CD-audio input, which applies the CD volume and enable bits the game writes
 * (audio_spu.cpp). A sector is 2336 bytes from its subheader on (asset_catalog.c). pc_xa_stream_* is the ending's player: from the
 * vsync tick (pc_xa_stream_tick) it delivers the asset's sectors at the single-speed rate, 75 a second (movie.c keeps the movie's
 * own double-speed clock), so the samples pushed per tick match what pc_audio_frame renders; a short lead-in of silence whenever
 * the input has run dry absorbs the burstiness of whole sectors. */
#include "audio.h"
#include "asset_catalog.h"
#include <string.h>

enum { SECTOR = 2336, AUDIO_AT = 8, FILE_AT = 0, CHANNEL_AT = 1, SUBMODE_AT = 2, CODING_AT = 3 };

static const int pos_table[4] = { 0, 60, 115, 98 }, neg_table[4] = { 0, 0, -52, -55 };
static int old[2], older[2];
/* Last three input frames (Catmull-Rom history) and the output position. */
static int history[3][2];
static unsigned position; /* in 1/44100 of an input sample, past history[1] */

void pc_xa_reset(void)
{
    memset(old, 0, sizeof old);
    memset(older, 0, sizeof older);
    memset(history, 0, sizeof history);
    position = 0;
}

static short clamp16(int v) { return v < -32768 ? -32768 : v > 32767 ? 32767 : v; }

/* Decodes an XA audio sector (2336 bytes from the subheader) into interleaved samples:
 * returns frames (stereo pairs, or mono samples) and the channel count. */
int pc_xa_decode_sector(const unsigned char* sector, short* out, int* channels)
{
    int coding = sector[CODING_AT];
    int stereo = (coding & 3) == 1, eight_bit = ((coding >> 4) & 3) == 1;
    int units = eight_bit ? 4 : 8, written = 0;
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
            written += 28;
        }
    }
    return written / *channels;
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

/* Plays one XA audio sector through the CD mixer. atv: CD(L)->SPU(L),
 * CD(L)->SPU(R), CD(R)->SPU(R), CD(R)->SPU(L), 0x80 = 100%. */
void pc_xa_play_sector(const unsigned char* sector, const unsigned char atv[4])
{
    static short decoded[18 * 224 * 2];
    static int input[18 * 224 + 3][2];
    static short output[(18 * 224 + 3) * 2 * 2];
    int channels, frames = pc_xa_decode_sector(sector, decoded, &channels);
    unsigned rate = ((sector[CODING_AT] >> 2) & 3) == 1 ? 18900 : 37800;
    memcpy(input, history, sizeof history);
    for (int i = 0; i < frames; i++) {
        int l = decoded[i * channels], r = decoded[i * channels + channels - 1];
        input[i + 3][0] = clamp16((l * atv[0] + r * atv[3]) >> 7);
        input[i + 3][1] = clamp16((r * atv[2] + l * atv[1]) >> 7);
    }
    /* Output sample n sits at input index 1 + position / 44100 of `input`
     * (history[0..2] are indices 0..2); it needs its neighbours on both sides. */
    int n = 0;
    for (;;) {
        unsigned k = 1 + position / 44100, t = position % 44100;
        if (k + 2 > (unsigned)frames + 2)
            break;
        for (int c = 0; c < 2; c++)
            output[n * 2 + c] = catmull(input[k - 1][c], input[k][c], input[k + 1][c], input[k + 2][c], t, 44100);
        ++n;
        position += rate;
    }
    position -= frames * 44100;
    memcpy(history, input + frames, sizeof history);
    if (pc_spu_cd_pending() == 0) {
        static const short silence[1470 * 2];
        pc_spu_push_cd(silence, 1470);
    }
    pc_spu_push_cd(output, n);
}

/* ---- the CD mixer and the ending's stream ---------------------------------------------------------------------------------- */
static unsigned char atv[4] = { 0x80, 0, 0x80, 0 }; /* CD(L)->L, CD(L)->R, CD(R)->R, CD(R)->L; 0x80 = 100% */

/* What the game last set (CdMix); movie.c plays the movie's sectors with it. */
void pc_xa_attenuation(const unsigned char a[4]) { memcpy(atv, a, 4); }
void pc_xa_attenuation_get(unsigned char a[4]) { memcpy(a, atv, 4); }

enum { SINGLE_SPEED = 75, FILTER_FILE = 1, FILTER_CHANNEL = 0 };
static struct {
    int asset, index; /* the stream asset, the next sector's index in it; asset < 0: not playing */
    unsigned fraction; /* the sector clock, 60000ths of a sector */
} stream = { .asset = -1 };

/* The ending's music: the asset from its first sector, the sector clock from zero, the decoder fresh. */
void pc_xa_stream_start(int asset)
{
    stream.asset = asset;
    stream.index = 0;
    stream.fraction = 0;
    pc_xa_reset();
}

/* Stops the stream, and the CD input with it. */
void pc_xa_stream_stop(void)
{
    stream.asset = -1;
    pc_spu_clear_cd();
}

/* Once per vsync, before the audio renders (boot_runtime.c): this field's sectors, 59.94 fields a second. */
void pc_xa_stream_tick(void)
{
    if (stream.asset < 0)
        return;
    stream.fraction += SINGLE_SPEED * 1001;
    while (stream.asset >= 0 && stream.fraction >= 60000) {
        unsigned char sector[SECTOR];
        stream.fraction -= 60000;
        if (!pc_asset_stream_sector(stream.asset, stream.index++, sector)) {
            stream.asset = -1; /* the end of the data: what is decoded plays on */
            return;
        }
        if ((sector[SUBMODE_AT] & 4) && sector[FILE_AT] == FILTER_FILE && sector[CHANNEL_AT] == FILTER_CHANNEL)
            pc_xa_play_sector(sector, atv);
    }
}

/* snapshot.c and state_rewind.c, before restoring a state into this process: the sector files a stream keeps open are closed (the
 * next sector opens them again). */
void pc_stream_release(void) { pc_asset_stream_close(); }
