/* PC replacements for the Sony libspu/libsnd calls the game's sound driver
 * makes, over the software SPU (audio_spu.cpp), plus the driver's clock.
 * On the PS1 the driver runs from a root-counter 2 interrupt at about 240 Hz
 * (reload 0x44E8); here each tick is one slice (pc_audio_slice: the tick, the
 * register sync and a tick's worth of audio), run by the audio thread when
 * there is an audio device and four per field on the game thread otherwise
 * (audio_output.c). The driver's state is shared with game logic as on the
 * PS1, where the timer interrupt could land between any two instructions:
 * the commands mask it (DisableEvent -> pc_sound_mask) and everything here
 * takes the sound lock. Sample banks and streams upload directly to SPU RAM. */
#include "snapshot.h"
#include "psx_types.h" /* psx_long: the SDK's 32-bit long on every build */
#include "audio.h"
#include "sound_stream.h"
#include <stdio.h>
#include <stdlib.h>

static psx_long (*driver_tick)(void);
PC_SNAPSHOT_POINTERS(driver_tick, 1); /* (the game's tick function: a place in the image) */
static int tick_enabled, reverb_depth_left, reverb_depth_right;

/* SpuStart resets the SPU and leaves SPUCNT enabled and unmuted (0xC000), as
 * the SDK initialisation does; the driver then edits SPUCNT directly. */
void SpuStart(void)
{
    pc_sound_lock();
    pc_sound_stream_stop();
    pc_spu_reset();
    pc_spu_set_control(0xC000);
    pc_sound_unlock();
}
void SpuQuit(void) {}
psx_long SpuSetNoiseClock(psx_long clock)
{
    pc_spu_set_noise_clock((int)clock);
    return clock;
}
psx_long SpuSetReverb(psx_long on)
{
    pc_spu_set_reverb((int)on);
    return on;
}
void SsUtReverbOn(void) { pc_spu_set_reverb(1); }
void SsUtReverbOff(void) { pc_spu_set_reverb(0); }
psx_long SpuSetReverbModeType(psx_long mode)
{
    pc_spu_set_reverb_mode((int)mode, reverb_depth_left, reverb_depth_right, 1);
    return 0;
}
void SpuSetReverbModeDepth(short left, short right)
{
    reverb_depth_left = left;
    reverb_depth_right = right;
    pc_spu_set_reverb_mode(pc_spu_get_reverb_mode(), left, right, 2 | 4);
}
void SpuGetReverbModeType(psx_long* mode) { *mode = pc_spu_get_reverb_mode(); }
void SpuSetCommonMasterVolume(short left, short right) { pc_spu_set_master_volume(left, right); }
void SpuGetVoiceEnvelope(int voice, short* envx) { *envx = pc_spu_get_envelope(voice); }
/* Root counter 2 is only used to clock the sound driver. */
psx_long SetRCnt(psx_ulong spec, unsigned short target, psx_long mode)
{
    (void)spec;
    (void)target;
    (void)mode;
    return 1;
}
psx_long StartRCnt(psx_ulong spec)
{
    (void)spec;
    return 1;
}

void pc_audio_set_tick(psx_long (*fn)(void))
{
    pc_sound_lock();
    driver_tick = fn;
    pc_sound_unlock();
}
/* The driver's own EnableEvent/DisableEvent of its timer event (boot_sdk.c): disabling masks the
 * tick as the PS1's interrupt mask did, which here also waits out a tick in progress on the audio
 * thread and keeps the next one off until the enable (the sound commands' bracket, 25AC.c
 * vs_audio_mixerDispatchCommand). */
void pc_audio_enable_tick(int enabled)
{
    if (!enabled)
        pc_sound_mask();
    tick_enabled = enabled;
    if (enabled)
        pc_sound_unmask();
}

/* One slice, under the sound lock (the audio thread holds it for the whole of it, so a game thread's
 * sound call or command lands between two slices, never inside one). */
void pc_audio_slice(short* out, int frames)
{
    pc_sound_lock();
    if (driver_tick && tick_enabled)
        driver_tick();
    pc_spu_sync_registers();
    pc_xa_stream_fill(frames);
    /* Service a crossing after rendering the entire slice, at the same
     * point as the old address IRQ handler. Repeat registers and uploads
     * must not affect any samples from the slice that saw the crossing. */
    if (pc_spu_render(out, frames, pc_sound_stream_watch_block()))
        pc_sound_stream_advance();
    pc_sound_unlock();
}

void pc_audio_frame(void)
{
    if (pc_audio_device_clocked())
        return;
    /* 44100 / 59.94 = 735.735 frames per field: carry the fraction so the
     * output rate matches what the sound card consumes. */
    static unsigned remainder;
    short buffer[200 * 2];
    remainder += 44100 * 1001;
    int total = remainder / 60000;
    remainder %= 60000;
    int chunk[4] = { total / 4, total / 4, total / 4, total - 3 * (total / 4) };
    static int frames;
    if (getenv("ROOD_AUDIO_DEBUG") && ++frames % 120 == 0)
        fprintf(stderr, "[audio] frame %d tick=%p enabled=%d\n", frames, (void*)driver_tick, tick_enabled);
    for (int i = 0; i < 4; ++i) {
        pc_audio_slice(buffer, chunk[i]);
        pc_audio_output_push(buffer, chunk[i]);
    }
}

/* libcd CdMix sets the CD-audio attenuation (four bytes); xa_audio.c applies them to the XA streams. */
extern void pc_xa_attenuation(const unsigned char atv[4]);
int CdMix(void* attenuation)
{
    pc_xa_attenuation(attenuation);
    return 1;
}
/* The driver times its own tick with root counter 2 (GetRCnt before/after)
 * into a load average; on the host the tick is effectively free, so the
 * counter advances by one per read (a one-count tick, never a wrap). */
psx_long GetRCnt(psx_ulong spec)
{
    static psx_long count;
    (void)spec;
    return ++count & 0xffff;
}
psx_long StopRCnt(psx_ulong spec)
{
    (void)spec;
    return 1;
}
