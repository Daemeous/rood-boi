#ifndef ROOD_TEXT_DIST_GLSL
#define ROOD_TEXT_DIST_GLSL
// Distance texels (pc/src/ui_text.h): text and icons drawn from fonts, as a
// signed distance to their edges (PS1 pixels) and how to colour them, drawn
// anti-aliased at whatever resolution they land on (gpu_hw.c's packets into
// the scaled target, the text overlay at the window's resolution). Decoded
// as pc_ui_dist_colour does. Needs rgb() and, for the CLUT, tex_pages.glsl.

// A texel's distance (PS1 pixels; far outside for any other texel).
float text_dist_at(usampler2D atlas, ivec2 q) {
    uint u = texelFetch(atlas, q, 0).r;
    return (u & 0x80000000u) != 0u ? float(int(u << 18u) >> 18) / 256.0 : -32.0;
}

// The distance at point p of a region whose texels are [lo, hi] (inclusive), all in the region's own texels (the magnified page's), the
// region placed at atlas texel o: bilinear between the four nearest. The point stays in the region's coordinates until the fetch, so the
// weights are the same wherever the atlas put the region (an atlas position of thousands of texels would round them).
float text_distance(usampler2D atlas, vec2 p, ivec2 lo, ivec2 hi, ivec2 o) {
    p -= 0.5;
    ivec2 b = ivec2(floor(p));
    vec2 f = p - vec2(b);
    float d00 = text_dist_at(atlas, clamp(b, lo, hi) + o), d10 = text_dist_at(atlas, clamp(b + ivec2(1, 0), lo, hi) + o);
    float d01 = text_dist_at(atlas, clamp(b + ivec2(0, 1), lo, hi) + o);
    float d11 = text_dist_at(atlas, clamp(b + ivec2(1, 1), lo, hi) + o);
    return mix(mix(d00, d10, f.x), mix(d01, d11, f.x), f.y);
}

// A direct texel's colour (icons, the end screen's pictures: pc_ui_dist_direct) at point p, bilinear between the four nearest direct
// texels as text_distance weighs them: an edge between two colours inside a picture (its fill into its outline) drawn smooth, not in
// the atlas's texels. `own`: the nearest texel's (kept where no neighbour is direct).
vec3 text_direct_rgb(usampler2D atlas, vec2 p, ivec2 lo, ivec2 hi, ivec2 o, vec3 own) {
    p -= 0.5;
    ivec2 b = ivec2(floor(p));
    vec2 f = p - vec2(b);
    vec3 sum = vec3(0.0);
    float weight = 0.0;
    for (int k = 0; k < 4; k++) {
        ivec2 d = ivec2(k & 1, k >> 1);
        uint u = texelFetch(atlas, clamp(b + d, lo, hi) + o, 0).r;
        float w = (d.x != 0 ? f.x : 1.0 - f.x) * (d.y != 0 ? f.y : 1.0 - f.y);
        if ((u & 0xc0000000u) == 0xc0000000u) { sum += rgb((u >> 14) & 0x7fffu) * w; weight += w; }
    }
    return weight > 0.0 ? sum / weight : own;
}

// Stem darkening (ui_text_stem_darkening; pc_ui_text_darken_shift is the CPU twin): the distance (PS1 pixels) added to text texel t drawn with edges w PS1
// pixels wide, so its strokes grow by `p.x` output pixels (half on each side) at `p.y` pixels per em and below, by none from `p.z` up, linearly between.
// The texel's em (PS1 pixels, bits 18-14 of a ramp, outlined or label texel; 0: not lettering) over w is its size on screen in pixels per em.
float text_darken(uint t, float w, vec3 p) {
    uint em = (t >> 14) & 31u;
    if ((t & 0x40000000u) != 0u || ((t >> 28) & 3u) == 3u || em == 0u || p.x <= 0.0) return 0.0;
    float k = clamp((p.z - float(em) / w) / max(p.z - p.y, 1.0e-3), 0.0, 1.0);
    return 0.5 * p.x * k * w;
}

// CLUT entry i of the glyph's palette: `slot` is the draw's palette slot (gpu_hw.c hw_vertex res).
uint text_palette(uint slot, uint i) { return texel_slot(i, slot); }

// The PS1 word of an outlined glyph's pixel: `picked` (the outline's CLUT entry or the lettering's) for the colour key, the lettering's `body`
// word for the semi-transparency bit. The outline is a band of the glyph, not texels of its own: the original's outline entries carry the STP bit
// (the info CLUT's black, index 1, is 0x8000) so that black is not the colour key, and a semi-transparent sprite (the MISS pop-up) blended that
// outline half and half, while the fill stayed solid. As the CPU twin (pc_ui_dist_colour's blend555), the lettering decides.
uint outline_word(uint picked, uint body) {
    if (picked == 0u) return 0u;
    uint word = (picked & 0x7fffu) | (body & 0x8000u);
    return word == 0u ? 1u : word; // (black without the bit is still not the colour key)
}

// Texel t at distance d drawn with edges w PS1 pixels wide (a pixel's
// footprint) through palette slot `slot`: its coverage (returned), its colour (5-bit
// rgb, blended between the CLUT's) and the PS1 word that stands for it
// (semi-transparency bit; 0: the colour key, nothing drawn).
float text_colour(uint t, float d, float w, uint slot, out vec3 colour, out uint word) {
    float body = clamp(0.5 + d / w, 0.0, 1.0), outer = clamp(0.5 + (d + 1.0) / w, 0.0, 1.0);
    if ((t & 0x40000000u) != 0u) { // a direct colour (icons)
        word = ((t >> 14) & 0x7fffu) | (((t >> 29) & 1u) << 15);
        colour = rgb(word); // (the callers then blend it between texels: text_direct_rgb)
        return word == 0u ? 0.0 : body;
    }
    uint mode = (t >> 28) & 3u, hi = (t >> 23) & 15u, lo = (t >> 19) & 15u;
    if (mode == 3u) { // soft (a glow's halo): the colour in bits 27-14 (r 5, g 5, b 4), the distance bits an alpha
        uint b4 = (t >> 24) & 15u;
        word = ((t >> 14) & 31u) | (((t >> 19) & 31u) << 5) | (((b4 << 1) | (b4 >> 3)) << 10);
        colour = rgb(word);
        return clamp(0.5 + d / 64.0, 0.0, 1.0);
    }
    if (mode == 2u) { // a label: its outline colour (lo) into its lettering's (hi)
        uint b = text_palette(slot, hi);
        if ((t & 0x08000000u) == 0u) {
            word = b;
            colour = rgb(b);
            return b == 0u ? 0.0 : body;
        }
        uint o = text_palette(slot, lo);
        word = outline_word(body >= 0.5 ? b : o, b);
        colour = mix(rgb(o), rgb(b), body);
        return word == 0u ? 0.0 : outer;
    }
    // The original glyph's ramp: index lo at the edge up to hi inside.
    uint b = text_palette(slot, lo + uint(floor(body * float(hi - lo) + 0.5)));
    if (mode == 0u) {
        word = b;
        colour = rgb(b);
        return b == 0u ? 0.0 : body;
    }
    uint o = text_palette(slot, 1u); // outlined: CLUT index 1 around it
    word = outline_word(body >= 0.5 ? b : o, b);
    colour = mix(rgb(o), rgb(b), body);
    return word == 0u ? 0.0 : outer;
}
#endif
