#ifndef ROOD_GAME_SAVE_IO_H
#define ROOD_GAME_SAVE_IO_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pc_game_save pc_game_save;
typedef struct pc_store pc_store;
enum { PC_GAME_SAVE_VERSION = 3, PC_GAME_SAVE_LIMIT = 4 * 1024 * 1024, PC_GAME_CARD_BYTES = 0x6000 };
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

/* GAME-facing operations for a native folder. File numbers are 1..99 for the player's saves and, in slot one's folder,
 * 101..120 for the autosaves (BASLUS-01040AUTO1..20), slot indices are 0..1 (the folders; the game's screens list both together).
 * Success is zero. */
enum { PC_NATIVE_SAVE_OK = 0, PC_NATIVE_SAVE_INVALID = -1, PC_NATIVE_SAVE_ABSENT = 1, PC_NATIVE_SAVE_FILES = 99,
    PC_NATIVE_SAVE_AUTO_BASE = 100, PC_NATIVE_SAVE_AUTO_FILES = 20 };
static inline int pc_native_save_is_auto(int file) { return file > PC_NATIVE_SAVE_AUTO_BASE && file <= PC_NATIVE_SAVE_AUTO_BASE + PC_NATIVE_SAVE_AUTO_FILES; }
int pc_native_save_read(int slot, int file, pc_game_save* save);
int pc_native_save_read_storage(int slot, int file, pc_game_save* save, pc_store* storage);
int pc_native_save_write(int slot, int file, const pc_game_save* save, const pc_store* storage);
int pc_native_save_can_write(int slot);
/* The files that exist, both folders, slot one's first, its autosaves last: parallel slot and file arrays; the count. */
int pc_native_save_list(unsigned char* slots, unsigned char* files, int max);
/* The lowest file number not taken in the folder by the player's saves; 0 when it is full. */
int pc_native_save_next_file(int slot);
/* A save's picture file (PNG): read (malloc'd), replace, or with no bytes remove. */
int pc_native_save_picture_read(int slot, int file, unsigned char** bytes, size_t* size);
int pc_native_save_picture_write(int slot, int file, const void* bytes, size_t size);
/* The room's newest picture, whichever save it was taken for: what its autosaves show (slot one's folder, rooms/). */
int pc_native_save_room_picture_write(int zone, int room, const void* bytes, size_t size);

/* The save's own part of an autosave (game_save_card.c): what memory_card.c, which knows no game type, asks of it. */
pc_game_save* pc_game_save_copy(const pc_game_save* from); /* NULL: an empty one; the caller frees it */
unsigned pc_game_save_generation(const pc_game_save* save);
int pc_game_save_goes_on_from(const pc_game_save* save, const pc_game_save* other); /* the game was loaded from `other` and not saved since */
void pc_game_save_journey(const pc_game_save* save, unsigned* id, unsigned* clears); /* the journey it goes on with, and the clears before it */
void pc_game_save_room(const pc_game_save* save, int* zone, int* room);
void pc_game_save_as_auto(pc_game_save* save, unsigned generation, const unsigned char* png, size_t size); /* the picture beside it, or none */
/* Without what differs between two saves of one moment: the time played, the file's identity and counters, the picture, and
 * where the room cache keeps a room (one it knows no enemy of is left out). */
void pc_game_save_forget_moment(pc_game_save* save);

/* An autosave (autosave_writer.c, off the game's thread): `save`, as the newest save of the folder `dir`, over the oldest of its journey's
 * `files` newest autosaves; while it has fewer, into the first number missing; with none missing (PC_NATIVE_SAVE_AUTO_FILES of all journeys),
 * over the oldest autosave of the journey not played for longest. The autosave the game goes on from is never replaced. Nothing when it is as its journey's newest (pc_game_save_forget_moment). A failure leaves every file as it was. *file: the number written. */
enum { PC_AUTOSAVE_FAILED = -1, PC_AUTOSAVE_WRITTEN = 0, PC_AUTOSAVE_UNCHANGED = 1 };
int pc_native_save_auto_write(const char* dir, int files, pc_game_save* save, const pc_store* storage, int* file);
/* Slot one's folder, when it can be written now. */
int pc_native_save_auto_dir(char* dir, size_t size);

#ifdef __cplusplus
}
#endif

#endif
