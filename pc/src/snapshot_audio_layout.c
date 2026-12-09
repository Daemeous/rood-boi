#include "sound.h"
#include "pc/src/game/SLUS_010.40/main.h"
#include "pc/src/snapshot_audio_layout.h"

/* The sequencer's cursors and LFO tables are native pointers. An SFX
 * channel's identity is a sound number or its buffer's native address. */
const snapshot_channel_layout pc_snapshot_channel_layout = {
    .bytes = sizeof(FSoundChannel),
    .data_links = {
        __builtin_offsetof(FSoundChannel, ProgramCounter),
        __builtin_offsetof(FSoundChannel, LoopStartPc[0]),
        __builtin_offsetof(FSoundChannel, LoopStartPc[1]),
        __builtin_offsetof(FSoundChannel, LoopStartPc[2]),
        __builtin_offsetof(FSoundChannel, LoopStartPc[3]),
        __builtin_offsetof(FSoundChannel, ReturnProgramCounter),
        __builtin_offsetof(FSoundChannel, Keymap),
        __builtin_offsetof(FSoundChannel, VibratoWave),
        __builtin_offsetof(FSoundChannel, TremeloWave),
        __builtin_offsetof(FSoundChannel, AutoPanWave),
    },
    .sound_identity = __builtin_offsetof(FSoundChannel, SfxKey),
};

const snapshot_sound_file_layout pc_snapshot_sound_file_layout = {
    .config_bytes = sizeof(FSoundChannelConfig),
    .file_bytes = sizeof(soundData_t),
    .config_links = {
        __builtin_offsetof(FSoundChannelConfig, SequencePatchTable),
        __builtin_offsetof(FSoundChannelConfig, KeymapTable),
        __builtin_offsetof(FSoundChannelConfig, noteRemapTable),
    },
    .identity = __builtin_offsetof(FSoundChannelConfig, sequenceBase),
    .file_links = {
        __builtin_offsetof(soundData_t, currentMusicData),
        __builtin_offsetof(soundData_t, musicData[0]),
        __builtin_offsetof(soundData_t, musicData[1]),
        __builtin_offsetof(soundData_t, musicData[2]),
        __builtin_offsetof(soundData_t, musicData[3]),
        __builtin_offsetof(soundData_t, musicQueueSlot[0]),
        __builtin_offsetof(soundData_t, musicQueueSlot[1]),
        __builtin_offsetof(soundData_t, musicQueueSlot[2]),
        __builtin_offsetof(soundData_t, musicQueueSlot[3]),
        __builtin_offsetof(soundData_t, sfxData[0]),
        __builtin_offsetof(soundData_t, sfxData[1]),
        __builtin_offsetof(soundData_t, sfxData[2]),
        __builtin_offsetof(soundData_t, sfxQueueSlot[0]),
        __builtin_offsetof(soundData_t, sfxQueueSlot[1]),
        __builtin_offsetof(soundData_t, sfxQueueSlot[2]),
        __builtin_offsetof(soundData_t, sfxStreamData[0]),
        __builtin_offsetof(soundData_t, sfxStreamData[1]),
        __builtin_offsetof(soundData_t, sfxStreamData[2]),
        __builtin_offsetof(soundData_t, unused[0]),
        __builtin_offsetof(soundData_t, unused[1]),
        __builtin_offsetof(soundData_t, unused[2]),
        __builtin_offsetof(soundData_t, soundData),
        __builtin_offsetof(soundData_t, soundQueueSlot),
    },
};
