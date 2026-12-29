/* AKAO sample banks. The sequencer still owns its bank ids and instrument table. */
#include "snapshot.h"
#include "asset_catalog.h"
#include "audio.h"
#include "sound_bank.h"
#include <stdbool.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "lua/lua_runtime.h"

extern bool pc_sample_replace; /* project_settings.cpp */

typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
#include "game/include/sound.h"

enum {
    BANK_HEADER_SIZE = 0x40,
    INSTRUMENT_COUNT = PC_SOUND_BANK_CAPACITY,
    STREAM_END = 0x3100, /* capture area and the driver's cutscene double buffer */
    MUSIC_BASE = 0x35100,
    EFFECT_BASE = 0xb100,
    MUSIC_SLOT_SIZE = 0x20000,
    EFFECT_SLOT_SIZE = 0x8000,
    MUSIC_BANK_SELECT = 0x10000,
    BANK_STREAM_ACTIVE = 1
};

struct bank_header {
    char magic[4];
    int id;
    unsigned reserved[2];
    unsigned addr, sample_bytes, first, count;
    unsigned tail[8];
};

struct bank_destination {
    unsigned first, addr;
    int slot;
};

struct loaded_bank {
    enum pc_sound_bank_kind kind;
    struct bank_destination dest;
    unsigned count, size, declared_first;
    int akao_id, asset_id;
};

extern FSoundInstrumentInfo g_InstrumentInfo[INSTRUMENT_COUNT];
extern FSoundChannelConfig* g_pActiveMusicConfig;
extern FSoundGlobalFlags g_Sound_GlobalFlags;
extern int vs_audio_driverMixBehavior;
extern int vs_audio_samplesSoundEffectBankIds[3];

/* The stream cursor and its relocated header are driver state. */
struct bank_stream {
    unsigned char* instrument_dst;
    unsigned addr, sample_bytes_left, instrument_bytes_left;
    enum pc_sound_bank_kind kind;
    int slot;
} vs_audio_samplesBankStream;
PC_SNAPSHOT_POINTERS(vs_audio_samplesBankStream.instrument_dst, 1); /* (a place in g_InstrumentInfo: a static) */
extern struct bank_header vs_audio_samplesBankChunkHeader;

/* Typed views of the sequencer's saved bank bindings and stream header. */
static struct pc_sound_music_bank_ids* const music_ids = &vs_audio_musicBankIds;
static int* const effect_ids = vs_audio_samplesSoundEffectBankIds;
static struct bank_header* const stream_header = &vs_audio_samplesBankChunkHeader;
static int bank_result;

static struct loaded_bank loaded_banks[INSTRUMENT_COUNT] __attribute__((section(".bss.rood_host")));
static int restore_pending __attribute__((section(".bss.rood_host")));
static const char bank_kinds[][9] = { "declared", "music", "effect" };

_Static_assert(sizeof(struct bank_header) == BANK_HEADER_SIZE, "AKAO bank header size");
_Static_assert(sizeof(FSoundInstrumentInfo) == 16, "AKAO instrument size");

static int bank_asset(int id)
{
    /* WAVE file numbers are the decimal AKAO bank ids. */
    if (id < 0 || id > 9999)
        return -1;
    char path[sizeof "SOUND/WAVE0000.DAT"];
    snprintf(path, sizeof path, "SOUND/WAVE%04d.DAT", id);
    int asset = pc_asset_find(path);
    return pc_asset_bytes(asset) >= BANK_HEADER_SIZE ? asset : -1;
}

static int read_header(const void* bytes, unsigned size, struct bank_header* header)
{
    if (!bytes || size < sizeof *header)
        return 0;
    memcpy(header, bytes, sizeof *header);
    return memcmp(header->magic, "AKAO", 4) == 0
        && header->count > 0 && header->count <= INSTRUMENT_COUNT
        && header->sample_bytes <= PC_SPU_RAM_SIZE;
}

static int bank_fits(const struct bank_header* header, struct bank_destination dest)
{
    return dest.first < INSTRUMENT_COUNT && header->count <= INSTRUMENT_COUNT - dest.first
        && dest.addr < PC_SPU_RAM_SIZE && header->sample_bytes <= PC_SPU_RAM_SIZE - dest.addr;
}

