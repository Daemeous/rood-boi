/* The native save store (pc/docs/plans/2026-12-04-t22-native-saves.md): one file per save, "<name>.rsav", in a
 * folder. A file is a small header (version, when it was saved, the play time, location and counts the load screens
 * show, a digest of the data) and then the game's save bytes unchanged (what the game wrote through its card calls:
 * whole 8 KiB blocks, enciphered, its own checksums), so the game's own load code reads exactly what it always read.
 * Pure C with no global state: memory_card.c serves the game's card calls from it, the unit test
 * (pc/tests/save_store_test.c) holds it to its format.
 *
 * Little endian, written field by field:
 *    0  "RSAV"
 *    4  u32 version (SS_VERSION)
 *    8  u32 header size (SS_HEADER; a later version may grow it: the data starts there)
 *   12  u32 data size
 *   16  u64 FNV-1a 64 of the data
 *   24  i64 saved at (unix seconds: when this data was first written; an import takes the card file's time)
 *   32  char name[24] (the game's file name, "BASLUS-01040VAG1")
 *   56  u32 flags (bit 0: the summary below was read from the game's save and is valid)
 *   60  u8 play time f, s, m, h
 *   64  u16 saves made in all, u16 saves of this journey, u16 HP, u16 HP max, u16 MP, u16 MP max
 *   76  u8 save location, u8 clear count, u8 map completion, u8 0
 *   80  u32 generation
 *   84  zeros up to the header's size */
#ifndef ROOD_SAVE_STORE_H
#define ROOD_SAVE_STORE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { SS_HEADER = 128, SS_VERSION = 1, SS_NAME = 24, SS_FLAG_SUMMARY = 1 };

typedef struct {
    char name[SS_NAME];
    long long saved_at;
    unsigned size;
    unsigned long long digest;
    unsigned flags;
    unsigned char play[4]; /* f, s, m, h */
    unsigned saves_total, saves_journey, hp, hp_max, mp, mp_max;
    unsigned location, clear_count, map_completion, generation;
} ss_info;

unsigned long long ss_digest(const void* data, size_t size);
/* A file name the store keeps: 1..23 of [A-Za-z0-9_-]. */
int ss_name_ok(const char* name);
/* Fills the summary (play time, location, counts) from the save's own header: the game keeps it at 0x180, enciphered with
 * the key in front of it. Left empty (flags 0) when the data is not a game save of this format. */
void ss_summarize(ss_info* info, const void* data, unsigned size);

/* The file's bytes for `info` (name, saved_at) and `data`; the digest, size and summary are filled in. Returns the
 * file's size, or 0 when `cap` is too small (nothing written). */
size_t ss_encode(ss_info* info, const void* data, unsigned size, unsigned char* out, size_t cap);
/* 0 and *data pointing into `in`; -1 not a save file or truncated, -2 a version this build does not read, -3 the digest
 * does not match (damaged). */
int ss_decode(const unsigned char* in, size_t len, ss_info* info, const unsigned char** data);

/* Files in folder `dir` (a missing folder is empty). */
int ss_path(const char* dir, const char* name, char* out, size_t size);
int ss_exists(const char* dir, const char* name);
/* Writes the save (creating the folders; a temp file renamed into place, so a failure leaves the old file). 0, or -1. */
int ss_write(const char* dir, ss_info* info, const void* data, unsigned size);
/* Reads it: 0 with *data (malloc'd; free it), -4 missing or unreadable, else ss_decode's. */
int ss_read(const char* dir, const char* name, ss_info* info, unsigned char** data);
int ss_remove(const char* dir, const char* name);
/* The names of the saves in `dir`, sorted, up to `max`; returns how many (all of them are counted past max). */
int ss_list(const char* dir, char names[][SS_NAME], int max);
/* Makes `path` and every folder above it. 0 or -1. */
int ss_mkdirs(const char* path);

#ifdef __cplusplus
}
#endif
#endif
