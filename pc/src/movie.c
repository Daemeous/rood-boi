/* The intro movie's host stream player (movie.h). It does what the emulated drive, the St* ring, the MDEC and the title's strip loop
 * did together for TITLE.STR, at the same moments, so the game's timing words (frame k shown once the sector clock has completed frame
 * k + 1, and one more vsync) and the sound are unchanged:
 *  - the sector clock: 150 sectors a second (double speed) delivered from the vsync tick, 150 * 1001 / 60000 sectors a field;
 *  - audio sectors go to xa_audio.c at that moment with the game's CD attenuation (cd_drive.c), so the game's fades act as before;
 *  - video sectors are assembled into whole frames (a frame starts only at its first sector; an incomplete one is dropped when the next
 *    begins), queued, and taken in order by pc_movie_step;
 *  - a frame's Huffman step and picture decode run at the moments the title ran them (str_decode.c: the same arithmetic), into 320 x 224
 *    RGB; the picture reaches the window as a host RGB texture of the presenters, not through the game's VRAM.
 * State records the stream position and frame references. After a restore,
 * the video data and pictures are reconstructed from the asset. */
#include "movie.h"
#include "psx_types.h"
#include <stdint.h>
#include <string.h>

void DecDCTvlcBuild(uint16_t* table);
int DecDCTvlc2(psx_ulong* bs, psx_ulong* buf, uint16_t* table);
void pc_str_decode_picture(const uint32_t* codes, int width, int height, unsigned char* rgb);

#include "asset_catalog.h"
#include "audio.h"
void pc_unimplemented(const char* name) __attribute__((noreturn));
int VSync(int mode);
extern int pc_display_movie;
void pc_display_env(int x, int y, int w, int h);
void pc_rt_call(void (*fn)(void*), void* arg);

enum {
    SECTOR = 2336, /* from the subheader (asset_catalog.c) */
    DATA_AT = 8,   /* the sector's data, after the subheader */
    WIDTH = 320,
    HEIGHT = 224,
    FRAME_DATA = 2016,
    MAX_SECTORS = 16,
    RING = 6,
    CODES_BYTES = 0x23000,  /* the run-length codes of a frame (the title's buffer) */
    SECTORS_A_SECOND = 150, /* double speed */
    FREE = 0,
    FILLING,
    COMPLETE,
    WAIT_LIMIT = 2000, /* vsyncs a frame is awaited before the stream starts again */
};

enum movie_phase {
    FIRST_FRAME,
    NEXT_FRAME,
    SHOW_PICTURE,
};

typedef struct {
    int state, first_sector;
    uint32_t frame_count, wanted, got;
} frame_t;

static struct {
    uint16_t table[34816]; /* DECDCTTAB */
    uint32_t frames[RING][MAX_SECTORS * FRAME_DATA / sizeof(uint32_t)];
    uint32_t codes[CODES_BYTES / sizeof(uint32_t)];
    unsigned char staged[WIDTH * HEIGHT * 3];
} work __attribute__((section(".bss.rood_host")));

static struct {
    int active, reading, asset, index, count, head, visible;
    unsigned fraction; /* the sector clock, 60000ths of a sector */
    uint64_t shown_hash;
    enum movie_phase phase;
    int waits_left;
    int held_sector, staged_sector, shown_sector;
    frame_t frames[RING];
} m;

/* Written on the game thread after earlier renderer requests finish. */
static unsigned char picture[WIDTH * HEIGHT * 3] __attribute__((section(".bss.rood_host")));
/* engine_host.c's reload scan: the picture's bytes are pixels, never a pointer. */
int pc_movie_picture_holds(const void* p) { return (const unsigned char*)p >= picture && (const unsigned char*)p < picture + sizeof picture; }

/* ---- the stream: sectors in, whole frames out ---- */
static frame_t* newest(void) { return m.count ? &m.frames[(m.head + m.count - 1) % RING] : NULL; }

static void pop_free(void)
{
    while (m.count && m.frames[m.head].state == FREE) {
        m.head = (m.head + 1) % RING;
        --m.count;
    }
}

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

static void video_sector(const unsigned char* raw)
{
    video_header h;
    if (!read_video_header(raw, &h))
        return;
    frame_t* f = newest();
    if (!f || f->state != FILLING || f->frame_count != h.frame) {
        if (f && f->state == FILLING) { /* a new frame: an incomplete one is dropped */
            f->state = FREE;
            --m.count;
        }
        if (h.chunk != 0 || m.count == RING)
            return; /* a frame starts only at its first sector; no room: it is dropped */
        f = &m.frames[(m.head + m.count) % RING];
        ++m.count;
        f->state = FILLING;
        f->first_sector = m.index - 1;
        f->frame_count = h.frame;
        f->wanted = (1u << h.chunks) - 1;
        f->got = 0;
    }
    if (f->got & (1u << h.chunk))
        return;
    f->got |= 1u << h.chunk;
    copy_chunk(work.frames[f - m.frames], raw, h.chunk);
    if (f->got == f->wanted)
        f->state = COMPLETE;
}

