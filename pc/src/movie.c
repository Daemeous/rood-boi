/* The intro movie's host stream player (movie.h). It does what the emulated drive, the St* ring, the MDEC and the title's strip loop
 * did together for TITLE.STR, at the same moments, so the game's timing words (frame k shown once the sector clock has completed frame
 * k + 1, and one more vsync) and the sound are unchanged:
 *  - the sector clock: 150 sectors a second (double speed) delivered from the vsync tick, 150 * 1001 / 60000 sectors a field;
 *  - audio sectors go to xa_audio.c at that moment with the game's CD attenuation (cd_drive.c), so the game's fades act as before;
 *  - video sectors are assembled into whole frames (a frame starts only at its first sector; an incomplete one is dropped when the next
 *    begins), queued, and taken in order by pc_movie_play;
 *  - a frame's Huffman step and picture decode run at the moments the title ran them (str_decode.c: the same arithmetic), into 320 x 224
 *    RGB; the picture reaches the window as a host RGB texture of the presenters, not through the game's VRAM.
 * State: the small struct below and the work the game allocated (its heap); both are saved with a save state. The host copy of the picture is not
 * (it is made again from the picture). */
#include "movie.h"
#include "psx_types.h"
#include <stdint.h>
#include <string.h>

int DecDCTvlc2(psx_ulong* bs, psx_ulong* buf, uint16_t* table);
void pc_str_decode_picture(const uint32_t* codes, int width, int height, unsigned char* rgb);

#include "asset_catalog.h"
void pc_xa_attenuation_get(unsigned char atv[4]);
void pc_xa_play_sector(const unsigned char* sector, const unsigned char atv[4]);
void pc_xa_reset(void);
void pc_spu_clear_cd(void);
void pc_vblank_wait(void);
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

typedef struct {
    int state;
    uint32_t frame_count, wanted, got;
    unsigned char data[MAX_SECTORS * FRAME_DATA];
} frame_t;

typedef struct {
    uint16_t table[34816]; /* DECDCTTAB */
    frame_t frames[RING];
    unsigned char codes[CODES_BYTES];         /* the held frame's codes */
    unsigned char staged[WIDTH * HEIGHT * 3]; /* the picture of the frame taken, not yet shown */
    unsigned char shown[WIDTH * HEIGHT * 3];
} work_t;

static struct {
    work_t* work;
    int reading, asset, index, count, head, visible;
    unsigned fraction; /* the sector clock, 60000ths of a sector */
    uint64_t shown_hash;
} m;

/* Not state: the picture the presenters read (a host copy of the shown RGB, taken after the renderer has finished the last one), and the hash it holds. */
static unsigned char picture[WIDTH * HEIGHT * 3] __attribute__((section(".bss.rood_host")));
/* engine_host.c's reload scan: the picture's bytes are pixels, never a pointer. */
int pc_movie_picture_holds(const void* p) { return (const unsigned char*)p >= picture && (const unsigned char*)p < picture + sizeof picture; }
static uint64_t picture_hash __attribute__((section(".data.rood_host"))) = 0;

size_t pc_movie_work_size(void) { return sizeof(work_t); }

/* ---- the stream: sectors in, whole frames out ---- */
static frame_t* newest(void) { return m.count ? &m.work->frames[(m.head + m.count - 1) % RING] : NULL; }

static void pop_free(void)
{
    while (m.count && m.work->frames[m.head].state == FREE) {
        m.head = (m.head + 1) % RING;
        --m.count;
    }
}

static void video_sector(const unsigned char* raw)
{
    const unsigned char* data = raw + DATA_AT;
    uint16_t id, sec_count, n_sectors;
    uint32_t frame_count;
    memcpy(&id, data, 2);
    memcpy(&sec_count, data + 4, 2);
    memcpy(&n_sectors, data + 6, 2);
    memcpy(&frame_count, data + 8, 4);
    if (id != 0x0160 || n_sectors == 0 || n_sectors > MAX_SECTORS || sec_count >= n_sectors || frame_count < 1)
        return;
    frame_t* f = newest();
    if (!f || f->state != FILLING || f->frame_count != frame_count) {
        if (f && f->state == FILLING) { /* a new frame: an incomplete one is dropped */
            f->state = FREE;
            --m.count;
        }
        if (sec_count != 0 || m.count == RING)
            return; /* a frame starts only at its first sector; no room: it is dropped */
        f = &m.work->frames[(m.head + m.count) % RING];
        ++m.count;
        f->state = FILLING;
        f->frame_count = frame_count;
        f->wanted = (1u << n_sectors) - 1;
        f->got = 0;
    }
    if (f->got & (1u << sec_count))
        return;
    f->got |= 1u << sec_count;
    memcpy(f->data + sec_count * FRAME_DATA, data + 32, FRAME_DATA);
    if (f->got == f->wanted)
        f->state = COMPLETE;
}