static int large_music_bank(const struct bank_header* header)
{
    return header->count > 32 || header->sample_bytes > MUSIC_SLOT_SIZE;
}

static struct bank_destination music_destination(int slot)
{
    return (struct bank_destination){ 0x40 + 0x20 * slot, MUSIC_BASE + MUSIC_SLOT_SIZE * slot, slot };
}

static int music_bank_slot(const struct bank_header* header)
{
    if (large_music_bank(header))
        return 0;
    int flags = g_pActiveMusicConfig->ActiveChannelMask ? g_pActiveMusicConfig->StatusFlags : 0;
    return (flags & 0x20) || (!(flags & 0x40) && (vs_audio_driverMixBehavior & MUSIC_BANK_SELECT));
}

static int vs_audio_samplesChooseSoundEffectBankDestination(int* bytes, int* first, int* addr, int slot)
{
    (void)bytes;
    int index = slot == 1 || slot == 2 ? slot : 0;
    *first = 0x80 + 0x20 * index;
    *addr = EFFECT_BASE + EFFECT_SLOT_SIZE * index;
    return slot;
}

static struct bank_destination choose_destination(enum pc_sound_bank_kind kind,
    const struct bank_header* header, int slot)
{
    if (kind == PC_SOUND_BANK_MUSIC) {
        return music_destination(music_bank_slot(header));
    }
    if (kind == PC_SOUND_BANK_EFFECT) {
        int first, addr;
        slot = slot == 1 || slot == 2 ? slot : 0;
        vs_audio_samplesChooseSoundEffectBankDestination(NULL, &first, &addr, slot);
        return (struct bank_destination){ first, addr, slot };
    }
    return (struct bank_destination){ header->first, header->addr, -1 };
}

static void bind_bank(enum pc_sound_bank_kind kind, const struct bank_header* header, int slot)
{
    if (kind == PC_SOUND_BANK_MUSIC) {
        if (g_pActiveMusicConfig->ActiveChannelMask == 0)
            g_pActiveMusicConfig->StatusFlags &= ~0x60;
        if (large_music_bank(header)) {
            music_ids->primary = 0;
            music_ids->alternate = 0;
        }
        if (slot || large_music_bank(header))
            g_Sound_GlobalFlags.MixBehavior &= ~MUSIC_BANK_SELECT;
        else
            g_Sound_GlobalFlags.MixBehavior |= MUSIC_BANK_SELECT;

        int* dst = slot ? &music_ids->alternate : &music_ids->primary;
        int* other = slot ? &music_ids->primary : &music_ids->alternate;
        *dst = header->id;
        if (*other == header->id)
            *other = 0;
    } else if (kind == PC_SOUND_BANK_EFFECT) {
        for (int i = 0; i < 3; ++i) {
            if (effect_ids[i] == header->id)
                effect_ids[i] = 0;
        }
        effect_ids[slot] = header->id;
    }
}

int pc_sound_bank_choose_music(const void* bytes, int* first, int* addr)
{
    struct bank_header header;
    if (!read_header(bytes, PC_SOUND_BANK_SIZE_UNKNOWN, &header))
        return -1;
    pc_sound_lock();
    pc_sound_bank_restore_uploads();
    struct bank_destination dest = choose_destination(PC_SOUND_BANK_MUSIC, &header, 0);
    bind_bank(PC_SOUND_BANK_MUSIC, &header, dest.slot);
    *first = dest.first;
    *addr = dest.addr;
    pc_sound_unlock();
    return dest.slot;
}

static void Sound_CopyAndRelocateInstruments(const void* source,
    FSoundInstrumentInfo* dest, int addr, int count)
{
    if (dest != source)
        memcpy(dest, source, count * sizeof(*dest));
    for (int i = 0; i < count; ++i) {
        dest[i].StartAddr += addr;
        dest[i].LoopAddr += addr;
    }
}

static int overlaps(unsigned a, unsigned a_size, unsigned b, unsigned b_size)
{
    return a_size && b_size && a < b + b_size && b < a + a_size;
}

