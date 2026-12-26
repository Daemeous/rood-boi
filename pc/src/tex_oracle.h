#ifndef ROOD_TEX_ORACLE_H
#define ROOD_TEX_ORACLE_H
/* ROOD_TEX_CHECK's oracle (gpu_hw.c tex_note): a page's texels and a palette's colours decoded here, on their own, from the texture memory's
 * packed halfwords (pc_tex_read), not from tex_provider's decoded page and CLUT the resources are filled from, so a wrong decode there shows as
 * texels that differ. It is the one place outside the provider that knows the PS1's layout of a page word and a palette word (4-bit texels:
 * the nibbles of a halfword from the low one up; 8-bit: its bytes; 15-bit: the halfwords; a palette: 16 or 256 halfwords of a row). It is a
 * check, not a draw path: nothing draws from it (ps1_address_lint.py leaves this file out of texture_space_words for that reason). */
#include <stdint.h>
#include "tex_provider.h"
#include "vram_texels.h"

/* The texel (u, v) of the page `page_word` names, for every u, v: a palette index (4 and 8 bits) or the colour (15 bits). */
static inline void pc_tex_oracle_page(pc_tex_view view, unsigned page_word, uint16_t out[256 * 256])
{
    static uint16_t words[256 * 256];
    const int depth = pc_tex_depth(page_word) < 2 ? pc_tex_depth(page_word) : 2, per_word = depth == 0 ? 4 : depth == 1 ? 2 : 1, wide = 256 / per_word;
    pc_tex_read(view, pc_tex_page_x(page_word), pc_tex_page_y(page_word), wide, 256, words);
    for (int v = 0; v < 256; v++)
        for (int u = 0; u < 256; u++) {
            const unsigned word = words[v * wide + u / per_word];
            out[v * 256 + u] = (uint16_t)(depth == 0 ? word >> (u & 3) * 4 & 15u : depth == 1 ? word >> (u & 1) * 8 & 255u : word);
        }
}
/* The colours of the palette `palette_word` names: 256 entries when `wide` (an 8-bit page's), else 16. */
static inline void pc_tex_oracle_palette(pc_tex_view view, unsigned palette_word, int wide, uint16_t* out)
{
    pc_tex_read(view, (int)(palette_word & 63) * 16, (int)(palette_word >> 6 & 511), wide ? 256 : 16, 1, out);
}
#endif
