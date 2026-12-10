#ifndef ROOD_GAME_SAVE_IO_H
#define ROOD_GAME_SAVE_IO_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pc_game_save pc_game_save;
typedef struct pc_store pc_store;
enum { PC_GAME_SAVE_VERSION = 1, PC_GAME_SAVE_LIMIT = 4 * 1024 * 1024, PC_GAME_CARD_BYTES = 0x6000 };
enum pc_game_save_result { PC_GAME_SAVE_OK, PC_GAME_SAVE_INVALID, PC_GAME_SAVE_VERSION_UNSUPPORTED };

/* A failed read leaves the supplied state unchanged. Either output may be
 * omitted. The caller frees successful encode output. */
enum pc_game_save_result pc_game_save_decode_storage(const void* json, size_t size, pc_game_save* save, pc_store* storage);
int pc_game_save_encode_storage(const pc_game_save* save, const pc_store* storage, unsigned char** json, size_t* size);
int pc_game_save_import_payload(const void* card, size_t size, const void* sidecar, size_t sidecar_size,
    unsigned char** json, size_t* length);
/* T22 v1 RSAV framing and its checksum. The result points into the input. */
int pc_game_save_rsav_payload(const void* bytes, size_t size, const char* name,
    const unsigned char** payload, unsigned* length);
int pc_game_save_export_payload(const void* json, size_t length, void* card);

/* GAME-facing operations for a native folder. File numbers are 1..99,
 * slot indices are 0..1 (the folders; the game's screens list both together).
 * Success is zero. */
enum { PC_NATIVE_SAVE_OK = 0, PC_NATIVE_SAVE_INVALID = -1, PC_NATIVE_SAVE_ABSENT = 1, PC_NATIVE_SAVE_FILES = 99 };
int pc_native_save_read(int slot, int file, pc_game_save* save);
int pc_native_save_read_storage(int slot, int file, pc_game_save* save, pc_store* storage);
int pc_native_save_write(int slot, int file, const pc_game_save* save, const pc_store* storage);
int pc_native_save_can_write(int slot);
/* The files that exist, both folders, slot one's first: parallel slot and file arrays; the count. */
int pc_native_save_list(unsigned char* slots, unsigned char* files, int max);
/* The lowest file number not taken in the folder; 0 when it is full. */
int pc_native_save_next_file(int slot);
/* A save's picture file (PNG): read (malloc'd), replace, or with no bytes remove. */
int pc_native_save_picture_read(int slot, int file, unsigned char** bytes, size_t* size);
int pc_native_save_picture_write(int slot, int file, const void* bytes, size_t size);

#ifdef __cplusplus
}
#endif

#endif
