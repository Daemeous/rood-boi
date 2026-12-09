#ifndef ROOD_SAVE_STORE_H
#define ROOD_SAVE_STORE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Creates the parent directories and verifies the result is a folder. */
int ss_mkdirs(const char* path);

/* Opaque document I/O. The caller owns path selection and payload validation.
 * Reads allocate size + 1 bytes and append a convenience NUL. An oversized
 * document fails before allocation. Writes replace the destination atomically
 * and clean up their temporary file on error. Both return 0 or -1. */
int ss_payload_read(const char* path, size_t limit, unsigned char** data, size_t* size);
int ss_payload_write(const char* path, const void* data, size_t size);
/* As above, but only publishes when the destination is absent. */
int ss_payload_create(const char* path, const void* data, size_t size);

#ifdef __cplusplus
}
#endif
#endif