static void forget_bank(struct loaded_bank* bank)
{
    pc_spu_unregister_sample_bank(bank->dest.addr);
    bank->count = 0;
}

static void forget_overwritten(enum pc_sound_bank_kind kind, struct bank_destination dest,
    const struct bank_header* header)
{
    for (unsigned i = 0; i < INSTRUMENT_COUNT; ++i) {
        struct loaded_bank* bank = &loaded_banks[i];
        if (!bank->count)
            continue;
        if (overlaps(dest.first, header->count, bank->dest.first, bank->count)
            || overlaps(dest.addr, header->sample_bytes, bank->dest.addr, bank->size)
            || (bank->kind == kind && kind != PC_SOUND_BANK_DECLARED
                && (bank->akao_id == header->id || (kind == PC_SOUND_BANK_MUSIC && large_music_bank(header)))))
            forget_bank(bank);
    }
}

static void store_bank(enum pc_sound_bank_kind kind, struct bank_destination dest,
    const struct bank_header* header, int asset)
{
    loaded_banks[dest.first] = (struct loaded_bank){
        kind, dest, header->count, header->sample_bytes, header->first, header->id, asset
    };
}

static unsigned le16(const unsigned char* p) { return p[0] | (unsigned)p[1] << 8; }
static uint32_t le32(const unsigned char* p) { return le16(p) | (uint32_t)le16(p + 2) << 16; }

struct sample_wav {
    short* pcm;
    unsigned count, loop_start, loop_end;
};

static int read_sample_wav(FILE* file, struct sample_wav* wav)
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
    unsigned bytes = 0, alignment = 0;
    int have_smpl = 0;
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
            if (length < sizeof fmt || fread(fmt, 1, sizeof fmt, file) != sizeof fmt)
                return 0;
            unsigned channels = le16(fmt + 2), rate = le32(fmt + 4);
            alignment = channels * 2;
            if (le16(fmt) != 1 || (channels != 1 && channels != 2) || !rate ||
                le32(fmt + 8) != (uint64_t)rate * alignment ||
                le16(fmt + 12) != alignment || le16(fmt + 14) != 16)
                return 0;
        } else if (!memcmp(chunk, "data", 4) && data < 0) {
            data = (long)offset;
            bytes = length;
        } else if (!memcmp(chunk, "smpl", 4) && !have_smpl) {
            unsigned char smpl[36], loop[24];
            if (length < sizeof smpl || fread(smpl, 1, sizeof smpl, file) != sizeof smpl)
                return 0;
            unsigned loops = le32(smpl + 28);
            if (loops) {
                if (loops > (length - sizeof smpl) / sizeof loop ||
                    fread(loop, 1, sizeof loop, file) != sizeof loop)
                    return 0;
                wav->loop_start = le32(loop + 8);
                unsigned last = le32(loop + 12); /* RIFF includes the final sample */
                if (last < wav->loop_start || last == UINT32_MAX)
                    return 0;
                wav->loop_end = last + 1;
            }
            have_smpl = 1;
        }
        offset += padded;
    }
    if (!alignment || data < 0 || !bytes || bytes % alignment ||
        wav->loop_end > bytes / alignment || fseek(file, data, SEEK_SET))
        return 0;

    unsigned char* raw = malloc(bytes);
    if (!raw || fread(raw, 1, bytes, file) != bytes) {
        free(raw);
        return 0;
    }
    wav->pcm = (short*)raw;
    wav->count = bytes / alignment;
    for (unsigned i = 0; i < wav->count; ++i)
        wav->pcm[i] = (short)le16(raw + i * alignment); /* stereo uses the left channel */
    return 1;
}

