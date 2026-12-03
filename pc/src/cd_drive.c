/* Host CD drive: the libds command layer and its ready-callback system, over the disc's streams (asset_catalog.c serves the sectors:
 * the extracted tree's ENDING.XA, or the image). The intro movie is not here: movie.c plays TITLE.STR itself.
 *
 * Normal file loads stay synchronous (pc_asset_read in asset_catalog.c, from main.c's _diskInitRead). This drive serves what must run
 * in time with the game: real-time XA audio (the ending's music, main.c's state machine). A read command makes the drive deliver
 * sectors from the vsync tick (pc_cd_tick) at the disc's rate, 75 or 150 sectors a second for normal or double speed, as the PS1
 * drive does:
 *  - in real-time ADPCM mode (DslModeRT), XA audio sectors (matching the Setfilter file/channel when DslModeSF is set) play through
 *    the SPU's CD input (xa_audio.c) and never reach the CPU;
 *  - other sectors are data: the ready callback (or the DsStartReadySystem handler) gets DslDataReady and can copy the sector with
 *    DsGetSector.
 * Commands take effect at once; their completion callbacks (DslComplete) are delivered at the next tick, as interrupts that follow
 * the command. */
#include "psx_types.h" /* psx_long: the SDK's 32-bit long on every build */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void (*ready_cb)(unsigned char, unsigned char*);
typedef void (*system_cb)(unsigned char, unsigned char*, psx_ulong*);

int pc_asset_stream_sector(int lba, unsigned char* out); /* asset_catalog.c: a raw 2352-byte sector, 0 past the data */
void pc_asset_stream_close(void);

extern void pc_log(const char*);
void pc_xa_play_sector(const unsigned char* sector, const unsigned char atv[4]);
void pc_xa_reset(void);
void pc_spu_clear_cd(void);

enum {
    SECTOR = 2352,
    /* libds commands, mode bits and interrupt kinds (include/psx/libds.h). */
    Nop = 0x01, Setloc = 0x02, ReadN = 0x06, Standby = 0x07, Stop = 0x08,
    Pause = 0x09, Init = 0x0A, Mute = 0x0B, Demute = 0x0C, Setfilter = 0x0D, Setmode = 0x0E,
    Getparam = 0x0F, GetlocL = 0x10, GetlocP = 0x11, SeekL = 0x15,
    SeekP = 0x16, ReadS = 0x1B,
    ModeSpeed = 0x80, ModeRT = 0x40, ModeSize1 = 0x20, ModeSize0 = 0x10,
    ModeSF = 0x08,
    DataReady = 1, Complete = 2, DataEnd = 4, DiskError = 5,
    StatRead = 0x20, StatStandby = 0x02,
    Ready = 1, Busy = 2,
};

static struct {
    int reading, muted;
    int lba, setloc;       /* next sector; Setloc target */
    int mode;              /* Setmode byte */
    unsigned char filter_file, filter_chan;
    unsigned char atv[4];  /* CD(L)->L, CD(L)->R, CD(R)->R, CD(R)->L */
    unsigned fraction;     /* sector clock: 60000ths of a sector */
    unsigned char sector[SECTOR];
    int sector_lba, sector_read; /* current data sector; DsGetSector offset */
    ready_cb ready;
    struct {
        int active;
        system_cb func;
        ready_cb saved_ready;
    } system;
    /* Command completions waiting for the next tick. */
    struct {
        ready_cb cb;
        unsigned char intr, result[8];
    } done[8];
    int done_count, next_id;
} cd = { .atv = { 0x80, 0, 0x80, 0 }, .next_id = 1, .sector_lba = -1 };

static int bcd(int v) { return v / 10 * 16 + v % 10; }
static int from_bcd(int b) { return b / 16 * 10 + b % 16; }
static int loc_to_lba(const unsigned char* p)
{
    return (from_bcd(p[0]) * 60 + from_bcd(p[1])) * 75 + from_bcd(p[2]) - 150;
}
static void lba_to_loc(int lba, unsigned char* p)
{
    lba += 150;
    p[0] = bcd(lba / 4500);
    p[1] = bcd(lba / 75 % 60);
    p[2] = bcd(lba % 75);
    p[3] = 0;
}

