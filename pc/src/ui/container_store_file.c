/* A save's container: the sidecar file next to a card save and the card section (container_store.h). Host side:
 * the game's libc is the PS1's, so files are read and written here. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "container_store.h"
#include "../platform.h"

static unsigned char* read_file(const char* path, size_t* len)
{
    FILE* f = path ? fopen(path, "rb") : NULL;
    unsigned char* buf = NULL;
    long n;

    if (!f)
        return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) >= 0 && n < (1 << 24) && fseek(f, 0, SEEK_SET) == 0
        && (buf = malloc((size_t)n + 1)) != NULL) {
        if (fread(buf, 1, (size_t)n, f) == (size_t)n)
            *len = (size_t)n;
        else {
            free(buf);
            buf = NULL;
        }
    }
    fclose(f);
    return buf;
}

int pc_store_load_for_card(pc_store* s, const void* card, const char* sidecar_path)
{
    size_t len = 0;
    unsigned char* buf = read_file(sidecar_path, &len);
    unsigned long long digest = 0;
    int used = 0;

    if (buf) {
        used = pc_store_deserialize(s, buf, len, &digest) == 0 && digest == pc_store_digest(card);
        free(buf);
    }
    if (!used)
        pc_store_from_card(s, card);
    return used;
}

int pc_store_write_sidecar(const pc_store* s, unsigned long long digest, const char* sidecar_path)
{
    char tmp[1024];
    size_t need = pc_store_serialize(s, 0, NULL, 0);
    unsigned char* buf = malloc(need);
    FILE* f;
    int ok = 0;

    if (!buf)
        return 0;
    pc_store_serialize(s, digest, buf, need);
    snprintf(tmp, sizeof tmp, "%s.tmp", sidecar_path);
    f = fopen(tmp, "wb");
    if (f) {
        ok = fwrite(buf, 1, need, f) == need;
        ok = fclose(f) == 0 && ok;
        if (ok)
            ok = pc_replace_file(tmp, sidecar_path) == 0; /* rename() cannot replace a file on Windows */
        else
            remove(tmp);
    }
    free(buf);
    return ok;
}