static void load_sample_overrides(struct bank_destination dest, const struct bank_header* header, int asset)
{
    if (!pc_sample_replace)
        return;
    const char* path = pc_asset_path(asset);
    if (!path)
        return;
    const char* name = strrchr(path, '/');
    name = name ? name + 1 : path;
    unsigned end = dest.addr + header->sample_bytes;
    for (unsigned i = 0; i < header->count; ++i) {
        const FSoundInstrumentInfo* instrument = &g_InstrumentInfo[dest.first + i];
        unsigned start = instrument->StartAddr;
        if (start >= PC_SPU_RAM_SIZE || (start & 7))
            continue;
        char relative[64];
        snprintf(relative, sizeof relative, "audio/samples/%s/%u.wav", name, header->first + i);
        char* found = pc_user_plugin_file(relative);
        if (!found)
            continue;
        struct stat st;
        FILE* file = !stat(found, &st) && S_ISREG(st.st_mode) ? fopen(found, "rb") : NULL;
        struct sample_wav wav = {0};
        if (file && read_sample_wav(file, &wav)) {
            if (!wav.loop_end && start >= dest.addr) {
                unsigned loop_start, loop_end;
                if (pc_spu_sample_loop(start, instrument->LoopAddr, end, &loop_start, &loop_end) && loop_end <= wav.count) {
                    wav.loop_start = loop_start;
                    wav.loop_end = loop_end;
                }
            }
            pc_spu_register_sample_override(start, wav.pcm, wav.count, wav.loop_start, wav.loop_end, dest.addr);
            free(wav.pcm);
        } else {
            fprintf(stderr, "[sample] ignored %s: expected a readable mono or stereo 16-bit PCM WAV with valid loop bounds\n",
                found);
        }
        if (file)
            fclose(file);
        free(found);
    }
}

static FILE* open_bank_log(void)
{
    /* stderr is replayed by snapshots. Keep these host diagnostics separate. */
    const char* path = getenv("ROOD_SPU_BANK_LOG");
    return path && *path ? fopen(path, "a") : NULL;
}

static void log_bank_event(const char* event)
{
    FILE* log = open_bank_log();
    if (log) {
        fprintf(log, "[spu-bank] %s\n", event);
        fclose(log);
    }
}

static void record_upload(enum pc_sound_bank_kind kind, struct bank_destination dest,
    const struct bank_header* header, int asset)
{
    store_bank(kind, dest, header, asset);
    load_sample_overrides(dest, header, asset);
    FILE* log = open_bank_log();
    if (log) {
        const char* path = pc_asset_path(asset);
        fprintf(log, "[spu-bank] %s %d %d %d %u %u %u %u %s\n", bank_kinds[kind],
            dest.slot, header->id, asset, dest.first, header->count, dest.addr, header->sample_bytes,
            path ? path : "-");
        fclose(log);
    }
}

static int load_bank(enum pc_sound_bank_kind kind, const void* bytes, unsigned size, int slot,
    const struct bank_destination* override)
{
    struct bank_header header;
    pc_sound_lock();
    bank_result = -1;
    if (!read_header(bytes, size, &header)) {
        pc_sound_unlock();
        return -1;
    }

    int asset = bank_asset(header.id);
    if (size == PC_SOUND_BANK_SIZE_UNKNOWN && asset >= 0)
        size = pc_asset_sectors(asset) * 2048u; /* (the disc queue reads whole sectors: the file and its last sector's padding) */
    unsigned instrument_bytes = header.count * sizeof(FSoundInstrumentInfo);
    struct bank_destination dest = override ? *override : choose_destination(kind, &header, slot);
    if (!bank_fits(&header, dest) || size < BANK_HEADER_SIZE + instrument_bytes + header.sample_bytes) {
        pc_sound_unlock();
        return -1;
    }

    pc_sound_bank_restore_uploads();
    const unsigned char* instruments = (const unsigned char*)bytes + BANK_HEADER_SIZE;
    bind_bank(kind, &header, dest.slot);
    pc_spu_upload(dest.addr, instruments + instrument_bytes, header.sample_bytes);
    Sound_CopyAndRelocateInstruments(instruments, &g_InstrumentInfo[dest.first], dest.addr, header.count);
    forget_overwritten(kind, dest, &header);
    record_upload(kind, dest, &header, asset);
    bank_result = 0;
    pc_sound_unlock();
    return kind == PC_SOUND_BANK_MUSIC ? dest.slot : 0;
}

int pc_sound_bank_load(enum pc_sound_bank_kind kind, const void* bytes, unsigned size, int slot)
{
    return load_bank(kind, bytes, size, slot, NULL);
}

