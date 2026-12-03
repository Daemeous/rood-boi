/* ui_text's multi-channel signed distance fields (msdfgen core, pc/third_party/msdfgen; setting ui_text_field msdf).
 *
 * A glyph's outline (stb_truetype's shape) as a field of three channels whose median is the signed distance to the
 * outline: bilinear interpolation of the channels first, the median after, keeps a corner where a single-channel field
 * rounds it. The bytes are laid out and scaled as stbtt_GetGlyphSDF's (the same pixels, the same edge value, the same
 * distance per step), three to a pixel: the channels' median, taken in ui_text.c's distance_at, replaces its one byte. */
#ifndef ROOD_UI_MSDF_H
#define ROOD_UI_MSDF_H
#ifdef __cplusplus
extern "C" {
#endif
/* Field pixels outside the edge where ui_text.c reads the channels' median as the distance (then it blends to the exact field over as
 * many more), and how far the median may stray from the exact field before pc_msdf_glyph stores the single channel instead. */
#define PC_MSDF_NEAR 1.5f
#define PC_MSDF_AGREE 1.0f
/* An outline as stb_truetype's stbtt_GetGlyphShape gives it (its stbtt_vertex, the same layout: stb_truetype is compiled into
 * ui_text.c alone, static): types 1 move, 2 line, 3 quadratic curve (cx, cy), 4 cubic curve (cx, cy, cx1, cy1). */
typedef struct {
    short x, y, cx, cy, cx1, cy1;
    unsigned char type, padding;
} pc_msdf_vertex;
/* The glyph's field in the pixels stbtt_GetGlyphSDF would make: its box ix0, iy0 .. ix1, iy1 (stbtt_GetGlyphBitmapBoxSubpixel
 * at `scale`, padding added: w = ix1 - ix0, h = iy1 - iy0) and the arguments after it as that function's. Returns w * h * 3
 * bytes (red, green, blue of each pixel, rows top down as the SDF's; free() them) or NULL (an empty glyph, a shape the
 * generator cannot take).
 *
 * `exact` is the single-channel field of the same glyph and pixels (stbtt_GetGlyphSDF's bytes, the true distance: it takes
 * the sign from the outline's winding, so it is right where the generator is not). msdfgen has no sign for an outline that
 * overlaps itself (Alegreya's 6 and 9, where the bowl's end crosses the stem: one contour, two crossing edges, texels inside the
 * stroke that read as outside), and its own error correction only repairs the interpolation between correct texels. A pixel
 * whose median differs from `exact` by more than `agree_px` field pixels, inside and out to `near_px` outside the outline
 * (farther out ui_text.c reads the single channel: its MSDF_NEAR), is stored as that single channel: all three bytes `exact`.
 * `exact` NULL: nothing is checked. */
unsigned char* pc_msdf_glyph(const pc_msdf_vertex* vertices, int count, float scale, int ix0, int iy0, int ix1, int iy1,
    int padding, unsigned char onedge, float pixel_dist_scale, const unsigned char* exact, float agree_px, float near_px);
#ifdef __cplusplus
}
#endif
#endif