static void deliver_sector(void)
{
    unsigned char sector[SECTOR];
    if (!pc_asset_stream_sector(m.asset, m.index, sector)) {
        m.reading = 0; /* the end of the stream */
        return;
    }
    ++m.index;
    if (sector[2] & 4) { /* real-time ADPCM: audio goes to the SPU's CD input */
        unsigned char atv[4];
        pc_xa_attenuation_get(atv);
        pc_xa_play_sector(sector, atv);
        return;
    }
    video_sector(sector);
}

void pc_movie_tick(void)
{
    if (!m.work || !m.reading)
        return;
    m.fraction += SECTORS_A_SECOND * 1001; /* 59.94 fields a second */
    while (m.reading && m.fraction >= 60000) {
        m.fraction -= 60000;
        deliver_sector();
    }
}

/* The oldest complete frame (a frame still filling holds the later ones back), or -1. */
static int complete_frame(void)
{
    for (int i = 0; i < m.count; i++) {
        frame_t* f = &m.work->frames[(m.head + i) % RING];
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
    pc_xa_reset();
}

/* The next frame's Huffman step into work->codes; while the stream is still filling, a vsync at a time is waited. */
static void take_frame(void)
{
    for (;;) {
        int index = complete_frame();
        for (int tries = WAIT_LIMIT; index < 0 && m.reading && tries > 0; tries--) {
            pc_vblank_wait();
            index = complete_frame();
        }
        if (index < 0) { /* a stalled or ended stream: from its start again */
            restart();
            continue;
        }
        frame_t* f = &m.work->frames[index];
        DecDCTvlc2((psx_ulong*)f->data, (psx_ulong*)m.work->codes, m.work->table);
        f->state = FREE;
        pop_free();
        return;
    }
}

static uint64_t hash(const unsigned char* p, size_t n)
{
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++)
        h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

static void noop(void* unused) { (void)unused; }

/* The shown picture as the presenters read it. The renderer thread may still be presenting the last one; it has finished every earlier
 * request once a call to it returns. */
static void copy_picture(void)
{
    pc_rt_call(noop, NULL);
    memcpy(picture, m.work->shown, sizeof picture);
    picture_hash = m.shown_hash;
}

static void show(void)
{
    memcpy(m.work->shown, m.work->staged, sizeof m.work->shown);
    m.shown_hash = hash(m.work->shown, sizeof m.work->shown);
    m.visible = 1;
    copy_picture();
    pc_display_movie = 1; /* the presenters show the picture (pc_movie_picture) */
    pc_display_env(0, 0, WIDTH, HEIGHT);
}

const unsigned char* pc_movie_picture(void)
{
    if (!m.work || !m.visible)
        return NULL;
    if (!picture_hash || picture_hash != m.shown_hash)
        copy_picture(); /* a state resumed or rewound to: the picture is in the work */
    return picture;
}

void pc_movie_start(int asset, void* work, void (*build_table)(unsigned short*))
{
    memset(&m, 0, sizeof m);
    m.work = work;
    memset(work, 0, sizeof(work_t));
    build_table(m.work->table);
    m.asset = asset;
    restart();
    take_frame(); /* the first frame, held */
}

int pc_movie_play(unsigned (*poll)(void), void (*unmask)(void), unsigned shown_at, int limit, unsigned skip)
{
    for (int shown = 0;;) {
        pc_str_decode_picture((const uint32_t*)m.work->codes, WIDTH, HEIGHT, m.work->staged); /* the held frame's picture */
        take_frame();                                                                           /* the next, held */
        pc_vblank_wait();
        unsigned pressed = poll();
        if ((unsigned)(VSync(-1) - shown_at) >= (unsigned)limit)
            return 0;
        show();
        if (++shown != 1)
            unmask();
        if (pressed & skip)
            return 1;
    }
}

void pc_movie_stop(void)
{
    m.reading = 0;
    m.visible = 0;
    m.work = NULL;
    pc_spu_clear_cd();
}