static void deliver_sector(void)
{
    unsigned char sector[SECTOR];
    if (!pc_asset_stream_sector(m.asset, m.index, sector)) {
        pc_xa_close(m.asset);
        m.reading = 0; /* the end of the stream */
        return;
    }
    ++m.index;
    if (sector[2] & 4) { /* real-time ADPCM: audio goes to the SPU's CD input */
        unsigned char atv[4];
        pc_xa_attenuation_get(atv);
        pc_xa_play_sector(m.asset, m.index - 1, sector, atv);
        return;
    }
    video_sector(sector);
}

void pc_movie_tick(void)
{
    if (!m.active || !m.reading)
        return;
    pc_sound_lock();
    m.fraction += SECTORS_A_SECOND * 1001; /* 59.94 fields a second */
    while (m.reading && m.fraction >= 60000) {
        m.fraction -= 60000;
        deliver_sector();
    }
    pc_sound_unlock();
}

/* The oldest complete frame (a frame still filling holds the later ones back), or -1. */
static int complete_frame(void)
{
    for (int i = 0; i < m.count; i++) {
        frame_t* f = &m.frames[(m.head + i) % RING];
        if (f->state == FILLING)
            break;
        if (f->state == COMPLETE)
            return (m.head + i) % RING;
    }
    return -1;
}

static void restart(void)
{
    m.index = 0;
    m.count = m.head = 0;
    m.fraction = 0;
    m.reading = 1;
    m.waits_left = WAIT_LIMIT;
    pc_xa_reset(m.asset);
}

/* Consume a complete frame even on the last allowed vsync or at EOF. If
 * none is ready, reserve the caller's next wait against this attempt's budget. */
static int take_frame(void)
{
    int index = complete_frame();
    if (index < 0) {
        if (!m.reading || !m.waits_left)
            restart();
        --m.waits_left;
        return 0;
    }
    frame_t* f = &m.frames[index];
    DecDCTvlc2((psx_ulong*)work.frames[index], (psx_ulong*)work.codes, work.table);
    m.held_sector = f->first_sector;
    f->state = FREE;
    pop_free();
    m.waits_left = WAIT_LIMIT;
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

/* Reassemble the recorded chunks in stream order. A zero mask asks for
 * the whole frame, whose chunk count is in its first sector. */
static int rebuild_frame_locked(int first, uint32_t mask, void* dest)
{
    unsigned char raw[SECTOR];
    video_header start;
    if (!pc_asset_stream_sector(m.asset, first, raw) || !read_video_header(raw, &start) || start.chunk)
        return 0;

    if (!mask)
        mask = (1u << start.chunks) - 1;
    copy_chunk(dest, raw, 0);
    mask &= ~1u;
    for (int index = first + 1; mask; ++index) {
        video_header h;
        if (!pc_asset_stream_sector(m.asset, index, raw))
            return 0;
        if (!read_video_header(raw, &h))
            continue;
        if (h.frame != start.frame)
            return 0;
        if (mask & (1u << h.chunk)) {
            copy_chunk(dest, raw, h.chunk);
            mask &= ~(1u << h.chunk);
        }
    }
    return 1;
}

static int rebuild_frame(int first, uint32_t mask, void* dest)
{
    pc_sound_lock(); /* the sector reader is shared with the ending's audio thread */
    int ok = rebuild_frame_locked(first, mask, dest);
    pc_sound_unlock();
    return ok;
}

static void rebuild_codes(int first)
{
    uint32_t frame[MAX_SECTORS * FRAME_DATA / sizeof(uint32_t)] = { 0 };
    if (!rebuild_frame(first, 0, frame))
        pc_unimplemented("cannot reconstruct movie frame");
    DecDCTvlc2((psx_ulong*)frame, (psx_ulong*)work.codes, work.table);
}

void pc_movie_restore(void)
{
    if (!m.active)
        return;

    DecDCTvlcBuild(work.table);
    for (int i = 0; i < m.count; ++i) {
        int slot = (m.head + i) % RING;
        const frame_t* f = &m.frames[slot];
        if (f->state != FREE && !rebuild_frame(f->first_sector, f->got, work.frames[slot]))
            pc_unimplemented("cannot reconstruct movie ring");
    }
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
    pc_display_env(0, 0, WIDTH, HEIGHT);
}

const unsigned char* pc_movie_picture(void)
{
    return m.visible ? picture : NULL;
}

void pc_movie_start(int asset)
{
    memset(&m, 0, sizeof m);
    m.active = 1;
    m.held_sector = m.staged_sector = m.shown_sector = -1;
    DecDCTvlcBuild(work.table);
    m.asset = asset;
    restart();
    --m.waits_left; /* the first step follows the caller's first wait */
}

enum pc_movie_step_result pc_movie_step(unsigned (*poll)(void), void (*unmask)(void),
    unsigned shown_at, int limit, unsigned skip)
{
    if (m.phase == SHOW_PICTURE) {
        unsigned pressed = poll();
        if ((unsigned)(VSync(-1) - shown_at) >= (unsigned)limit)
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
    m.reading = 0;
    m.visible = 0;
    m.active = 0;
    pc_spu_clear_cd();
}