/* snapshot.c and state_rewind.c, before restoring a state into this process: the
 * sector files a stream keeps open are closed (the next sector opens them again). */
void pc_cd_release(void) { pc_asset_stream_close(); }

static unsigned char status(void)
{
    return StatStandby | (cd.reading ? StatRead : 0);
}

static void complete(ready_cb cb, unsigned char intr, const unsigned char* result)
{
    if (!cb)
        return;
    if (cd.done_count == 8) {
        fprintf(stderr, "[cd] completion queue full; callback dropped\n");
        return;
    }
    cd.done[cd.done_count].cb = cb;
    cd.done[cd.done_count].intr = intr;
    memcpy(cd.done[cd.done_count].result, result, 8);
    ++cd.done_count;
}

static void stop_reading(void)
{
    cd.reading = 0;
    pc_spu_clear_cd(); /* the drive's ADPCM output stops with it */
}

/* Executes a drive command; result gets up to 8 response bytes. */
static void execute(unsigned char com, const unsigned char* param, unsigned char* result)
{
    memset(result, 0, 8);
    switch (com) {
    case Setloc:
        if (param)
            cd.setloc = loc_to_lba(param);
        break;
    case ReadN:
    case ReadS:
        if (!cd.reading)
            cd.fraction = 0;
        cd.lba = cd.setloc;
        cd.reading = 1;
        pc_xa_reset();
        break;
    case SeekL:
    case SeekP:
        cd.reading = 0;
        cd.lba = cd.setloc;
        break;
    case Pause:
    case Stop:
        stop_reading();
        break;
    case Init:
        stop_reading();
        cd.mode = 0;
        cd.muted = 0;
        break;
    case Mute:
        cd.muted = 1;
        pc_spu_clear_cd();
        break;
    case Demute:
        cd.muted = 0;
        break;
    case Setfilter:
        if (param) {
            cd.filter_file = param[0];
            cd.filter_chan = param[1];
        }
        break;
    case Setmode:
        if (param)
            cd.mode = param[0];
        break;
    case Getparam:
        result[1] = cd.mode;
        result[3] = cd.filter_file;
        result[4] = cd.filter_chan;
        break;
    case GetlocL:
        /* Header and subheader of the last data sector. */
        if (cd.sector_lba >= 0)
            memcpy(result, cd.sector + 12, 8);
        break;
    case GetlocP: {
        int lba = cd.reading ? cd.lba : cd.setloc;
        unsigned char rel[4], abs[4];
        lba_to_loc(lba - 150, rel);
        lba_to_loc(lba, abs);
        result[0] = 1; /* track 1, index 1 */
        result[1] = 1;
        memcpy(result + 2, rel, 3);
        memcpy(result + 5, abs, 3);
        return;
    }
    default:
        break;
    }
    result[0] = status();
}

int DsControl(unsigned char com, unsigned char* param, unsigned char* result)
{
    unsigned char response[8];
    execute(com, param, response);
    if (result)
        memcpy(result, response, 8);
    return 1;
}
/* Blocking form: commands already complete before returning. */
int DsControlB(unsigned char com, unsigned char* param, unsigned char* result)
{
    return DsControl(com, param, result);
}

int DsCommand(unsigned char com, unsigned char* param, ready_cb cbsync, int count)
{
    unsigned char result[8];
    (void)count; /* retries: host commands do not fail */
    execute(com, param, result);
    complete(cbsync, Complete, result);
    int id = cd.next_id++;
    if (cd.next_id <= 0)
        cd.next_id = 1;
    return id;
}

/* Set mode, set location, then the command, as one queued packet. */
int DsPacket(unsigned char mode, unsigned char* pos, unsigned char com, ready_cb func, int count)
{
    unsigned char result[8];
    execute(Setmode, &mode, result);
    if (pos)
        execute(Setloc, pos, result);
    return DsCommand(com, 0, func, count);
}

ready_cb DsReadyCallback(ready_cb func)
{
    ready_cb old = cd.ready;
    cd.ready = func;
    return old;
}

/* Hands every data sector to func (with DslDataReady) until
 * DsEndReadySystem, which also pauses the drive. count (retries) is unused. */