int pc_sound_bank_upload(const void* bytes, int first, int addr)
{
    struct bank_destination dest = { first, addr, -1 };
    return load_bank(PC_SOUND_BANK_DECLARED, bytes, PC_SOUND_BANK_SIZE_UNKNOWN, 0, &dest);
}

static enum pc_sound_bank_kind stream_kind(unsigned declared_addr)
{
    if (declared_addr == MUSIC_BASE)
        return PC_SOUND_BANK_MUSIC;
    if (declared_addr == EFFECT_BASE)
        return PC_SOUND_BANK_EFFECT;
    return PC_SOUND_BANK_DECLARED;
}

static unsigned stream_first(void)
{
    switch (vs_audio_samplesBankStream.kind) {
    case PC_SOUND_BANK_MUSIC: return music_destination(vs_audio_samplesBankStream.slot).first;
    case PC_SOUND_BANK_EFFECT: return 0x80 + 0x20 * vs_audio_samplesBankStream.slot;
    default: return stream_header->first;
    }
}

int pc_sound_bank_begin_stream(void)
{
    pc_sound_lock();
    memset(&vs_audio_samplesBankStream, 0, sizeof vs_audio_samplesBankStream);
    g_Sound_GlobalFlags.ControlLatches |= BANK_STREAM_ACTIVE;
    pc_sound_unlock();
    return 0;
}

int pc_sound_bank_upload_chunk(const void* bytes, unsigned size, int slot)
{
    const unsigned char* data = bytes;
    struct bank_stream* stream = &vs_audio_samplesBankStream;
    int remaining;
    pc_sound_lock();
    if (!(g_Sound_GlobalFlags.ControlLatches & BANK_STREAM_ACTIVE))
        goto done;
    if (size && !bytes)
        goto invalid;

    if (!stream->instrument_dst) {
        struct bank_header header;
        if (!read_header(bytes, size, &header))
            goto invalid;

        enum pc_sound_bank_kind kind = stream_kind(header.addr);
        struct bank_destination dest = choose_destination(kind, &header, slot);
        if (!bank_fits(&header, dest))
            goto invalid;

        pc_sound_bank_restore_uploads();
        bind_bank(kind, &header, dest.slot);
        forget_overwritten(kind, dest, &header);
        *stream_header = header;
        stream_header->addr = dest.addr;
        /* Capture the chosen slot before the header's destination is relocated. */
        stream->kind = kind;
        stream->slot = dest.slot;
        stream->addr = dest.addr;
        stream->sample_bytes_left = header.sample_bytes;
        stream->instrument_dst = (unsigned char*)&g_InstrumentInfo[dest.first];
        stream->instrument_bytes_left = header.count * sizeof(FSoundInstrumentInfo);
        data += BANK_HEADER_SIZE;
        size -= BANK_HEADER_SIZE;
    }

    if (size && stream->instrument_bytes_left) {
        unsigned chunk = size < stream->instrument_bytes_left ? size : stream->instrument_bytes_left;
        memcpy(stream->instrument_dst, data, chunk);
        stream->instrument_dst += chunk;
        stream->instrument_bytes_left -= chunk;
        data += chunk;
        size -= chunk;
        if (stream->instrument_bytes_left == 0) {
            FSoundInstrumentInfo* instruments = &g_InstrumentInfo[stream_first()];
            Sound_CopyAndRelocateInstruments(instruments, instruments, stream_header->addr, stream_header->count);
        }
    }
    if (size && stream->sample_bytes_left) {
        unsigned chunk = size < stream->sample_bytes_left ? size : stream->sample_bytes_left;
        pc_spu_upload(stream->addr, data, chunk);
        stream->addr += chunk;
        stream->sample_bytes_left -= chunk;
        bank_result = 0;
    }

    if (!stream->sample_bytes_left && !stream->instrument_bytes_left) {
        const struct bank_header* header = stream_header;
        struct bank_destination dest = { stream_first(), header->addr, stream->slot };
        record_upload(stream->kind, dest, header, bank_asset(header->id));
        bank_result = 0;
        g_Sound_GlobalFlags.ControlLatches &= ~BANK_STREAM_ACTIVE;
    }
    goto done;

invalid:
    bank_result = -1;
    stream->sample_bytes_left = 0;
    g_Sound_GlobalFlags.ControlLatches &= ~BANK_STREAM_ACTIVE;
done:
    remaining = stream->sample_bytes_left;
    pc_sound_unlock();
    return remaining;
}

