/* The intro movie's host stream player (movie.h). TITLE.STR is a timeline: its sectors are interleaved for playback at 150 a second,
 * so sector i is due (i + 1) / 150 s after the start, and the movie's time is the game's (one field per pc_movie_tick, 1001 / 60000 s).
 * Each field plays the audio sectors that have come due (xa_audio.c, with the game's CD attenuation, so the game's fades act as before);
 * the title takes a frame when its last sector is due, assembled from the stream by index (frames are whole runs of sectors, audio
 * sectors between them), so the frame k + 1 rule and the one more vsync of the game's timing words are unchanged:
 *  - a frame's Huffman step and picture decode run at the moments the title ran them (str_decode.c: the same arithmetic), into 320 x 224
 *    RGB; the picture reaches the window as a host RGB texture of the presenters, not through the game's VRAM.
 * No drive and no read-ahead ring: the state is the movie's time, the next audio sector and the next frame's first sector, and the
 * frames held, staged and shown (by first sector); a restore decodes those again from the asset. */
#include "movie.h"
#include "str_decode.h"
#include <string.h>

#include "asset_catalog.h"
#include "audio.h"
void pc_unimplemented(const char* name) __attribute__((noreturn));
int vs_main_frameCount(void);
extern int pc_display_movie;
void pc_display_env(int frame, const int area[4]);
void pc_rt_call(void (*fn)(void*), void* arg);

enum {
    SECTOR = 2336, /* from the subheader (asset_catalog.c) */
    DATA_AT = 8,   /* the sector's data, after the subheader */
    WIDTH = 320,
    HEIGHT = 224,
    FRAME_DATA = 2016,
    MAX_SECTORS = 16,
    CODES_BYTES = 0x23000,  /* the run-length codes of a frame (the title's buffer) */
    SECTORS_A_SECOND = 150, /* the stream's interleave: the rate its sectors are laid out for */
    FIELD_UNITS = 60000,    /* a field is 1001 / 60000 s */
};

enum movie_phase {
    FIRST_FRAME,
    NEXT_FRAME,
    SHOW_PICTURE,
};

static struct {
    uint16_t table[34816]; /* DECDCTTAB */
    uint32_t frame[MAX_SECTORS * FRAME_DATA / sizeof(uint32_t)];
    uint32_t codes[CODES_BYTES / sizeof(uint32_t)];
    unsigned char staged[WIDTH * HEIGHT * 3];
} work __attribute__((section(".bss.rood_host")));

static struct {
    int active, playing, asset, visible;
    unsigned fields;  /* the movie's time: fields since it started */
    int audio_index;  /* the next sector looked at for sound */
    int frame_sector; /* where the next frame starts (it or the sound sectors before it) */
    uint64_t shown_hash;
    enum movie_phase phase;
    int held_sector, staged_sector, shown_sector;
} m;

/* Written on the game thread after earlier renderer requests finish. */
static unsigned char picture[WIDTH * HEIGHT * 3] __attribute__((section(".bss.rood_host")));
/* engine_host.c's reload scan: the picture's bytes are pixels, never a pointer. */
int pc_movie_picture_holds(const void* p) { return (const unsigned char*)p >= picture && (const unsigned char*)p < picture + sizeof picture; }

/* The sectors due by now: sector i is due once (i + 1) / 150 s have passed. */
static int due(void) { return (int)((uint64_t)m.fields * SECTORS_A_SECOND * 1001 / FIELD_UNITS); }

typedef struct {
    uint16_t chunk, chunks;
    uint32_t frame;
} video_header;

static int read_video_header(const unsigned char* raw, video_header* h)
{
    const unsigned char* data = raw + DATA_AT;
    uint16_t id;
    if (raw[2] & 4)
        return 0;
    memcpy(&id, data, 2);
    memcpy(&h->chunk, data + 4, 2);
    memcpy(&h->chunks, data + 6, 2);
    memcpy(&h->frame, data + 8, 4);
    return id == 0x0160 && h->chunks <= MAX_SECTORS && h->chunk < h->chunks && h->frame >= 1;
}

static void copy_chunk(void* dest, const unsigned char* raw, unsigned chunk)
{
    memcpy((unsigned char*)dest + chunk * FRAME_DATA, raw + DATA_AT + 32, FRAME_DATA);
}

/* Under the sound lock (the sector reader is shared with the ending's audio thread). The frame that starts at sector *first, or at
 * the first picture sector after the sound sectors there, into `dest`: 1 with its first and last sectors in *first and *last; 0 when
 * the stream has no frame there (the frames have ended, or the stream ends inside one). */
static int assemble_locked(int* first, void* dest, int* last)
{
    unsigned char raw[SECTOR];
    video_header start;
    for (;; ++*first) {
        if (!pc_asset_stream_sector(m.asset, *first, raw))
            return 0;
        if (!(raw[2] & 4))
            break;
    }
    if (!read_video_header(raw, &start) || start.chunk)
        return 0;
    uint32_t mask = (1u << start.chunks) - 1;
    copy_chunk(dest, raw, 0);
    mask &= ~1u;
    int index = *first;
    while (mask) {
        video_header h;
        if (!pc_asset_stream_sector(m.asset, ++index, raw))
            return 0;
        if (!read_video_header(raw, &h))
            continue; /* a sound sector between the frame's */
        if (h.frame != start.frame)
            return 0;
        if (mask & (1u << h.chunk)) {
            copy_chunk(dest, raw, h.chunk);
            mask &= ~(1u << h.chunk);
        }
    }
    *last = index;
    return 1;
}