int DsStartReadySystem(system_cb func, int count)
{
    (void)count;
    if (cd.system.active)
        return 0;
    cd.system.active = 1;
    cd.system.func = func;
    cd.system.saved_ready = cd.ready;
    return 1;
}

void DsEndReadySystem(void)
{
    if (cd.system.active) {
        cd.ready = cd.system.saved_ready;
        unsigned char result[8];
        execute(Pause, 0, result);
    }
    cd.system.active = 0;
}

int DsSystemStatus(void) { return cd.done_count ? Busy : Ready; }

/* Copies `size` words of the current data sector, continuing where the last
 * call stopped. The data starts after the header (DslModeSize1, 2340-byte
 * sectors) or after the subheader (2048 and 2328-byte modes). */
int DsGetSector(void* madr, int size)
{
    int start = (cd.mode & ModeSize1) ? 12 : cd.sector[15] == 1 ? 16 : 24;
    int limit = (cd.mode & ModeSize1) ? 2340 : (cd.mode & ModeSize0) ? 2328 : 2048;
    int bytes = size * 4;
    if (cd.sector_read + bytes > limit)
        bytes = limit - cd.sector_read;
    if (bytes > 0) {
        memcpy(madr, cd.sector + start + cd.sector_read, bytes);
        cd.sector_read += bytes;
    }
    return 1;
}

unsigned char* DsIntToPos(int i, unsigned char* p)
{
    lba_to_loc(i, p);
    return p;
}

/* Drive commands complete synchronously, so there is no queue to flush. */
void DsFlush(void) { cd.done_count = 0; }

int DsMix(unsigned char* attenuation)
{
    memcpy(cd.atv, attenuation, 4);
    return 1;
}
/* The CD-to-SPU attenuation the game last set (movie.c plays the movie's XA sectors with it, as the drive does the ending's). */
void pc_cd_attenuation(unsigned char atv[4]) { memcpy(atv, cd.atv, 4); }

int DsInit(void)
{
    pc_log("CD drive: XA audio (pc/src/cd_drive.c)");
    return 1;
}

/* ---- Drive clock --------------------------------------------------------- */
static void deliver_sector(void)
{
    if (!pc_asset_stream_sector(cd.lba, cd.sector)) {
        unsigned char result[8] = { status() };
        cd.reading = 0;
        if (cd.system.active && cd.system.func)
            cd.system.func(DataEnd, result, 0);
        else if (cd.ready)
            cd.ready(DataEnd, result);
        return;
    }
    int lba = cd.lba++;
    int submode = cd.sector[18], form2_audio = cd.sector[15] == 2 && (submode & 4);
    if (form2_audio && (cd.mode & ModeRT)) {
        if (!cd.muted
            && (!(cd.mode & ModeSF)
                || (cd.sector[16] == cd.filter_file && cd.sector[17] == cd.filter_chan)))
            pc_xa_play_sector(cd.sector, cd.atv);
        return;
    }
    cd.sector_lba = lba;
    cd.sector_read = 0;
    unsigned char result[8];
    result[0] = status();
    memcpy(result + 1, cd.sector + 12, 7); /* position and subheader */
    if (cd.system.active && cd.system.func)
        cd.system.func(DataReady, result, 0);
    else if (cd.ready)
        cd.ready(DataReady, result);
}

/* Once per vsync (pc_tick): pending completions, then this field's sectors. */
void pc_cd_tick(void)
{
    /* Callbacks may queue further commands: those complete next tick. */
    int pending = cd.done_count;
    struct {
        ready_cb cb;
        unsigned char intr, result[8];
    } due[8];
    memcpy(due, cd.done, sizeof due);
    cd.done_count = 0;
    for (int i = 0; i < pending; i++)
        due[i].cb(due[i].intr, due[i].result);
    if (!cd.reading)
        return;
    /* 59.94 fields a second: 75 * 1001 / 60000 sectors per field at 1x. */
    cd.fraction += ((cd.mode & ModeSpeed) ? 150 : 75) * 1001;
    while (cd.reading && cd.fraction >= 60000) {
        cd.fraction -= 60000;
        deliver_sector();
    }
}
