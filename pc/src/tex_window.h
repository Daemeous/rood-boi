#ifndef ROOD_TEX_WINDOW_H
#define ROOD_TEX_WINDOW_H
/* The texture window as the host keeps it: a box in the page, its origin and a power-of-two size, the texels wrapping inside it
 * (u' = origin + (u & (size - 1))). The PS1's GP0 E2 word (masks and offsets in 8-texel units) is made from it only where an E2 is
 * emitted (draw_items.c) and read back only where one arrives (boot_runtime.c's GP0 commands); everything else, and the shaders
 * (tex_pages.glsl window_wrap), reads the box.
 *
 * The box word (16 bits; the draws' window words keep their flags above bit 20):
 *   bits 0-4    origin u / 8          bits 5-9    origin v / 8
 *   bits 10-12  log2(256 / width)     bits 13-15  log2(256 / height)
 * 0 is the whole page: no window. */
#include <stdio.h>
#include <stdlib.h>

#define PC_TEX_WINDOW_BITS 0xffffu
/* The box as a type of its own at every boundary (the game's and the HUD's draw items, the GP0 parser, the command queue, the renderer's
 * entry points, the texture provider): an integer (a raw E2 word, a mask) does not convert to it, so it cannot be passed by mistake.
 * Inside the renderer the box rides in the vertices' window words, below their flags (pc_tex_window_word). */
typedef struct pc_tex_window {
    unsigned box;
} pc_tex_window;
static inline pc_tex_window pc_tex_window_none(void)
{
    pc_tex_window w = { 0u };
    return w;
}
static inline int pc_tex_window_on(pc_tex_window w) { return (w.box & PC_TEX_WINDOW_BITS) != 0u; }
#define PC_TEX_WINDOW_WORD_ON(word) (((word) & PC_TEX_WINDOW_BITS) != 0u) /* (a vertex's window word) */
static inline int pc_tex_window_same(pc_tex_window a, pc_tex_window b) { return a.box == b.box; }
/* The box's bits in a vertex's window word (gpu_hw.c: its flags above bit 20), and back. */
static inline unsigned pc_tex_window_word(pc_tex_window w) { return w.box & PC_TEX_WINDOW_BITS; }
static inline pc_tex_window pc_tex_window_of_word(unsigned word)
{
    pc_tex_window w = { word & PC_TEX_WINDOW_BITS };
    return w;
}

/* Windows that were not a box (pc_tex_window_alarm): never expected (the game makes every window from a power-of-two RECT); a gate
 * passes with one (fatal under ROOD_TEST=1). */
extern unsigned long long pc_tex_window_not_box;
void pc_tex_window_alarm(const char* what, unsigned value);

static inline int pc_tex_window_shift(int size)
{
    for (int s = 0; s <= 5; s++)
        if (size == 256 >> s)
            return s;
    return -1;
}
/* The box of the window (x, y, w, h) in texels: w and h powers of two from 8 to 256, x and y multiples of them (inside the page). */
static inline pc_tex_window pc_tex_window_box(int x, int y, int w, int h)
{
    const int sx = pc_tex_window_shift(w), sy = pc_tex_window_shift(h);
    if (sx < 0 || sy < 0 || x < 0 || y < 0 || x + w > 256 || y + h > 256 || x % w || y % h) {
        pc_tex_window_alarm("rectangle", (unsigned)((x & 255) | (y & 255) << 8 | (w & 511) << 16 | (h & 127) << 25));
        return pc_tex_window_none();
    }
    pc_tex_window box = { (unsigned)(x / 8) | (unsigned)(y / 8) << 5 | (unsigned)sx << 10 | (unsigned)sy << 13 };
    return box;
}
/* The GP0 E2 word's 20 bits for a box (mask: the bits the box replaces; offset: the origin there). */
static inline unsigned pc_tex_window_e2(pc_tex_window window)
{
    const unsigned box = window.box, sx = box >> 10 & 7u, sy = box >> 13 & 7u;
    const unsigned mx = (31u << (5 - sx)) & 31u, my = (31u << (5 - sy)) & 31u;
    return mx | my << 5 | (box & 31u) << 10 | (box >> 5 & 31u) << 15;
}
/* The box of a GP0 E2 word's 20 bits. A mask that is a run of the high bits (what libgpu's _get_tw makes from a power-of-two RECT)
 * is a box exactly; any other is counted and logged (pc_tex_window_alarm) and drawn through the largest box inside it: the box of
 * the mask's top run of bits. That is NOT exact (the PS1 would keep the texel bits below a gap in the mask); it is only there so a
 * player's game draws on. */
static inline pc_tex_window pc_tex_window_from_e2(unsigned word)
{
    unsigned m[2] = { word & 31u, word >> 5 & 31u };
    pc_tex_window box = { 0u };
    for (int k = 0; k < 2; k++) {
        unsigned run = 0;
        while (run < 5 && (m[k] >> (4 - run) & 1u))
            ++run; /* the top run's length */
        if (m[k] != ((31u << (5 - run)) & 31u))
            pc_tex_window_alarm("GP0 E2", word & 0xfffffu);
        const unsigned origin = (word >> (10 + 5 * k) & 31u) & ((31u << (5 - run)) & 31u);
        box.box |= origin << (5 * k) | run << (10 + 3 * k);
    }
    return box;
}
#endif