static int assemble(int* first, void* dest, int* last)
{
    pc_sound_lock();
    int ok = assemble_locked(first, dest, last);
    pc_sound_unlock();
    return ok;
}

/* The audio sectors that have come due, to the SPU's CD input with the game's CD attenuation. */
void pc_movie_tick(void)
{
    if (!m.active || !m.playing)
        return;
    pc_sound_lock();
    ++m.fields;
    for (int until = due(); m.playing && m.audio_index < until; ++m.audio_index) {
        unsigned char sector[SECTOR];
        if (!pc_asset_stream_sector(m.asset, m.audio_index, sector)) {
            pc_xa_close(m.asset);
            m.playing = 0; /* the end of the stream */
            break;
        }
        if (sector[2] & 4) { /* real-time ADPCM */
            unsigned char atv[4];
            pc_xa_attenuation_get(atv);
            pc_xa_play_sector(m.asset, m.audio_index, sector, atv);
        }
    }
    pc_sound_unlock();
}

/* Takes the next frame once its last sector is due: its run-length codes are decoded and held (m.held_sector). */
static int take_frame(void)
{
    int first = m.frame_sector, last;
    if (!assemble(&first, work.frame, &last))
        return 0; /* the frames have ended: the picture holds */
    if (last >= due())
        return 0;
    pc_str_decode_vlc(work.frame, work.codes, work.table);
    m.held_sector = first;
    m.frame_sector = last + 1;
    return 1;
}

static uint64_t hash(const unsigned char* p, size_t n)
{
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++)
        h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

static void noop(void* unused) { (void)unused; }

static void rebuild_codes(int first)
{
    int last;
    if (!assemble(&first, work.frame, &last))
        pc_unimplemented("cannot reconstruct movie frame");
    pc_str_decode_vlc(work.frame, work.codes, work.table);
}

void pc_movie_restore(void)
{
    if (!m.active)
        return;

    pc_str_build_vlc_table(work.table);
    if (m.staged_sector >= 0) {
        rebuild_codes(m.staged_sector);
        pc_str_decode_picture(work.codes, WIDTH, HEIGHT, work.staged);
    }
    if (m.visible) {
        rebuild_codes(m.shown_sector);
        pc_rt_call(noop, NULL);
        pc_str_decode_picture(work.codes, WIDTH, HEIGHT, picture);
    }
    if (m.held_sector >= 0)
        rebuild_codes(m.held_sector);
}

static void show(void)
{
    pc_rt_call(noop, NULL);
    memcpy(picture, work.staged, sizeof picture);
    m.shown_hash = hash(picture, sizeof picture);
    m.shown_sector = m.staged_sector;
    m.visible = 1;
    pc_display_movie = 1; /* the presenters show the picture (pc_movie_picture) */
    pc_display_env(-1, (const int[4]) { 0, 0, WIDTH, HEIGHT }); /* (no frame: the picture is its own) */
}

const unsigned char* pc_movie_picture(void)
{
    return m.visible ? picture : NULL;
}

void pc_movie_start(int asset)
{
    memset(&m, 0, sizeof m);
    m.active = 1;
    m.playing = 1;
    m.held_sector = m.staged_sector = m.shown_sector = -1;
    pc_str_build_vlc_table(work.table);
    m.asset = asset;
    pc_xa_reset(asset);
}

enum pc_movie_step_result pc_movie_step(unsigned (*poll)(void), void (*unmask)(void),
    unsigned shown_at, int limit, unsigned skip)
{
    if (m.phase == SHOW_PICTURE) {
        unsigned pressed = poll();
        if (((unsigned)vs_main_frameCount() - shown_at) >= (unsigned)limit)
            return PC_MOVIE_LIMIT;
        int already_shown = m.visible;
        show();
        if (already_shown)
            unmask();
        if (pressed & skip)
            return PC_MOVIE_SKIP;
    }

    int first = m.phase == FIRST_FRAME;
    if (first && !take_frame())
        return PC_MOVIE_WAIT;

    if (m.phase != NEXT_FRAME) {
        pc_str_decode_picture(work.codes, WIDTH, HEIGHT, work.staged);
        m.staged_sector = m.held_sector;
    }

    /* Hold the next frame's codes before showing the staged picture, with
     * one more vsync between taking the codes and showing the picture. */
    m.phase = take_frame() ? SHOW_PICTURE : NEXT_FRAME;
    return first ? PC_MOVIE_PRIMED : PC_MOVIE_WAIT;
}

void pc_movie_stop(void)
{
    pc_xa_close(m.asset);
    m.playing = 0;
    m.visible = 0;
    m.active = 0;
    pc_spu_clear_cd();
}