int pc_sound_bank_result(void)
{
    pc_sound_lock();
    int result = bank_result;
    pc_sound_unlock();
    return result;
}

void pc_sound_bank_forget_uploads(void)
{
    /* Some restore paths copy the sequencer's memory after loading the SPU. */
    restore_pending = 1; /* caller holds the sound lock */
}

void pc_sound_bank_reset(void)
{
    memset(loaded_banks, 0, sizeof loaded_banks);
    restore_pending = 0;
    bank_result = 0;
    log_bank_event("reset");
}

void pc_sound_bank_clear_music(void)
{
    pc_sound_lock();
    for (unsigned i = 0; i < INSTRUMENT_COUNT; ++i)
        if (loaded_banks[i].count && loaded_banks[i].kind == PC_SOUND_BANK_MUSIC)
            forget_bank(&loaded_banks[i]);
    log_bank_event("clear-music");
    pc_sound_unlock();
}

void pc_sound_bank_overwrite(unsigned address, unsigned size)
{
    for (unsigned i = 0; i < INSTRUMENT_COUNT; ++i) {
        struct loaded_bank* bank = &loaded_banks[i];
        if (bank->count && overlaps(address, size, bank->dest.addr, bank->size))
            forget_bank(bank);
    }
}

static int stream_in_progress(void)
{
    return (g_Sound_GlobalFlags.ControlLatches & BANK_STREAM_ACTIVE)
        && vs_audio_samplesBankStream.instrument_dst;
}

static void restore_bank(enum pc_sound_bank_kind kind, int id, struct bank_destination dest,
    const unsigned char* ram, unsigned reverb_start)
{
    int asset = bank_asset(id);
    if (asset < 0)
        return;
    unsigned size = pc_asset_sectors(asset) * 2048u; /* the loader's padded read */
    unsigned char* bytes = malloc(size);
    struct bank_header header;
    if (!bytes)
        return;
    if (!pc_asset_read(asset, 0, size, bytes) || !read_header(bytes, size, &header) || header.id != id)
        goto done;
    if (kind == PC_SOUND_BANK_DECLARED)
        dest = choose_destination(kind, &header, 0);
    unsigned instrument_bytes = header.count * sizeof(FSoundInstrumentInfo);
    if (!bank_fits(&header, dest) || size < BANK_HEADER_SIZE + instrument_bytes + header.sample_bytes)
        goto done;
    if (stream_in_progress() &&
        (overlaps(dest.first, header.count, stream_first(), stream_header->count)
            || overlaps(dest.addr, header.sample_bytes, stream_header->addr, stream_header->sample_bytes)))
        goto done;

    FSoundInstrumentInfo instruments[INSTRUMENT_COUNT];
    Sound_CopyAndRelocateInstruments(bytes + BANK_HEADER_SIZE, instruments, dest.addr, header.count);
    if (memcmp(instruments, &g_InstrumentInfo[dest.first], instrument_bytes))
        goto done;
    /* The reverb can write into the top of RAM. Compare the bank bytes below it. */
    unsigned comparable = dest.addr < reverb_start ? reverb_start - dest.addr : 0;
    if (comparable > header.sample_bytes)
        comparable = header.sample_bytes;
    if (!memcmp(bytes + BANK_HEADER_SIZE + instrument_bytes, ram + dest.addr, comparable)) {
        store_bank(kind, dest, &header, asset);
        load_sample_overrides(dest, &header, asset);
    }
done:
    free(bytes);
}

