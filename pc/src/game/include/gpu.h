#pragma once
#include <sys/types.h>
#include <libgte.h>
#include <libgpu.h>
#ifdef ROOD_PC
#include "pc/src/upload_mode.h"
#include "pc/src/frames.h" /* frames by id: what the game draws into and samples */
#endif

/* Upload packed texture or palette words, or clear a rectangular drawing surface. `name` says what the upload is (the image table, T5:
 * "subsystem.what", a string literal). */
extern void pc_texture_upload(const RECT* rect, const void* pixels, const char* name);
extern void pc_palette_upload(const RECT* rect, const void* colours, const char* name);
extern void pc_picture_upload(const RECT* rect, const void* pixels, const char* name); /* into a frame buffer */
#ifdef ROOD_PC
extern void pc_surface_upload(const RECT* rect, const void* pixels, pc_upload_role role, pc_image_kind kind, const char* name);
#endif
extern void pc_surface_clear(const RECT* rect, unsigned char red, unsigned char green, unsigned char blue);
/* Read packed texture words (a frame's pixels: pc_frames_capture, frames.h). */
extern int pc_vram_read(RECT* rect, u_long* p);

enum vs_texMode { clut4Bit = 0, clut8Bit = 1, direct16Bit = 2 };

enum vs_semiTransparencyRate {
    semiTransparencyHalf = 0,
    semiTransparencyFull = 1,
    semiTransparencySubtract = 2,
    semiTransparencyQuarterFront = 3
};

enum vs_dithering { ditheringOff = 0, ditheringOn = 1 };

enum vs_primType {
    primShadeTex = 1,
    primSemiTrans = 2,
    primPolyFT3 = 0x24,
    primPolyFT4 = 0x2C,
    primPolyFT4ShadeTex = primPolyFT4 | primShadeTex,
    primPolyG4 = 0x38,
    primPolyG4SemiTrans = primPolyG4 | primSemiTrans,
    primPolyGT4 = 0x3C,
    primPolyGT4SemiTrans = primPolyGT4 | primSemiTrans,
    primLineF2 = 0x40,
    primLineF2SemiTrans = primLineF2 | primSemiTrans,
    primLineG2 = 0x50,
    primLineG2SemiTrans = primLineG2 | primSemiTrans,
    primTile = 0x60,
    primTileSemiTrans = primTile | primSemiTrans,
    primSprt = 0x64,
    primSprtSemtTrans = primSprt | primSemiTrans
};

typedef struct {
    u_long tpage;
    u_long r0g0b0code;
    u_long x0y0;
    u_long wh;
} VS_TILE_TPAGE;

typedef struct {
    u_long r0g0b0code;
    u_long x0y0;
    u_long wh;
} VS_TILE;

typedef struct {
    u_long tpage;
    u_long r0g0b0code;
    u_long x0y0;
    u_long u0v0clut;
    u_long wh;
} VS_SPRT;

typedef struct {
    u_long tpage;
    u_long r0g0b0code;
    u_long x0y0;
    u_long r1g1b1;
    u_long x1y1;
    u_long r2g2b2;
    u_long x2y2;
    u_long r3g3b3;
    u_long x3y3;
} VS_POLY_G4_TPAGE;

typedef struct {
    u_long r0g0b0code;
    u_long x0y0;
    u_long r1g1b1;
    u_long x1y1;
    u_long r2g2b2;
    u_long x2y2;
    u_long r3g3b3;
    u_long x3y3;
} VS_POLY_G4;

#define vs_getXY(x, y) (((y) << 16) | ((x) & 0xFFFF))
#define vs_getXY_2(x, y) (((x) & 0xFFFF) | ((y) << 16))
#define vs_getWH(w, h) vs_getXY((w), (h))
/* The draw mode word (GP0 E1) the item makers take for a texture page. */
#define VS_MODE_E1 ((unsigned)0xE1 << 24)
/* Texture and palette keys for the packed fields in draw items. */
static inline unsigned short vs_texturePageKey(unsigned depth, unsigned blend, unsigned x, unsigned y)
{
    return ((depth & 3) << 7) | ((blend & 3) << 5) | ((y & 0x100) >> 4)
        | ((x & 0x3ff) >> 6) | ((y & 0x200) << 2);
}
static inline unsigned short vs_texturePaletteKey(unsigned x, unsigned y)
{
    return (y << 6) | ((x >> 4) & 0x3f);
}

#define vs_getTpage(x, y, tp, abr, dtd) (VS_MODE_E1 | (((dtd) & 1) << 9) | getTPage((tp), (abr), (x), (y)))
#define vs_getTpageRaw(tpageVal) (VS_MODE_E1 | ((tpageVal) & 0xFFFF))
#define vs_getRGB(r, g, b) vs_getRGB0(0, (r), (g), (b))
#define vs_getRGB0(code, r, g, b)                                                        \
    (((code) << 24) | (((b) & 0xFF) << 16) | (((g) & 0xFF) << 8) | ((r) & 0xFF))
#define vs_getRGB0Raw(code, rgb0) (((code) << 24) | (rgb0))
#define vs_getRGB5551(r, g, b, a)                                                        \
    (((r) & 0x1F) | (((g) & 0x1F) << 5) | (((b) & 0x1F) << 10) | (((a) & 0x1) << 15))
#define vs_getRGB888(r, g, b) (((r) & 0xFF) | (((g) & 0xFF) << 8) | (((b) & 0xFF) << 16))
#define vs_getUV0Clut(u, v, x, y) (((u) | ((v) << 8)) | (getClut((x), (y)) << 16))
#define vs_getUV1Tpage(u, v, x, y, tp, abr)                                              \
    (((u) | ((v) << 8)) | (getTPage((tp), (abr), (x), (y)) << 16))
#define vs_getUV(u, v) ((u) | ((v) << 8))