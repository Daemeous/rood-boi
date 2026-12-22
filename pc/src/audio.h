/* Native audio: software SPU (audio_spu.cpp), SDK replacements and the sound
 * driver clock (audio_libspu.c), and host output (audio_output.c). */
#pragma once
#include "psx_types.h" /* psx_long */
/* Game units (boot_sdk.c) include this too, and on Windows they are compiled
 * with long as long long (build_boot.py lp64_longs) while host units keep a
 * 4-byte long: no plain long here (pc/tools/decl_mismatch.py --windows). unsigned int is 4
 * bytes on every target, and needs no <stdint.h>, which game units can't include. */
void pc_spu_sync_registers(void);
/* Returns whether a voice decoded the watched ADPCM block during this slice.
 * Zero as the block address disables observation. */
int pc_spu_render(short* out, int frames, unsigned watch_block);
void pc_spu_reset(void);
void pc_spu_set_control(unsigned short value);
#define PC_SPU_RAM_SIZE (512u * 1024)
void pc_spu_upload(unsigned int addr, const void* data, unsigned int size);
/* Bank override operations hold the sound lock in the bank loader. */
void pc_spu_register_sample_override(unsigned addr, const short* pcm, unsigned count,
    unsigned loop_start, unsigned loop_end, unsigned bank_addr);
void pc_spu_unregister_sample_bank(unsigned bank_addr);
int pc_spu_has_sample_override(unsigned addr);
void pc_spu_rebind_sample_overrides(void);
int pc_spu_sample_loop(unsigned addr, unsigned repeat, unsigned end,
    unsigned* loop_start, unsigned* loop_end);
int pc_spu_dump_sample(unsigned addr, unsigned repeat, unsigned end, const char* path);
unsigned long long pc_spu_ram_digest(void);
/* Bank diagnostics only. The caller holds the sound lock while reading RAM. */
const unsigned char* pc_spu_ram_data(unsigned* reverb_start);
unsigned long long pc_audio_digest(const void* data, unsigned int size);
int pc_spu_status_json(char* out, int size);
void pc_spu_set_reverb(int on);
void pc_spu_set_reverb_mode(int type, int depth_left, int depth_right, int mask);
int pc_spu_get_reverb_mode(void);
void pc_spu_set_noise_clock(int clock);
short pc_spu_get_envelope(int voice);
void pc_spu_set_master_volume(short left, short right);
/* CD-audio input (XA streams, xa_audio.c), 44.1 kHz stereo frames. */
void pc_spu_push_cd(const short* frames, int count);
int pc_spu_cd_pending(void);
void pc_spu_clear_cd(void);
/* Shared XA decoder, also used by the movie. Sector playback holds the sound lock. */
void pc_xa_reset(int asset);
void pc_xa_close(int asset);
void pc_xa_attenuation_get(unsigned char atv[4]);
void pc_xa_play_sector(int asset, int index, const unsigned char* sector, const unsigned char atv[4]);
/* Ending XA clock and active sector index, called under the sound lock. */
void pc_xa_stream_fill(int frames);
int pc_xa_stream_index(void);

void pc_audio_output_push(const short* frames, int count);
void pc_audio_output_start(void);
/* A gain over master_volume (the photo mode's ducking; 1: none), ramped as the volume is. */
void pc_audio_output_duck(float gain);
void pc_audio_set_tick(psx_long (*fn)(void));
void pc_audio_enable_tick(int enabled);
/* The field-clocked sound (no audio device, ROOD_AUDIO=none or wav): a vsync's four slices on the game
 * thread. With a device it does nothing: the audio thread clocks the sound itself. */
void pc_audio_frame(void);
/* One slice of sound under the sound lock: a driver tick (at about 240 Hz), the register sync and `frames`
 * frames of SPU output. */
void pc_audio_slice(short* out, int frames);
/* The lock between the game thread and the audio thread (audio_output.c), recursive: held by the audio
 * thread for each slice, by the game thread for each SDK sound call, sound command (the driver's timer
 * event masked: pc_sound_mask until pc_sound_unmask) and around a save state or rewind. */
void pc_sound_lock(void);
void pc_sound_unlock(void);
void pc_sound_mask(void);
void pc_sound_unmask(void);
/* Whether the audio thread runs the sound (so pc_audio_frame has nothing to do), and the photo mode's
 * stop of it. */
int pc_audio_device_clocked(void);
void pc_audio_pause(int on);