void pc_sound_bank_restore_uploads(void)
{
    if (!restore_pending)
        return;
    restore_pending = 0;
    memset(loaded_banks, 0, sizeof loaded_banks);
    if (!pc_asset_source_present()) {
        pc_spu_rebind_sample_overrides();
        return;
    }
    unsigned reverb_start;
    const unsigned char* ram = pc_spu_ram_data(&reverb_start);
    /* The title loader owns these declared destinations. The other stock
     * bank ids are saved by the sequencer, including the active slot. */
    restore_bank(PC_SOUND_BANK_DECLARED, 0, (struct bank_destination){0}, ram, reverb_start);
    restore_bank(PC_SOUND_BANK_DECLARED, 5, (struct bank_destination){0}, ram, reverb_start);
    if (music_ids->primary)
        restore_bank(PC_SOUND_BANK_MUSIC, music_ids->primary, music_destination(0), ram, reverb_start);
    if (music_ids->alternate)
        restore_bank(PC_SOUND_BANK_MUSIC, music_ids->alternate, music_destination(1), ram, reverb_start);
    for (int slot = 0; slot < 3; ++slot) {
        int id = effect_ids[slot];
        if (id)
            restore_bank(PC_SOUND_BANK_EFFECT, id, choose_destination(PC_SOUND_BANK_EFFECT, NULL, slot),
                ram, reverb_start);
    }
    pc_spu_rebind_sample_overrides();
}

int pc_sound_bank_dump_sample(int bank_id, unsigned instrument, const char* path)
{
    int frames = -1;
    pc_sound_lock();
    pc_sound_bank_restore_uploads();
    for (unsigned i = 0; i < INSTRUMENT_COUNT; ++i) {
        const struct loaded_bank* bank = &loaded_banks[i];
        unsigned offset = instrument - bank->declared_first;
        if (bank->akao_id != bank_id || offset >= bank->count)
            continue;
        const FSoundInstrumentInfo* info = &g_InstrumentInfo[bank->dest.first + offset];
        if (info->StartAddr >= bank->dest.addr)
            frames = pc_spu_dump_sample(info->StartAddr, info->LoopAddr, bank->dest.addr + bank->size, path);
        break;
    }
    pc_sound_unlock();
    return frames;
}

unsigned long long pc_audio_digest(const void* data, unsigned size)
{
    const unsigned char* bytes = data;
    unsigned long long hash = 14695981039346656037ull;
    for (unsigned i = 0; i < size; ++i)
        hash = (hash ^ bytes[i]) * 1099511628211ull;
    return hash;
}

static int compare_ranges(const void* a, const void* b)
{
    const struct pc_sound_ram_range* left = a;
    const struct pc_sound_ram_range* right = b;
    return (left->address > right->address) - (left->address < right->address);
}

void pc_sound_bank_get_view(struct pc_sound_bank_view* view)
{
    pc_sound_lock();
    pc_sound_bank_restore_uploads();
    view->bank_count = view->reserved_count = view->free_count = 0;
    struct pc_sound_ram_range used[PC_SOUND_BANK_CAPACITY + PC_SOUND_BANK_RESERVED_CAPACITY];
    unsigned used_count = 0;
    for (unsigned i = 0; i < INSTRUMENT_COUNT; ++i) {
        const struct loaded_bank* bank = &loaded_banks[i];
        if (!bank->count)
            continue;
        struct pc_sound_bank_entry* entry = &view->banks[view->bank_count++];
        *entry = (struct pc_sound_bank_entry){
            bank_kinds[bank->kind], pc_asset_path(bank->asset_id), bank->dest.slot, bank->akao_id,
            bank->asset_id, bank->dest.first, bank->count, bank->dest.addr, bank->size, bank->declared_first, {0}
        };
        for (unsigned j = 0; j < bank->count; ++j)
            if (pc_spu_has_sample_override(g_InstrumentInfo[bank->dest.first + j].StartAddr))
                entry->override_bits[j / 8] |= 1u << (j % 8);
        if (bank->size)
            used[used_count++] = (struct pc_sound_ram_range){ bank->dest.addr, bank->dest.addr + bank->size };
    }
    unsigned reverb_start;
    pc_spu_ram_data(&reverb_start);
    view->reserved[view->reserved_count++] = (struct pc_sound_ram_range){ 0, STREAM_END };
    if (reverb_start < PC_SPU_RAM_SIZE)
        view->reserved[view->reserved_count++] = (struct pc_sound_ram_range){ reverb_start, PC_SPU_RAM_SIZE };
    if (stream_in_progress() && stream_header->sample_bytes)
        view->reserved[view->reserved_count++] = (struct pc_sound_ram_range){
            stream_header->addr, stream_header->addr + stream_header->sample_bytes
        };
    pc_sound_unlock();

    for (unsigned i = 0; i < view->reserved_count; ++i)
        used[used_count++] = view->reserved[i];
    qsort(used, used_count, sizeof *used, compare_ranges);
    unsigned cursor = 0;
    for (unsigned i = 0; i < used_count; ++i) {
        if (cursor < used[i].address)
            view->free_ranges[view->free_count++] = (struct pc_sound_ram_range){ cursor, used[i].address };
        if (cursor < used[i].end)
            cursor = used[i].end;
    }
    if (cursor < PC_SPU_RAM_SIZE)
        view->free_ranges[view->free_count++] = (struct pc_sound_ram_range){ cursor, PC_SPU_RAM_SIZE };
}

