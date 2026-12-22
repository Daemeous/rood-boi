#ifndef ROOD_IMAGE_TABLE_H
#define ROOD_IMAGE_TABLE_H

#include <stddef.h>

#include "upload_mode.h"

/* The image table (T5 slice 2, pc/docs/plans/2026-12-22-t5-texture-space.md): every rectangle of the texture space that a write filled has an
 * owner, named where the game made the write. The game's upload calls (boot_sdk.c pc_texture_upload, pc_palette_upload, pc_surface_upload) name a
 * write before it goes anywhere; the write itself, when it reaches the stream (boot_runtime.c: at once, or later when the classic layer held it
 * back or a script replays it), takes the name whose rectangle and content id it has. RPC `images {table: true}` lists the owners and counts the writes
 * that had no name. Host state: what the renderer and the game keep is unchanged by it. */

/* The content id of a write's payload: FNV-1a over its bytes (the id the `images` RPC gives an upload). */
unsigned long long pc_image_content_id(const void* payload, size_t bytes);

/* `name` (a string that lives as long as the program) owns the next write of exactly this rectangle with these words. */
void pc_image_name(int x, int y, int w, int h, const void* words, pc_image_kind kind, const char* name);

/* A write the host makes while the game is held (the studio's model: rood_studio.c), named `name`: into the image table, the stream and its log,
 * and the renderer's texture memory, but not the game's own record of the space (boot_runtime.c). */
void pc_vram_upload_held(int x, int y, int w, int h, const void* pixels, pc_image_kind kind, const char* name);

/* The stream's writes (boot_runtime.c stream_event): an upload of w x h words, a fill, a copy from (sx, sy). `frame`: the stream's frame. */
void pc_image_table_write(int x, int y, int w, int h, const void* words, unsigned frame);
void pc_image_table_fill(int x, int y, int w, int h);
void pc_image_table_copy(int sx, int sy, int x, int y, int w, int h);

/* The owner of texel (x, y) of the space (the latest write that covers it), or NULL. */
const char* pc_image_owner_at(int x, int y, pc_image_kind* kind);

/* Counters, for the RPC and the tests. */
typedef struct {
    unsigned images, writes, named, unnamed, dropped, fills, copies, unowned_copies;
} pc_image_table_stats;
void pc_image_table_stats_get(pc_image_table_stats* out);

/* RPC images {table: true, reset}: the counters, the images (name, kind, rectangle, content id, writes, copies into it, partial overwrites, last frame,
 * `fresh`: written since the counters last started) and the last unnamed writes. `reset` (after the reply) starts the counters again; the images
 * stay. pc_image_table_reset forgets everything. */
int pc_image_table_json(char* out, int size, int reset);
void pc_image_table_reset(void);
/* Whether p is inside the table (engine_host.c's reload scan: it holds no pointers). */
int pc_image_table_holds(const void* p);

#endif
