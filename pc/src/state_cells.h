/* Cell-sparse images for save states and rewind marks (snapshot.c, state_rewind.c).
 *
 * The 1024 x 512 texture memory (16-bit texels) and the renderer's target picture (SC_PICTURE_BPP) are each held as 64 x 16 cells, the
 * cell grid the texture provider versions: a blob is a header (bytes per pixel, the number of cells present, a 512-bit map
 * of which cells are present, cell index = band * 16 + column) followed by the present cells, each its 16 rows in order. A cell
 * that is all zero is absent, so an unloaded area costs nothing; unpacking zeroes the image first. */
#ifndef STATE_CELLS_H
#define STATE_CELLS_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum { SC_COLS = 16, SC_BANDS = 32, SC_CELLS = SC_COLS * SC_BANDS, SC_MAP_AT = 8, SC_HEAD = SC_MAP_AT + SC_CELLS / 8 };
/* The renderer's target picture: RGBA, a 16-bit float a channel (the target's own precision: a replay from it draws over exactly what
 * was there; a target of 8 bits a channel holds its values exactly in it too). */
enum { SC_PICTURE_BPP = 8 };

/* The most a blob of this pixel size can take: every cell present. */
static inline size_t state_cells_worst(int bpp) { return SC_HEAD + (size_t)1024 * 512 * (size_t)bpp; }

static inline int state_cells_zero(const uint8_t* p, size_t n)
{
    for (size_t i = 0; i < n; i += 8) {
        uint64_t w;
        memcpy(&w, p + i, 8);
        if (w)
            return 0;
    }
    return 1;
}

/* Pack `image` (1024 x 512, `bpp` bytes a pixel) into `out`, which holds state_cells_worst(bpp). Returns the blob's size. */
static inline size_t state_cells_pack(const void* image, int bpp, uint8_t* out)
{
    const uint8_t* img = image;
    size_t row_bytes = (size_t)1024 * (size_t)bpp, cell_row = (size_t)64 * (size_t)bpp;
    uint8_t* map = out + SC_MAP_AT;
    uint8_t* p = out + SC_HEAD;
    uint32_t count = 0;
    memset(out, 0, SC_HEAD);
    out[0] = (uint8_t)bpp;
    for (int b = 0; b < SC_BANDS; b++)
        for (int c = 0; c < SC_COLS; c++) {
            const uint8_t* cell = img + (size_t)b * 16 * row_bytes + (size_t)c * cell_row;
            int present = 0;
            for (int row = 0; row < 16 && !present; row++)
                present = !state_cells_zero(cell + (size_t)row * row_bytes, cell_row);
            if (!present)
                continue;
            int index = b * SC_COLS + c;
            map[index >> 3] |= (uint8_t)(1u << (index & 7));
            for (int row = 0; row < 16; row++, p += cell_row)
                memcpy(p, cell + (size_t)row * row_bytes, cell_row);
            count++;
        }
    memcpy(out + 4, &count, 4);
    return (size_t)(p - out);
}

/* Whether a blob describes an image of this pixel size (header, map and length agree). */
static inline int state_cells_check(const uint8_t* blob, size_t size, int bpp)
{
    size_t cell_row = (size_t)64 * (size_t)bpp;
    uint32_t count;
    if (size < SC_HEAD || blob[0] != bpp)
        return 0;
    memcpy(&count, blob + 4, 4);
    uint32_t mapped = 0;
    for (int i = 0; i < SC_CELLS; i++)
        mapped += blob[SC_MAP_AT + (i >> 3)] >> (i & 7) & 1;
    return mapped == count && size == SC_HEAD + (size_t)count * 16 * cell_row;
}

/* Unpack a blob into `image`; 0 when state_cells_check fails (the image is untouched then). */
static inline int state_cells_unpack(const uint8_t* blob, size_t size, int bpp, void* image)
{
    size_t row_bytes = (size_t)1024 * (size_t)bpp, cell_row = (size_t)64 * (size_t)bpp;
    if (!state_cells_check(blob, size, bpp))
        return 0;
    uint8_t* img = image;
    const uint8_t* p = blob + SC_HEAD;
    memset(img, 0, (size_t)512 * row_bytes);
    for (int i = 0; i < SC_CELLS; i++) {
        if (!(blob[SC_MAP_AT + (i >> 3)] >> (i & 7) & 1))
            continue;
        uint8_t* cell = img + (size_t)(i / SC_COLS) * 16 * row_bytes + (size_t)(i % SC_COLS) * cell_row;
        for (int row = 0; row < 16; row++, p += cell_row)
            memcpy(cell + (size_t)row * row_bytes, p, cell_row);
    }
    return 1;
}
#endif