static void append_json(char* out, int size, int* used, const char* format, ...)
    __attribute__((format(printf, 4, 5)));
static void append_json(char* out, int size, int* used, const char* format, ...)
{
    if (*used < 0 || *used >= size)
        return;
    va_list args;
    va_start(args, format);
    int written = vsnprintf(out + *used, size - *used, format, args);
    va_end(args);
    *used = written < 0 || written >= size - *used ? -1 : *used + written;
}

static void ranges_json(char* out, int size, int* used, const struct pc_sound_ram_range* ranges, unsigned count)
{
    for (unsigned i = 0; i < count; ++i)
        append_json(out, size, used, "%s{\"address\":%u,\"end\":%u,\"size\":%u}",
            i ? "," : "", ranges[i].address, ranges[i].end, ranges[i].end - ranges[i].address);
}

int pc_sound_bank_status_json(char* out, int size)
{
    struct pc_sound_bank_view view;
    unsigned long long ram, instruments;
    pc_sound_lock();
    pc_sound_bank_get_view(&view);
    ram = pc_spu_ram_digest();
    instruments = pc_audio_digest(g_InstrumentInfo, sizeof g_InstrumentInfo);
    pc_sound_unlock();
    int used = 0;
    append_json(out, size, &used,
        "{\"ram_fnv1a\":\"%016llx\",\"instruments_fnv1a\":\"%016llx\",\"ram_size\":%u,\"banks\":[",
        ram, instruments, PC_SPU_RAM_SIZE);
    for (unsigned i = 0; i < view.bank_count; ++i) {
        const struct pc_sound_bank_entry* bank = &view.banks[i];
        append_json(out, size, &used,
            "%s{\"kind\":\"%s\",\"slot\":%d,\"first_instrument\":%u,\"instrument_count\":%u,\"declared_first\":%u,"
            "\"address\":%u,\"end\":%u,\"size\":%u,\"akao_id\":%d,\"asset_id\":%d,\"asset\":",
            i ? "," : "", bank->kind, bank->slot, bank->first_instrument, bank->instrument_count, bank->declared_first,
            bank->address, bank->address + bank->size, bank->size, bank->akao_id, bank->asset_id);
        /* bank_asset only resolves names of the form SOUND/WAVE####.DAT. */
        if (bank->asset)
            append_json(out, size, &used, "\"%s\"", bank->asset);
        else
            append_json(out, size, &used, "null");
        int listed = 0;
        for (unsigned j = 0; j < bank->instrument_count; ++j) {
            if (bank->override_bits[j / 8] & (1u << (j % 8))) {
                append_json(out, size, &used, "%s%u", listed ? "," : ",\"overrides\":[", bank->declared_first + j);
                listed = 1;
            }
        }
        append_json(out, size, &used, "%s}", listed ? "]" : "");
    }
    append_json(out, size, &used, "],\"reserved_ranges\":[");
    ranges_json(out, size, &used, view.reserved, view.reserved_count);
    append_json(out, size, &used, "],\"free_ranges\":[");
    ranges_json(out, size, &used, view.free_ranges, view.free_count);
    append_json(out, size, &used, "]}");
    return size > 0 ? used : -1;
}
