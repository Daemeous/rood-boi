#pragma once

enum pc_sound_bank_kind {
    PC_SOUND_BANK_DECLARED,
    PC_SOUND_BANK_MUSIC,
    PC_SOUND_BANK_EFFECT
};

/* The legacy game entry points receive only a pointer. New callers provide
 * the available bytes, including the header and instrument records. */
#define PC_SOUND_BANK_SIZE_UNKNOWN ((unsigned)-1)
int pc_sound_bank_load(enum pc_sound_bank_kind kind, const void* bytes, unsigned size, int slot);
int pc_sound_bank_upload(const void* bytes, int first, int addr);
int pc_sound_bank_choose_music(const void* bytes, int* first, int* addr);
int pc_sound_bank_begin_stream(void);
int pc_sound_bank_upload_chunk(const void* bytes, unsigned size, int slot);
int pc_sound_bank_result(void);
void pc_sound_bank_reset(void);
void pc_sound_bank_clear_music(void);
void pc_sound_bank_forget_uploads(void);
void pc_sound_bank_restore_uploads(void);
void pc_sound_bank_overwrite(unsigned address, unsigned size);
int pc_sound_bank_dump_sample(int bank_id, unsigned instrument, const char* path);

/* A point-in-time host view. All address ranges are half-open and in bytes. */
enum { PC_SOUND_BANK_CAPACITY = 256, PC_SOUND_BANK_RESERVED_CAPACITY = 3 };
struct pc_sound_bank_entry {
    const char* kind;
    const char* asset;
    int slot, akao_id, asset_id;
    unsigned first_instrument, instrument_count, address, size;
    unsigned declared_first;
    unsigned char override_bits[PC_SOUND_BANK_CAPACITY / 8];
};
struct pc_sound_ram_range {
    unsigned address, end;
};
struct pc_sound_bank_view {
    unsigned bank_count, reserved_count, free_count;
    struct pc_sound_bank_entry banks[PC_SOUND_BANK_CAPACITY];
    struct pc_sound_ram_range reserved[PC_SOUND_BANK_RESERVED_CAPACITY];
    struct pc_sound_ram_range free_ranges[PC_SOUND_BANK_CAPACITY + PC_SOUND_BANK_RESERVED_CAPACITY + 1];
};
void pc_sound_bank_get_view(struct pc_sound_bank_view* view);
int pc_sound_bank_status_json(char* out, int size);

/* The two music-bank ids live in the driver's saved statics. */
struct pc_sound_music_bank_ids {
    int primary, alternate, reserved[2];
};
extern struct pc_sound_music_bank_ids vs_audio_musicBankIds;
