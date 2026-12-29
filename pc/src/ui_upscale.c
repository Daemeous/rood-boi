/* 2D / UI texture magnification with MMPX (ui_upscale.h).
 *
 * MMPX: Morgan McGuire and Mara Gagiu, "MMPX Style-Preserving Pixel Art
 * Magnification", Journal of Computer Graphics Techniques 10(2), 2021. The
 * kernel (pc_ui_mmpx2x here, pc/shaders/vulkan/ui_mmpx.comp on the GPU) is a
 * port of the authors' reference implementation, MIT licence, Copyright 2020
 * Morgan McGuire & Mara Gagiu (THIRD_PARTY.md). MMPX magnifies by 2;
 * 4x and 8x run it twice and three times, as the paper does for 4x.
 *
 * Nothing is shipped: every texture is the game's own VRAM, decoded through
 * its CLUT when a 2D primitive samples it, as PS1 colours (5:5:5 + the
 * semi-transparency bit, 0 = the transparent colour key). MMPX only ever
 * copies input texels, so the palette, the colour key and the STP bit (and
 * so the PS1's opaque / translucent texel passes) are exactly the original's.
 *
 * Cache. A region (page, CLUT, texel rectangle) is hashed by content; an
 * entry per distinct content holds its place in the atlas. A location table
 * remembers each region's last content and the VRAM tile generations it was
 * read at, so regions in tiles nothing wrote since are hits without hashing.
 * New content is magnified before the batch that samples it draws (GPU:
 * upload of the decoded source texels, then one MMPX pass per factor of 2,
 * one dispatch per entry; CPU: the same kernel, result uploaded). Each
 * entry is magnified clamped to its own rectangle, so sprites packed next to
 * each other in a page never bleed into one another. When the atlas is
 * full everything is dropped and rebuilt from what is drawn next.
 *
 * Not UI: regions inside a drawing area used this frame or the last
 * (render-to-texture: screen effects sample the framebuffer) and regions
 * whose content changes on most frames (bypassed for a while) stay nearest. */
#define _POSIX_C_SOURCE 200809L
#include "tex_provider.h"
#include "tex_window.h"
#include "gl_api.h"
#include "ui_upscale.h"
#include "ui_text.h"
#include "ui_draw_settings.h" /* ui_text font: glyph regions drawn from a font instead of magnified */
#include "button_prompts.h" /* button pictographs and sprites drawn from icon fonts */
#include "ui_bubbles.h" /* emote bubbles drawn as shapes and fonts (ui_emotes.c) */
#include "ui_traced.h" /* the end screen's pictures of words set in a font */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "gl_shaders.h" /* pc_glsl_ui_mmpx (pc/shaders/vulkan/ui_mmpx.comp) */
#ifdef ROOD_VULKAN
#include "vk_core.h"
#include "vk_hooks.h"
#include "vk_shaders.h"
#endif

int pc_ui_upscale = PC_UI_NEAREST;
int pc_ui_subpixel = 0;
const char* const pc_ui_upscale_names[2] = { "nearest", "mmpx" };

#define MAX_LEVELS 3 /* 8x */
static int atlas_w, atlas_h, atlas_factor, atlas_levels; /* source texel space; factor = 1 << levels */
static uint16_t* shadow;                                  /* atlas_w x atlas_h source texels (verify, CPU path) */

/* ---- the MMPX kernel (CPU reference and fallback) ---- */

static inline uint32_t luma(uint32_t c)
{
    uint32_t r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    uint32_t sum = ((r << 3) | (r >> 2)) + ((g << 3) | (g >> 2)) + ((b << 3) | (b >> 2));
    return (sum + 1) * (c == 0 ? 256u : 1u);
}
static inline int all_eq2(uint32_t B, uint32_t A0, uint32_t A1) { return ((B ^ A0) | (B ^ A1)) == 0; }
static inline int all_eq3(uint32_t B, uint32_t A0, uint32_t A1, uint32_t A2)
{
    return ((B ^ A0) | (B ^ A1) | (B ^ A2)) == 0;
}
static inline int all_eq4(uint32_t B, uint32_t A0, uint32_t A1, uint32_t A2, uint32_t A3)
{
    return ((B ^ A0) | (B ^ A1) | (B ^ A2) | (B ^ A3)) == 0;
}
static inline int any_eq3(uint32_t B, uint32_t A0, uint32_t A1, uint32_t A2) { return B == A0 || B == A1 || B == A2; }
static inline int none_eq2(uint32_t B, uint32_t A0, uint32_t A1) { return B != A0 && B != A1; }
static inline int none_eq4(uint32_t B, uint32_t A0, uint32_t A1, uint32_t A2, uint32_t A3)
{
    return B != A0 && B != A1 && B != A2 && B != A3;
}
void pc_ui_mmpx2x(const uint32_t* source, int w, int h, uint32_t* dst)
{
#define S(x, y) source[((y) < 0 ? 0 : (y) >= h ? h - 1 : (y)) * w + ((x) < 0 ? 0 : (x) >= w ? w - 1 : (x))]
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t A = S(x - 1, y - 1), B = S(x, y - 1), C = S(x + 1, y - 1);
            uint32_t D = S(x - 1, y), E = S(x, y), F = S(x + 1, y);
            uint32_t G = S(x - 1, y + 1), H = S(x, y + 1), I = S(x + 1, y + 1);
            uint32_t J = E, K = E, L = E, M = E;
            if (((A ^ E) | (B ^ E) | (C ^ E) | (D ^ E) | (F ^ E) | (G ^ E) | (H ^ E) | (I ^ E)) != 0) {
                uint32_t P = S(x, y - 2), Sv = S(x, y + 2), Q = S(x - 2, y), R = S(x + 2, y);
                uint32_t Bl = luma(B), Dl = luma(D), El = luma(E), Fl = luma(F), Hl = luma(H);
                /* 1:1 slope rules */
                if ((D == B && D != H && D != F) && (El >= Dl || E == A) && any_eq3(E, A, C, G)
                    && ((El < Dl) || A != D || E != P || E != Q))
                    J = D;
                if ((B == F && B != D && B != H) && (El >= Bl || E == C) && any_eq3(E, A, C, I)
                    && ((El < Bl) || C != B || E != P || E != R))
                    K = B;
                if ((H == D && H != F && H != B) && (El >= Hl || E == G) && any_eq3(E, A, G, I)
                    && ((El < Hl) || G != H || E != Sv || E != Q))
                    L = H;
                if ((F == H && F != B && F != D) && (El >= Fl || E == I) && any_eq3(E, C, G, I)
                    && ((El < Fl) || I != H || E != R || E != Sv))
                    M = F;
                /* Intersection rules */
                if ((E != F && all_eq4(E, C, I, D, Q) && all_eq2(F, B, H)) && (F != S(x + 3, y)))
                    K = M = F;
                if ((E != D && all_eq4(E, A, G, F, R) && all_eq2(D, B, H)) && (D != S(x - 3, y)))
                    J = L = D;
                if ((E != H && all_eq4(E, G, I, B, P) && all_eq2(H, D, F)) && (H != S(x, y + 3)))
                    L = M = H;
                if ((E != B && all_eq4(E, A, C, H, Sv) && all_eq2(B, D, F)) && (B != S(x, y - 3)))
                    J = K = B;
                if (Bl < El && all_eq4(E, G, H, I, Sv) && none_eq4(E, A, D, C, F))
                    J = K = B;
                if (Hl < El && all_eq4(E, A, B, C, P) && none_eq4(E, D, G, I, F))
                    L = M = H;
                if (Fl < El && all_eq4(E, A, D, G, Q) && none_eq4(E, B, C, I, H))
                    K = M = F;
                if (Dl < El && all_eq4(E, C, F, I, R) && none_eq4(E, B, A, G, H))
                    J = L = D;
                /* 2:1 slope rules */
                if (H != B) {
                    if (H != A && H != E && H != C) {
                        if (all_eq3(H, G, F, R) && none_eq2(H, D, S(x + 2, y - 1)))
                            L = M;
                        if (all_eq3(H, I, D, Q) && none_eq2(H, F, S(x - 2, y - 1)))
                            M = L;
                    }
                    if (B != I && B != G && B != E) {
                        if (all_eq3(B, A, F, R) && none_eq2(B, D, S(x + 2, y + 1)))
                            J = K;
                        if (all_eq3(B, C, D, Q) && none_eq2(B, F, S(x - 2, y + 1)))
                            K = J;
                    }
                }
                if (F != D) {
                    if (D != I && D != E && D != C) {
                        if (all_eq3(D, A, H, Sv) && none_eq2(D, B, S(x + 1, y + 2)))
                            J = L;
                        if (all_eq3(D, G, B, P) && none_eq2(D, H, S(x + 1, y - 2)))
                            L = J;
                    }
                    if (F != E && F != A && F != G) {
                        if (all_eq3(F, C, H, Sv) && none_eq2(F, B, S(x - 1, y + 2)))
                            K = M;
                        if (all_eq3(F, I, B, P) && none_eq2(F, H, S(x - 1, y - 2)))
                            M = K;
                    }
                }
            }
            uint32_t* o = dst + (size_t)(2 * y) * (2 * w) + 2 * x;
            o[0] = J, o[1] = K, o[2 * w] = L, o[2 * w + 1] = M;
        }
#undef S
}
/* `levels` passes of 2x over a w x h region of PS1 colours. */
static uint32_t* magnify_cpu(const uint16_t* texels, int w, int h, int levels)
{
    uint32_t* a = malloc((size_t)w * h * sizeof *a);
    if (!a)
        return NULL;
    for (int i = 0; i < w * h; i++)
        a[i] = texels[i];
    for (int l = 0; l < levels; l++) {
        uint32_t* b = malloc((size_t)w * h * 4 * sizeof *b);
        if (!b) {
            free(a);
            return NULL;
        }
        pc_ui_mmpx2x(a, w, h, b);
        free(a);
        a = b, w *= 2, h *= 2;
    }
    return a;
}

/* ---- regions, entries and the atlas ---- */

/* What an entry's image is made from, to make it again at another factor (pc_ui_upscale_refactor). */
enum { MADE_SPRITE, MADE_PROMPT, MADE_EMOTE, MADE_GLYPH, MADE_IMAGE, MADE_TRACED };
/* A page's region as looked up: u0..v1 of page word `tpage` with the CLUT word it was classified with (an unpaletted page is decoded and
 * drawn with none: region_clut), drawn by DrawPrim or not (`immediate`: pc_ui_text_immediate), for a picture set in a font or not
 * (`picture`: pc_ui_upscale_draw_picture). */
typedef struct {
    uint8_t u0, v0, u1, v1, immediate, picture;
    uint16_t tpage, clut;
} region;
/* The CLUT word region `r` is decoded and drawn with (none for an unpaletted page: pc_ui_upscale_lookup). */
static unsigned region_clut(const region* r) { return (r->tpage >> 7 & 3) >= 2 ? 0 : r->clut; }
typedef struct {
    uint64_t hash; /* content (0: empty slot) */
    uint16_t x, y, w, h; /* atlas origin and size (source texels) */
    int text; /* drawn from a font (ui_text.c), not magnified */
    /* MADE_*: a sprite from its source texels (the shadow); a font's region of a page (prompt, emote or glyph) from `from`; a laid-out
     * glyph's image from `image`. */
    uint8_t made;
    region from;
    uint64_t glyph_key; /* its glyph as the font named it (remakeable: as it names it now) */
    int image, saved; /* saved: `image`'s description kept (pc_ui_text_image_save), drawn again from it */
    unsigned char image_saved[PC_UI_TEXT_IMAGE_SAVED];
} entry;
#define ENTRY_SLOTS 16384
static entry entries[ENTRY_SLOTS];
static long entry_count, entry_texels;

typedef struct {
    uint64_t key; /* page, CLUT, rectangle (0: empty slot) */
    uint64_t hash;   /* its last content */
    pc_tex_sampling seen; /* the page, palette and box (with their versions) it was read at */
    int has_seen;
    unsigned epoch;       /* the check-everything epoch it was read in (the prompts changed) */
    int changes, last_change, bypass_until, last_used;
    int16_t x, y; /* its offset: entry's atlas origin - the decoded rectangle's origin (in texels) */
} location;
#define LOCATION_SLOTS 8192
static location locations[LOCATION_SLOTS];
static long location_count;

static unsigned epoch = 1; /* bumped when every region's content must be checked again (what the prompts show changed) */
static int frame;
static int debug = -1; /* ROOD_UI_DEBUG: 1 events, 2 every new region and decision */
static int areas[8][5]; /* drawing areas: x, y, w, h, last frame used */

/* Shelf allocator over the atlas's source texel space. */
#define MAX_SHELVES 256
static struct {
    int y, h, x;
} shelves[MAX_SHELVES];
static int shelf_count, shelf_bottom;

/* Regions waiting for their magnification (pc_ui_upscale_prepare). */
typedef struct {
    int x, y, w, h;
} pending_entry;
#define MAX_PENDING 1024
static pending_entry pending[MAX_PENDING];
static int pending_count;
/* Glyph regions drawn from a font (ui_text): their finished texels, uploaded
 * into the last level as they are. */
typedef struct {
    int x, y, w, h;
    uint32_t* texels;
} pending_text;
static pending_text pending_texts[MAX_PENDING];
static int pending_text_count;
static long frame_new_texels;

static pc_ui_upscale_stats stats;
static double frame_ms_acc, miss_ms_acc;
static long frame_lookups_acc, frame_misses_acc;

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}
static int draw_picture; /* pc_ui_upscale_draw_picture */
void pc_ui_upscale_draw_picture(int picture) { draw_picture = picture > 0 && picture < 256 ? picture : 0; }
void pc_ui_upscale_draw_area(const int* clip)
{
    int oldest = 0;
    for (int i = 0; i < 8; i++) {
        if (areas[i][0] == clip[0] && areas[i][1] == clip[1] && areas[i][2] == clip[2] && areas[i][3] == clip[3]) {
            areas[i][4] = frame;
            return;
        }
        if (areas[i][4] < areas[oldest][4])
            oldest = i;
    }
    memcpy(areas[oldest], clip, 4 * sizeof(int));
    areas[oldest][4] = frame;
    if (debug > 1)
        fprintf(stderr, "[ui] drawing area %d,%d %dx%d\n", clip[0], clip[1], clip[2], clip[3]);
}
static int factor_for(int scale);
static int make_atlas(int factor);
/* The atlas factor the images at internal resolution `scale` draw with; 0: no atlas wanted. */
static int wanted_factor(int scale)
{
    return PC_UI_DRAW_SETTING(text, pc_ui_text) || pc_button_prompts_active() || PC_UI_DRAW_SETTING(bubbles, pc_ui_bubbles)
            || PC_UI_DRAW_SETTING(upscale, pc_ui_upscale) == PC_UI_MMPX ? factor_for(scale) : 0;
}
int pc_ui_upscale_factor_moves(int scale)
{
    const int want = wanted_factor(scale);
    return want && atlas_factor && want != atlas_factor;
}
void pc_ui_upscale_frame(int scale)
{
    if (debug < 0)
        debug = getenv("ROOD_UI_DEBUG") ? atoi(getenv("ROOD_UI_DEBUG")) : 0;
    ++frame;
    /* The atlas the image's draws sample, made before any of them asks (pc_ui_upscale_draw_factor): made by the first lookup instead,
     * a present that tested the factor before then drew its text in the glyphs' own cells, and the next one laid out, so the
     * picture depended on whether anything had drawn text before (a game resumed at a talk bubble had not; one booted had). */
    int want = wanted_factor(scale);
    if (want && atlas_factor != want)
        make_atlas(want);
    if (PC_UI_DRAW_SETTING(text, pc_ui_text))
        pc_ui_text_warm(); /* glyph fields made ahead of use (on the glyph worker) */
    pc_ui_text_frame();
    frame_new_texels = 0;
    if (!frame_lookups_acc)
        return; /* an image without 2D: keep the last numbers */
    stats.frame_lookups = frame_lookups_acc;
    stats.frame_misses = frame_misses_acc;
    stats.frame_ms = frame_ms_acc;
    stats.miss_ms = miss_ms_acc;
    frame_lookups_acc = frame_misses_acc = 0;
    frame_ms_acc = miss_ms_acc = 0;
}
/* The atlas factor for internal resolution `scale`, whatever uses it: the
 * next power of two at or above the scale (3x samples a 4x atlas). Text and
 * icons (ui_text, button_prompts: distance texels, drawn anti-aliased at
 * any resolution, the window's too) take at least 4 a texel, at 1x too. */
static int factor_for(int scale)
{
    int f = scale < 2 ? 0 : scale <= 2 ? 2 : scale <= 4 ? 4 : 8;
    if ((PC_UI_DRAW_SETTING(text, pc_ui_text) || pc_button_prompts_active() || PC_UI_DRAW_SETTING(bubbles, pc_ui_bubbles)) && f < 4)
        f = 4;
    return f;
}
int pc_ui_upscale_factor(int scale)
{
    if (PC_UI_DRAW_SETTING(upscale, pc_ui_upscale) != PC_UI_MMPX || scale < 2)
        return 0;
    return factor_for(scale);
}

static void drop_all(void)
{
    memset(entries, 0, sizeof entries);
    memset(locations, 0, sizeof locations);
    entry_count = entry_texels = location_count = 0;
    shelf_count = shelf_bottom = 0;
    pending_count = 0;
    for (int i = 0; i < pending_text_count; i++)
        free(pending_texts[i].texels);
    pending_text_count = 0;
}
static const char* full_reason = "requested";
void pc_ui_upscale_reset(void)
{
    if (debug > 0)
        fprintf(stderr, "[ui] atlas reset (%s full): %ld entries, %ld texels, %ld locations, %d shelves\n", full_reason,
            entry_count, entry_texels, location_count, shelf_count);
    full_reason = "requested";
    drop_all();
    ++stats.resets;
}
static int allocate(int w, int h, int* x, int* y)
{
    int best = -1;
    for (int i = 0; i < shelf_count; i++)
        if (shelves[i].h >= h && shelves[i].h <= h + h / 2 + 4 && shelves[i].x + w <= atlas_w
            && (best < 0 || shelves[i].h < shelves[best].h))
            best = i;
    if (best < 0) {
        int sh = (h + 3) & ~3;
        if (shelf_count == MAX_SHELVES || shelf_bottom + sh > atlas_h || w > atlas_w)
            return 0;
        best = shelf_count++;
        shelves[best].y = shelf_bottom, shelves[best].h = sh, shelves[best].x = 0;
        shelf_bottom += sh;
    }
    *x = shelves[best].x, *y = shelves[best].y;
    shelves[best].x += w;
    return 1;
}

/* ---- GPU backends ---- */

static int backend = -1; /* 1 Vulkan compute, 2 GL compute, 0 CPU (uploads only), -2 unavailable */
static int cpu_only = -1;
static GLuint gl_levels[MAX_LEVELS + 1], gl_program, gl_verify_fbo;
static GLint gl_rect;
#ifdef ROOD_VULKAN
static vk_image vk_levels[MAX_LEVELS + 1];
static VkDescriptorSetLayout vk_set;
static VkPipelineLayout vk_layout;
static VkPipeline vk_pipe;
#endif

static void destroy_atlas(void)
{
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        for (int l = 0; l <= MAX_LEVELS; l++)
            if (vk_levels[l].image)
                vk_image_destroy_later(&vk_levels[l]);
        memset(vk_levels, 0, sizeof vk_levels);
    } else
#endif
    {
        for (int l = 0; l <= MAX_LEVELS; l++)
            if (gl_levels[l])
                gl_DeleteTextures(1, &gl_levels[l]);
        memset(gl_levels, 0, sizeof gl_levels);
    }
    free(shadow);
    shadow = NULL;
    atlas_factor = 0;
}
static GLuint gl_level_texture(int w, int h, GLenum format)
{
    GLuint t;
    gl_GenTextures(1, &t);
    gl_BindTexture(GL_TEXTURE_2D, t);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl_TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl_TexImage2D(GL_TEXTURE_2D, 0, format, w, h, 0, GL_RED_INTEGER,
        format == GL_R16UI ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT, NULL);
    gl_BindTexture(GL_TEXTURE_2D, 0);
    return t;
}
/* The atlas for magnification `factor`; 0 when it cannot be made. */
static int make_atlas(int factor)
{
    if (atlas_factor == factor)
        return 1;
    if (debug < 0)
        debug = getenv("ROOD_UI_DEBUG") ? atoi(getenv("ROOD_UI_DEBUG")) : 0;
    if (cpu_only < 0)
        cpu_only = getenv("ROOD_UI_UPSCALE_CPU") && atoi(getenv("ROOD_UI_UPSCALE_CPU"));
    /* The new atlas is made whole before the old one goes: when it cannot be, the old one (and what the frames draw from it) stays. */
    const int levels = factor == 2 ? 1 : factor == 4 ? 2 : 3, w = factor == 8 ? 512 : 1024, h = 512;
    uint16_t* fresh_shadow = calloc((size_t)w * h, sizeof *fresh_shadow);
    if (!fresh_shadow)
        return 0;
    int fresh_backend;
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        if (!vk_pipe && !cpu_only) {
            VkDescriptorType types[2] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE };
            vk_set = vk_push_layout(types, 2);
            VkPushConstantRange range = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 16 };
            VkPipelineLayoutCreateInfo info = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                .setLayoutCount = 1,
                .pSetLayouts = &vk_set,
                .pushConstantRangeCount = 1,
                .pPushConstantRanges = &range };
            if (vk_check(vkCreatePipelineLayout(vk.device, &info, NULL, &vk_layout), "vkCreatePipelineLayout")) {
                VkShaderModule cs = VK_SHADER(ui_mmpx_comp);
                vk_pipe = vk_compute_pipeline(cs, vk_layout);
                vkDestroyShaderModule(vk.device, cs, NULL);
            }
        }
        fresh_backend = vk_pipe && !cpu_only ? 1 : 0;
        VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
                                | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        vk_image fresh[MAX_LEVELS + 1];
        memset(fresh, 0, sizeof fresh);
        for (int l = fresh_backend ? 0 : levels; l <= levels; l++)
            if (!vk_image_create(&fresh[l], w << l, h << l, l ? VK_FORMAT_R32_UINT : VK_FORMAT_R16_UINT,
                    usage | (l ? VK_IMAGE_USAGE_STORAGE_BIT : 0))) {
                for (int k = 0; k <= MAX_LEVELS; k++)
                    if (fresh[k].image)
                        vk_image_destroy_later(&fresh[k]);
                free(fresh_shadow);
                backend = -2;
                return 0;
            }
        destroy_atlas();
        memcpy(vk_levels, fresh, sizeof fresh);
    } else
#endif
    {
        if (pc_gl_compute && !gl_program && !cpu_only) {
            gl_program = pc_gl_compute_program(pc_glsl_ui_mmpx);
            if (gl_program) {
                gl_rect = gl_GetUniformLocation(gl_program, "rect");
                gl_UseProgram(gl_program);
                gl_Uniform1i(gl_GetUniformLocation(gl_program, "src_level"), 0);
                gl_UseProgram(0);
            }
        }
        fresh_backend = gl_program && !cpu_only ? 2 : 0;
        GLuint fresh[MAX_LEVELS + 1] = { 0 };
        for (int l = fresh_backend ? 0 : levels; l <= levels; l++)
            fresh[l] = gl_level_texture(w << l, h << l, l ? GL_R32UI : GL_R16UI);
        destroy_atlas();
        memcpy(gl_levels, fresh, sizeof fresh);
    }
    drop_all();
    shadow = fresh_shadow;
    backend = fresh_backend;
    atlas_levels = levels, atlas_w = w, atlas_h = h;
    atlas_factor = factor;
    stats.factor = factor;
    stats.gpu = backend > 0 ? backend : 0;
    fprintf(stderr, "[ui] MMPX %dx atlas (%d x %d), %s\n", factor, atlas_w * factor, atlas_h * factor,
        backend == 1 ? "Vulkan compute" : backend == 2 ? "OpenGL compute" : "CPU");
    return 1;
}
int pc_ui_upscale_draw_factor(void)
{
    return PC_UI_DRAW_SETTING(upscale, pc_ui_upscale) == PC_UI_MMPX || PC_UI_DRAW_SETTING(text, pc_ui_text) || pc_button_prompts_active() || PC_UI_DRAW_SETTING(bubbles, pc_ui_bubbles) ? atlas_factor : 0;
}
unsigned pc_ui_upscale_gl_texture(void) { return atlas_factor ? gl_levels[atlas_levels] : 0; }
#ifdef ROOD_VULKAN
void* pc_ui_upscale_vk_view(void) { return atlas_factor ? (void*)vk_levels[atlas_levels].view : NULL; }
#endif

/* ---- lookups ---- */

static uint64_t mix64(uint64_t h)
{
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdull;
    h ^= h >> 33;
    h *= 0xc4ceb9fe1a85ec53ull;
    h ^= h >> 33;
    return h;
}
/* The region's texels as PS1 colours (row by row) and their content hash. */
static uint64_t decode(pc_tex_view view, const region* r, int u0, int v0, int w, int h, uint16_t* out)
{
    uint64_t hash = 0x9e3779b97f4a7c15ull ^ ((uint64_t)w << 32 | (uint64_t)h);
    int depth = (int)(r->tpage >> 7 & 3);
    const uint16_t* layer = pc_tex_layer(view, r->tpage);
    uint16_t palette[256];
    if (depth < 2)
        pc_tex_clut(view, region_clut(r), depth == 1, palette);
    for (int y = 0; y < h; y++) {
        uint16_t* o = out + y * w;
        const uint16_t* row = layer + ((v0 + y) & 255) * 256;
        for (int x = 0; x < w; x++)
            o[x] = depth >= 2 ? row[(u0 + x) & 255] : palette[row[(u0 + x) & 255]];
        /* Four texels at a time into the hash. */
        for (int x = 0; x < w; x += 4) {
            uint64_t word = 0;
            for (int k = 0; k < 4 && x + k < w; k++)
                word |= (uint64_t)o[x + k] << (16 * k);
            hash = mix64(hash ^ word) + 0x2545f4914f6cdd1dull;
        }
    }
    return hash | 1;
}
static entry* find_entry(uint64_t hash, int w, int h, int* found)
{
    unsigned s = (unsigned)(hash >> 20) & (ENTRY_SLOTS - 1);
    for (int probe = 0; probe < 64; probe++, s = (s + 1) & (ENTRY_SLOTS - 1)) {
        if (!entries[s].hash) {
            *found = 0;
            return &entries[s];
        }
        if (entries[s].hash == hash && entries[s].w == w && entries[s].h == h) {
            *found = 1;
            return &entries[s];
        }
    }
    *found = 0;
    return NULL;
}
static location* find_location(uint64_t key)
{
    unsigned s = (unsigned)(mix64(key) & (LOCATION_SLOTS - 1));
    for (int probe = 0; probe < 64; probe++, s = (s + 1) & (LOCATION_SLOTS - 1))
        if (!locations[s].key || locations[s].key == key)
            return &locations[s];
    return NULL;
}
static int overlaps_drawing(int x0, int y0, int x1, int y1)
{
    for (int i = 0; i < 8; i++) {
        const int* a = areas[i];
        if (a[2] <= 0 || a[3] <= 0 || frame - a[4] > 4) /* presents: 1, 2 or 4 a game frame */
            continue;
        if (x0 < a[0] + a[2] && a[0] <= x1 && y0 < a[1] + a[3] && a[1] <= y1)
            return 1;
    }
    return 0;
}
/* Whether the texels a region of a page covers lie in a drawing area (the page's rows: render-to-texture is not UI art). */
static int overlaps_texels(const region* r, int u0, int v0, int u1, int v1)
{
    int box[4] = { u0, v0, u1, v1 }, reach[2][4];
    pc_tex_sampling sampling = pc_tex_describe(NULL, r->tpage, region_clut(r), box);
    pc_tex_reach(&sampling, reach);
    return overlaps_drawing(reach[0][0], reach[0][1], reach[0][2], reach[0][3]);
}
/* A font-drawn region's content: its texels' (`decoded`), the glyph, where it sits in the page (strips of different glyphs can match) and the
 * fonts. */
static uint64_t text_hash(uint64_t decoded, uint64_t glyph_key, const region* r)
{
    return mix64(decoded ^ glyph_key ^ ((uint64_t)r->u0 | (uint64_t)r->v0 << 8 | (uint64_t)r->u1 << 16 | (uint64_t)r->v1 << 24
                                          | (uint64_t)(region_clut(r) & 0xffff) << 32)) | 1;
}
/* Whether a font draws region `r` (as `made`: a prompt, an emote, a glyph or an end screen picture), its glyph in `glyph_key`. */
static int classify_region(pc_tex_view view, const region* r, int made, uint64_t* glyph_key)
{
    int (*classify)(pc_tex_view, unsigned, unsigned, int, int, int, int, uint64_t*) = made == MADE_TRACED ? pc_ui_traced_classify : pc_ui_text_classify;
    pc_ui_text_immediate(r->immediate);
    pc_ui_traced_picture(r->picture);
    const int classified = made == MADE_PROMPT ? pc_button_prompts_classify(view, r->tpage, r->clut, r->u0, r->v0, r->u1, r->v1, glyph_key)
                         : made == MADE_EMOTE  ? pc_ui_emote_classify(view, r->tpage, r->clut, r->u0, r->v0, r->u1, r->v1, glyph_key)
                                               : classify(view, r->tpage, r->clut, r->u0, r->v0, r->u1, r->v1, glyph_key);
    pc_ui_text_immediate(-1);
    pc_ui_traced_picture(0);
    return classified;
}
static int text_render(pc_tex_view view, unsigned page_word, unsigned palette_word, int u0, int v0, int u1, int v1, int factor,
    uint64_t glyph_key, uint32_t* out)
{
    (void)glyph_key; /* (a glyph's key names only its texels) */
    return pc_ui_text_render(view, page_word, palette_word, u0, v0, u1, v1, factor, out);
}
/* Region `r` as the font draws it (`made`) at `factor` into `out` (its size times factor); glyph_key: as classify_region gave it (an
 * end screen picture is drawn in the look that key names, or not at all). */
static int render_region(pc_tex_view view, const region* r, int made, int factor, int scale, uint32_t* out, uint64_t glyph_key)
{
    int (*render)(pc_tex_view, unsigned, unsigned, int, int, int, int, int, uint64_t, uint32_t*) = made == MADE_TRACED ? pc_ui_traced_render : text_render;
    const unsigned clut = region_clut(r);
    pc_ui_text_immediate(r->immediate);
    pc_ui_traced_picture(r->picture);
    const int drawn = made == MADE_PROMPT ? pc_button_prompts_render(view, r->tpage, clut, r->u0, r->v0, r->u1, r->v1, factor, scale, out)
                    : made == MADE_EMOTE  ? pc_ui_emote_render(view, r->tpage, clut, r->u0, r->v0, r->u1, r->v1, factor, out)
                                          : render(view, r->tpage, clut, r->u0, r->v0, r->u1, r->v1, factor, glyph_key, out);
    pc_ui_text_immediate(-1);
    pc_ui_traced_picture(0);
    return drawn;
}
#define CONTEXT 3 /* texels of page context around strips (MMPX reads 3 away) */
static uint16_t decode_buffer[256 * 256];
int pc_ui_upscale_lookup(pc_tex_view view, unsigned tpage, unsigned clut, pc_tex_window window, int u0, int v0,
    int u1, int v1, int scale, int16_t offset[2])
{
    if (!pc_tex_view_valid(view) || pc_tex_window_on(window) || u0 < 0 || v0 < 0 || u1 > 255 || v1 > 255 || u1 < u0 || v1 < v0)
        return 0;
    /* ui_text: a glyph the font draws (whatever ui_upscale is). */
    uint64_t glyph_key = 0;
    const region from = { (uint8_t)u0, (uint8_t)v0, (uint8_t)u1, (uint8_t)v1, (uint8_t)pc_ui_text_immediate(-1), (uint8_t)draw_picture, (uint16_t)tpage, (uint16_t)clut };
    /* button_prompts: a PS1 button drawn as the bound key or gamepad button
     * (at internal resolution 1 too: a 2x atlas whose blocks are uniform). */
    int prompt = classify_region(view, &from, MADE_PROMPT, &glyph_key);
    /* ui_bubbles vector, ui_text font: the emote bubbles over actors. */
    int emote = !prompt && (PC_UI_DRAW_SETTING(bubbles, pc_ui_bubbles) || PC_UI_DRAW_SETTING(text, pc_ui_text))
             && classify_region(view, &from, MADE_EMOTE, &glyph_key);
    /* ui_traced, with ui_text font: a picture of words the end screen names, set in Rood Inscription. */
    int traced = !prompt && !emote && classify_region(view, &from, MADE_TRACED, &glyph_key);
    int text = prompt || emote || traced || (PC_UI_DRAW_SETTING(text, pc_ui_text) && classify_region(view, &from, MADE_GLYPH, &glyph_key));
    const int made = prompt ? MADE_PROMPT : emote ? MADE_EMOTE : traced ? MADE_TRACED : text ? MADE_GLYPH : MADE_SPRITE;
    int factor = text ? factor_for(scale) : pc_ui_upscale_factor(scale);
    if (!factor)
        return 0;
    if (atlas_factor != factor && !make_atlas(factor))
        return 0;
    if (backend == -2)
        return 0;
    double start = now_ms();
    ++stats.lookups;
    ++frame_lookups_acc;
    int depth = (int)((tpage >> 7) & 3);
    if (depth == 3)
        depth = 2;
    if (depth == 2)
        clut = 0;
    uint64_t key = (uint64_t)((tpage & 0x1f) | (unsigned)depth << 5) << 48 | (uint64_t)(clut & 0xffff) << 32
                 | (uint64_t)u0 << 24 | (uint64_t)v0 << 16 | (uint64_t)u1 << 8 | (uint64_t)v1;
    key |= 1ull << 63;
    if (prompt) {
        /* What the prompts show changed (device, mode, bindings): every
         * region's content is checked again (its hash names the icon). */
        static unsigned prompt_generation;
        if (prompt_generation != pc_button_prompts_generation()) {
            prompt_generation = pc_button_prompts_generation();
            ++epoch;
        }
        key |= 1ull << 62 | 1ull << 61; /* page bits stop at 55; ui_text's generation below 61 */
    } else if (text) {
        key |= 1ull << 62 | (uint64_t)(PC_UI_DRAW_SETTING(text_generation, pc_ui_text_generation) & 0x1f) << 56;
        /* A sign ui_text draws in one style or another by where it is
         * printed (beside the digits, or in the info style's words) keeps a
         * place for each: the style's low bit (bit 55 is free above the page). */
        if (!emote && !traced)
            key |= (glyph_key >> 36 & 1) << 55;
        if (traced) /* (a picture's piece is its own: the pictures' drawn boxes overlap, a piece of one may sample the texels of another's) */
            key ^= (uint64_t)from.picture << 40;
    }
    /* Strips (an image drawn a few rows or columns at a time: the title
     * menu's waving labels) take their neighbours from the page as context:
     * clamped at a one-texel edge MMPX would see no shapes at all. */
    int region[4] = { u0, v0, u1, v1 };
    if (!text) { /* drawn from the font: no context (either way: the digits' colon is 3 wide) */
        if (v1 - v0 < 3)
            v0 = v0 < CONTEXT ? 0 : v0 - CONTEXT, v1 = v1 + CONTEXT > 255 ? 255 : v1 + CONTEXT;
        if (u1 - u0 < 3)
            u0 = u0 < CONTEXT ? 0 : u0 - CONTEXT, u1 = u1 + CONTEXT > 255 ? 255 : u1 + CONTEXT;
    }
    if (u0 != region[0] || v0 != region[1] || u1 != region[2] || v1 != region[3]) {
        /* No context from a framebuffer next to the page. */
        if (overlaps_texels(&from, u0, v0, u1, v1))
            u0 = region[0], v0 = region[1], u1 = region[2], v1 = region[3];
    }
    int w = u1 - u0 + 1, h = v1 - v0 + 1;
    location* loc = find_location(key);
    if (!loc) {
        frame_ms_acc += now_ms() - start;
        full_reason = "locations";
        return -1; /* the table is full */
    }
    int fresh = !loc->key;
    if (fresh) {
        memset(loc, 0, sizeof *loc);
        loc->key = key;
        ++location_count;
        int tx = (int)(tpage & 15) * 64, ty = (int)((tpage >> 4) & 1) * 256;
        int shift = depth == 0 ? 2 : depth == 1 ? 1 : 0;
    }
    if (loc->bypass_until > frame) {
        ++stats.bypassed;
        frame_ms_acc += now_ms() - start;
        return 0;
    }
    /* Unchanged texels and palette since it was read (their versions): the same content. A view without versions keeps nothing. */
    int current = !fresh && loc->hash && loc->has_seen && loc->epoch == epoch && view.versions
        && pc_tex_box_current(view.versions, &loc->seen)
        && (loc->seen.palette.id == 0 || pc_tex_current(view.versions, loc->seen.palette));
    loc->last_used = frame;
    if (current) {
        ++stats.hits;
        offset[0] = loc->x, offset[1] = loc->y;
        frame_ms_acc += now_ms() - start;
        return text ? 2 : 1;
    }
    /* Render-to-texture (the framebuffer as a texture) is not UI art. */
    {
        if (overlaps_texels(&from, u0, v0, u1, v1)) {
            if (debug > 1)
                fprintf(stderr, "[ui] page %x clut %x uv %d,%d..%d,%d is in a drawing area: nearest\n", tpage, clut, u0,
                    v0, u1, v1);
            ++stats.bypassed;
            frame_ms_acc += now_ms() - start;
            return 0;
        }
    }
    uint64_t hash = decode(view, &from, u0, v0, w, h, decode_buffer);
    if (text)
        hash = text_hash(hash, glyph_key, &from);
    {
        static const pc_tex_versions none;
        int box[4] = { u0, v0, u1, v1 };
        loc->seen = pc_tex_describe(view.versions ? view.versions : &none, tpage, clut, box);
        loc->has_seen = view.versions != NULL;
        loc->epoch = epoch;
    }
    if (loc->hash && loc->hash != hash) {
        /* Content that changes on most frames (animations drawn into VRAM,
         * streamed images) is not cached: nearest for a while. */
        loc->changes = frame - loc->last_change <= 4 ? loc->changes + 1 : 1;
        loc->last_change = frame;
        if (loc->changes >= 4) {
            loc->bypass_until = frame + 120;
            loc->changes = 0;
            loc->hash = 0;
            ++stats.bypassed;
            if (debug > 0)
                fprintf(stderr, "[ui] region page %x clut %x %d,%d..%d,%d changes every frame: nearest\n", tpage,
                    clut, u0, v0, u1, v1);
            frame_ms_acc += now_ms() - start;
            return 0;
        }
    }
    int found;
    entry* e = find_entry(hash, w, h, &found);
    if (!e) {
        frame_ms_acc += now_ms() - start;
        full_reason = "entries";
        return -1;
    }
    if (!found) {
        long budget = backend > 0 ? (1l << 20) : (1l << 16);
        /* (the end screen's pictures set in the font are drawn in boxes with a margin: never left to the sheet a frame) */
        if ((frame_new_texels + (long)w * h > budget && !traced) || pending_count == MAX_PENDING
            || pending_text_count == MAX_PENDING) {
            ++stats.over_budget;
            loc->hash = 0; /* next frame */
            frame_ms_acc += now_ms() - start;
            return 0;
        }
        int x, y;
        if (!allocate(w, h, &x, &y)) {
            frame_ms_acc += now_ms() - start;
            full_reason = "space";
            return -1;
        }
        uint32_t* texels = NULL;
        if (text) {
            texels = malloc((size_t)w * factor * h * factor * sizeof *texels);
            if (!texels || !render_region(view, &from, made, factor, scale, texels, glyph_key)) {
                free(texels);
                loc->hash = 0;
                frame_ms_acc += now_ms() - start;
                return 0; /* as the original */
            }
        }
        e->hash = hash, e->x = (uint16_t)x, e->y = (uint16_t)y, e->w = (uint16_t)w, e->h = (uint16_t)h;
        e->text = text;
        e->made = (uint8_t)made, e->from = from, e->glyph_key = glyph_key;
        e->image = -1, e->saved = 0;
        ++entry_count;
        entry_texels += (long)w * h;
        frame_new_texels += (long)w * h;
        for (int r = 0; r < h; r++)
            memcpy(shadow + (size_t)(y + r) * atlas_w + x, decode_buffer + r * w, (size_t)w * 2);
        if (text)
            pending_texts[pending_text_count++] = (pending_text){ x, y, w, h, texels };
        else
            pending[pending_count++] = (pending_entry){ x, y, w, h };
        ++stats.misses;
        ++frame_misses_acc;
        if (debug > 1)
            fprintf(stderr, "[ui] new %dx%d page %x clut %x uv %d,%d -> atlas %d,%d\n", w, h, tpage, clut, u0, v0, x,
                y);
    } else
        ++stats.hits;
    loc->hash = hash;
    loc->x = (int16_t)(e->x - u0), loc->y = (int16_t)(e->y - v0);
    offset[0] = loc->x, offset[1] = loc->y;
    frame_ms_acc += now_ms() - start;
    return text ? 2 : 1;
}

/* A laid-out glyph's image (ui_text.c, ui_text_layout line): not a VRAM
 * region but texels the font draws, cached by their content key. */
int pc_ui_upscale_lookup_image(int image, int scale, int16_t offset[2])
{
    uint64_t key;
    int w, h, factor = factor_for(scale);
    if (!factor || !pc_ui_text_image_key(image, &key, &w, &h))
        return 0;
    if (atlas_factor != factor && !make_atlas(factor))
        return 0;
    if (backend == -2)
        return 0;
    double start = now_ms();
    ++stats.lookups;
    ++frame_lookups_acc;
    uint64_t hash = mix64(key ^ 0x6c61796f7574ull) | 1;
    int found;
    entry* e = find_entry(hash, w, h, &found);
    if (!e) {
        frame_ms_acc += now_ms() - start;
        full_reason = "entries";
        return -1;
    }
    if (!found) {
        long budget = backend > 0 ? (1l << 20) : (1l << 16);
        if (frame_new_texels + (long)w * h > budget || pending_text_count == MAX_PENDING) {
            ++stats.over_budget;
            frame_ms_acc += now_ms() - start;
            return 0;
        }
        int x, y;
        if (!allocate(w, h, &x, &y)) {
            frame_ms_acc += now_ms() - start;
            full_reason = "space";
            return -1;
        }
        uint32_t* texels = malloc((size_t)w * factor * h * factor * sizeof *texels);
        if (!texels || !pc_ui_text_image_render(image, factor, texels)) {
            free(texels);
            frame_ms_acc += now_ms() - start;
            return 0;
        }
        e->hash = hash, e->x = (uint16_t)x, e->y = (uint16_t)y, e->w = (uint16_t)w, e->h = (uint16_t)h;
        e->text = 1;
        e->made = MADE_IMAGE, e->image = image;
        e->saved = pc_ui_text_image_save(image, e->image_saved);
        ++entry_count;
        entry_texels += (long)w * h;
        frame_new_texels += (long)w * h;
        for (int r = 0; r < h; r++) /* (the shadow copy: nothing of VRAM) */
            memset(shadow + (size_t)(y + r) * atlas_w + x, 0, (size_t)w * 2);
        pending_texts[pending_text_count++] = (pending_text){ x, y, w, h, texels };
        ++stats.misses;
        ++frame_misses_acc;
    } else
        ++stats.hits;
    offset[0] = (int16_t)e->x, offset[1] = (int16_t)e->y;
    frame_ms_acc += now_ms() - start;
    return 2;
}

/* ---- magnifying what was looked up ---- */

static void prepare_cpu(void)
{
    for (int i = 0; i < pending_count; i++) {
        const pending_entry* p = &pending[i];
        uint16_t* texels = malloc((size_t)p->w * p->h * 2);
        if (!texels)
            continue;
        for (int r = 0; r < p->h; r++)
            memcpy(texels + r * p->w, shadow + (size_t)(p->y + r) * atlas_w + p->x, (size_t)p->w * 2);
        uint32_t* out = magnify_cpu(texels, p->w, p->h, atlas_levels);
        free(texels);
        if (!out)
            continue;
        int f = atlas_factor;
#ifdef ROOD_VULKAN
        if (pc_vk_on()) {
            size_t bytes = (size_t)p->w * f * p->h * f * 4;
            vk_slice slice = vk_arena(bytes, 16);
            if (slice.data) {
                memcpy(slice.data, out, bytes);
                VkBufferImageCopy region = { .bufferOffset = slice.offset,
                    .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                    .imageOffset = { p->x * f, p->y * f, 0 },
                    .imageExtent = { (uint32_t)(p->w * f), (uint32_t)(p->h * f), 1 } };
                vkCmdCopyBufferToImage(vk_cmd(), slice.buffer, vk_levels[atlas_levels].image, VK_IMAGE_LAYOUT_GENERAL,
                    1, &region);
            }
        } else
#endif
        {
            gl_BindTexture(GL_TEXTURE_2D, gl_levels[atlas_levels]);
            gl_PixelStorei(GL_UNPACK_ALIGNMENT, 4);
            gl_PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            gl_TexSubImage2D(GL_TEXTURE_2D, 0, p->x * f, p->y * f, p->w * f, p->h * f, GL_RED_INTEGER, GL_UNSIGNED_INT,
                out);
            gl_BindTexture(GL_TEXTURE_2D, 0);
        }
        free(out);
    }
}
#ifdef ROOD_VULKAN
static void prepare_vulkan(void)
{
    VkCommandBuffer cmd = vk_cmd();
    /* Source texels into level 0. */
    for (int i = 0; i < pending_count; i++) {
        const pending_entry* p = &pending[i];
        vk_slice slice = vk_arena((VkDeviceSize)p->w * p->h * 2, 16);
        if (!slice.data)
            return;
        for (int r = 0; r < p->h; r++)
            memcpy((uint16_t*)slice.data + r * p->w, shadow + (size_t)(p->y + r) * atlas_w + p->x, (size_t)p->w * 2);
        VkBufferImageCopy region = { .bufferOffset = slice.offset,
            .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
            .imageOffset = { p->x, p->y, 0 },
            .imageExtent = { (uint32_t)p->w, (uint32_t)p->h, 1 } };
        vkCmdCopyBufferToImage(cmd, slice.buffer, vk_levels[0].image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
    }
    vk_barrier();
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, vk_pipe);
    for (int l = 0; l < atlas_levels; l++) {
        vk_descriptors d = { 0 };
        vk_descriptors_image(&d, 0, vk_levels[l].view, vk.nearest);
        vk_descriptors_storage_image(&d, 1, vk_levels[l + 1].view);
        vk_descriptors_push(&d, VK_PIPELINE_BIND_POINT_COMPUTE, vk_layout);
        for (int i = 0; i < pending_count; i++) {
            const pending_entry* p = &pending[i];
            int rect[4] = { p->x << l, p->y << l, p->w << l, p->h << l };
            vkCmdPushConstants(cmd, vk_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof rect, rect);
            vkCmdDispatch(cmd, (uint32_t)(rect[2] + 7) / 8, (uint32_t)(rect[3] + 7) / 8, 1);
        }
        vk_barrier();
    }
}
#endif
static void prepare_gl(void)
{
    gl_BindTexture(GL_TEXTURE_2D, gl_levels[0]);
    gl_PixelStorei(GL_UNPACK_ALIGNMENT, 2);
    gl_PixelStorei(GL_UNPACK_ROW_LENGTH, atlas_w);
    for (int i = 0; i < pending_count; i++) {
        const pending_entry* p = &pending[i];
        gl_TexSubImage2D(GL_TEXTURE_2D, 0, p->x, p->y, p->w, p->h, GL_RED_INTEGER, GL_UNSIGNED_SHORT,
            shadow + (size_t)p->y * atlas_w + p->x);
    }
    gl_PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    gl_UseProgram(gl_program);
    gl_ActiveTexture(GL_TEXTURE0);
    for (int l = 0; l < atlas_levels; l++) {
        gl_BindTexture(GL_TEXTURE_2D, gl_levels[l]);
        gl_BindImageTexture(1, gl_levels[l + 1], 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32UI);
        for (int i = 0; i < pending_count; i++) {
            const pending_entry* p = &pending[i];
            gl_Uniform4i(gl_rect, p->x << l, p->y << l, p->w << l, p->h << l);
            gl_DispatchCompute((GLuint)((p->w << l) + 7) / 8, (GLuint)((p->h << l) + 7) / 8, 1);
        }
        gl_MemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
    }
    gl_BindTexture(GL_TEXTURE_2D, 0);
    gl_UseProgram(0);
}
/* Font-drawn glyph regions: their texels into the last level. */
static void upload_texts(void)
{
    int f = atlas_factor;
    for (int i = 0; i < pending_text_count; i++) {
        const pending_text* p = &pending_texts[i];
#ifdef ROOD_VULKAN
        if (pc_vk_on()) {
            size_t bytes = (size_t)p->w * f * p->h * f * 4;
            vk_slice slice = vk_arena(bytes, 16);
            if (slice.data) {
                memcpy(slice.data, p->texels, bytes);
                VkBufferImageCopy region = { .bufferOffset = slice.offset,
                    .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                    .imageOffset = { p->x * f, p->y * f, 0 },
                    .imageExtent = { (uint32_t)(p->w * f), (uint32_t)(p->h * f), 1 } };
                vkCmdCopyBufferToImage(vk_cmd(), slice.buffer, vk_levels[atlas_levels].image, VK_IMAGE_LAYOUT_GENERAL,
                    1, &region);
            }
        } else
#endif
        {
            gl_BindTexture(GL_TEXTURE_2D, gl_levels[atlas_levels]);
            gl_PixelStorei(GL_UNPACK_ALIGNMENT, 4);
            gl_PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            gl_TexSubImage2D(GL_TEXTURE_2D, 0, p->x * f, p->y * f, p->w * f, p->h * f, GL_RED_INTEGER, GL_UNSIGNED_INT,
                p->texels);
            gl_BindTexture(GL_TEXTURE_2D, 0);
        }
        free(p->texels);
    }
    pending_text_count = 0;
}
void pc_ui_upscale_prepare(void)
{
    if (!pending_count && !pending_text_count)
        return;
    double start = now_ms();
#ifdef ROOD_VULKAN
    if (pc_vk_on()) {
        vk_end_rendering();
        if (pending_count && backend == 1)
            prepare_vulkan();
        else if (pending_count)
            prepare_cpu();
        upload_texts();
        vk_barrier();
    } else
#endif
    {
        if (pending_count && backend == 2)
            prepare_gl();
        else if (pending_count)
            prepare_cpu();
        upload_texts();
    }
    pending_count = 0;
    miss_ms_acc += now_ms() - start;
}

/* ---- another factor, the images kept ---- */

/* After pc_ui_upscale_refactor: for each texel of the atlas before it (its source texel space), the entry there + 1 in `moved`, which holds
 * how far that entry's image moved. */
static uint16_t* moved_at;
static int16_t (*moved)[2];
static int moved_w, moved_h;
/* Before it: the texels the draws kept sample (pc_ui_upscale_used), over the atlas's source texel space; an image none samples is let go. */
static uint8_t* used_at;
void pc_ui_upscale_refactor_end(void)
{
    free(moved_at);
    free(moved);
    free(used_at);
    moved_at = NULL, moved = NULL, used_at = NULL;
    moved_w = moved_h = 0;
}
int pc_ui_upscale_refactor_begin(int scale)
{
    pc_ui_upscale_refactor_end();
    const int want = wanted_factor(scale);
    if (!want || !atlas_factor || want == atlas_factor)
        return 0;
    used_at = calloc((size_t)atlas_w * atlas_h, 1);
    return used_at != NULL;
}
void pc_ui_upscale_used(int x, int y)
{
    if (used_at && x >= 0 && y >= 0 && x < atlas_w && y < atlas_h)
        used_at[(size_t)y * atlas_w + x] = 1;
}
static int entry_used(const entry* e)
{
    for (int r = 0; r < e->h; r++)
        if (memchr(used_at + (size_t)(e->y + r) * atlas_w + e->x, 1, e->w))
            return 1;
    return 0;
}
int pc_ui_upscale_moved(int x, int y, int16_t delta[2])
{
    if (!moved_at || x < 0 || y < 0 || x >= moved_w || y >= moved_h || !moved_at[(size_t)y * moved_w + x])
        return 0;
    const int16_t* d = moved[moved_at[(size_t)y * moved_w + x] - 1];
    delta[0] = d[0], delta[1] = d[1];
    return 1;
}
int pc_ui_upscale_keep_begin(void)
{
    pc_ui_upscale_refactor_end();
    if (!atlas_factor)
        return 0;
    used_at = calloc((size_t)atlas_w * atlas_h, 1);
    return used_at != NULL;
}
int pc_ui_upscale_reset_keeping(void)
{
    if (!used_at)
        return -1;
    pc_ui_upscale_prepare(); /* (what is still to be magnified or uploaded: an image kept is drawn whole) */
    entry* kept = malloc((size_t)(entry_count ? entry_count : 1) * sizeof *kept);
    if (!kept) {
        pc_ui_upscale_refactor_end();
        return -1;
    }
    int n = 0;
    for (int i = 0; i < ENTRY_SLOTS && n < entry_count; i++)
        if (entries[i].hash && entry_used(&entries[i]))
            kept[n++] = entries[i];
    const int count = shelf_count;
    typeof(shelves) held;
    memcpy(held, shelves, sizeof shelves);
    if (debug > 0)
        fprintf(stderr, "[ui] atlas reset (%s full): %ld entries, %d a held draw samples kept where they are\n", full_reason, entry_count, n);
    full_reason = "requested";
    drop_all();
    ++stats.resets;
    /* The shelves as they were, each filled up to its last image kept (the space after it free again), the empty ones at the bottom let go. */
    memcpy(shelves, held, sizeof shelves);
    shelf_count = count;
    for (int i = 0; i < shelf_count; i++)
        shelves[i].x = 0;
    for (int k = 0; k < n; k++) {
        int found;
        entry* e = find_entry(kept[k].hash, kept[k].w, kept[k].h, &found);
        if (!e || found)
            continue; /* (not met: the entries kept are distinct, the table emptied) */
        *e = kept[k];
        ++entry_count;
        entry_texels += (long)e->w * e->h;
        for (int i = 0; i < shelf_count; i++)
            if (e->y >= shelves[i].y && e->y < shelves[i].y + shelves[i].h && e->x + e->w > shelves[i].x)
                shelves[i].x = e->x + e->w;
    }
    while (shelf_count && !shelves[shelf_count - 1].x)
        --shelf_count;
    shelf_bottom = shelf_count ? shelves[shelf_count - 1].y + shelves[shelf_count - 1].h : 0;
    free(kept);
    pc_ui_upscale_refactor_end();
    return n;
}
/* A laid-out glyph's image with the content `hash` (as pc_ui_upscale_lookup_image takes it) and size: its id now (an id is valid until the
 * next layout: the image may have another), or -1. */
static int image_now(int image, uint64_t hash, int w, int h)
{
    static int ids[8192];
    static int id_count = -1;
    uint64_t key;
    int iw, ih;
    if (image >= 0 && pc_ui_text_image_key(image, &key, &iw, &ih) && iw == w && ih == h && (mix64(key ^ 0x6c61796f7574ull) | 1) == hash)
        return image;
    if (image == -2) { /* (a refactor begins: the ids listed again when one is asked for) */
        id_count = -1;
        return -1;
    }
    if (id_count < 0)
        id_count = pc_ui_text_images_now(ids, (int)(sizeof ids / sizeof ids[0]));
    for (int i = 0; i < id_count; i++)
        if (pc_ui_text_image_key(ids[i], &key, &iw, &ih) && iw == w && ih == h && (mix64(key ^ 0x6c61796f7574ull) | 1) == hash)
            return ids[i];
    return -1;
}
/* Whether entry `e` can be made again as it was (a sprite from its source texels; what a font drew: its page region classified and
 * hashed again, its laid-out glyph's image found by its key, `e->image` set to its id now): the font draws it again at another factor. */
static int remakeable(pc_tex_view view, entry* e)
{
    if (e->made == MADE_SPRITE)
        return 1;
    if (e->made == MADE_IMAGE && e->saved)
        return 1;
    if (e->made == MADE_IMAGE) /* (a picture's: found by its key) */
        return (e->image = image_now(e->image, e->hash, e->w, e->h)) >= 0;
    if (!pc_tex_view_valid(view))
        return 0;
    uint64_t glyph_key = 0;
    const region* r = &e->from;
    if (!classify_region(view, r, e->made, &glyph_key)) {
        if (debug > 0)
            fprintf(stderr, "[ui] atlas image %d,%d (uv %d,%d..%d,%d) no longer a font's\n", e->x, e->y, r->u0, r->v0, r->u1, r->v1);
        return 0;
    }
    e->glyph_key = glyph_key;
    return text_hash(decode(view, r, r->u0, r->v0, r->u1 - r->u0 + 1, r->v1 - r->v0 + 1, decode_buffer), glyph_key, r)
        == e->hash;
}
static int taller_first(const void* a, const void* b)
{
    const entry *x = a, *y = b;
    return x->h != y->h ? y->h - x->h : y->w - x->w;
}
static int remake_fails; /* pc_ui_upscale_fail_remake: the next remake's first font-drawn image is taken as not drawn */
void pc_ui_upscale_fail_remake(void) { remake_fails = 1; }
int pc_ui_upscale_refactor(pc_tex_view view, int scale)
{
    const int want = wanted_factor(scale);
    if (!used_at || !want || !atlas_factor || want == atlas_factor || backend == -2) {
        pc_ui_upscale_refactor_end();
        return 0;
    }
    image_now(-2, 0, 0, 0);
    entry* kept = malloc((size_t)(entry_count ? entry_count : 1) * sizeof *kept);
    int (*place)[2] = malloc((size_t)(entry_count ? entry_count : 1) * sizeof *place);
    uint16_t* source = malloc((size_t)atlas_w * atlas_h * sizeof *source);
    moved_at = calloc((size_t)atlas_w * atlas_h, sizeof *moved_at);
    moved = malloc((size_t)(entry_count ? entry_count : 1) * sizeof *moved);
    int n = 0, unused = 0, ok = kept && place && source && moved_at && moved && shadow;
    for (int i = 0; ok && i < ENTRY_SLOTS; i++)
        if (entries[i].hash && !entry_used(&entries[i]))
            ++unused; /* (none of the draws kept samples it: a draw that asks again makes it at the new factor) */
        else if (entries[i].hash) {
            ok = n < entry_count;
            if (ok)
                kept[n] = entries[i];
            ok = ok && remakeable(view, &kept[n]);
            if (ok)
                ++n;
            else if (debug > 0)
                fprintf(stderr, "[ui] atlas image %d,%d %dx%d (made %d) cannot be made again\n", entries[i].x, entries[i].y, entries[i].w,
                    entries[i].h, entries[i].made);
        }
    qsort(kept, (size_t)n, sizeof *kept, taller_first);
    /* Where each goes in the atlas at the new factor (its size: 512 source texels wide at 8), the shelves as they are put back after. */
    const int old_w = atlas_w, old_h = atlas_h, old_shelf_count = shelf_count, old_bottom = shelf_bottom;
    typeof(shelves) old_shelves;
    memcpy(old_shelves, shelves, sizeof shelves);
    atlas_w = want == 8 ? 512 : 1024, atlas_h = 512;
    shelf_count = shelf_bottom = 0;
    for (int i = 0; ok && i < n; i++)
        ok = allocate(kept[i].w, kept[i].h, &place[i][0], &place[i][1]);
    atlas_w = old_w, atlas_h = old_h, shelf_count = old_shelf_count, shelf_bottom = old_bottom;
    memcpy(shelves, old_shelves, sizeof shelves);
    /* What the fonts drew, drawn at the new factor first: the old atlas goes only once every image is in hand (as a lookup draws an image
     * before it takes a place). */
    uint32_t** drawn = calloc((size_t)(n ? n : 1), sizeof *drawn);
    ok = ok && drawn;
    for (int i = 0; ok && i < n; i++) {
        const entry* k = &kept[i];
        if (k->made == MADE_SPRITE)
            continue;
        drawn[i] = malloc((size_t)k->w * want * k->h * want * sizeof *drawn[i]);
        ok = drawn[i] && !remake_fails
          && (k->made != MADE_IMAGE ? render_region(view, &k->from, k->made, want, scale, drawn[i], k->glyph_key)
              : k->saved            ? pc_ui_text_image_render_saved(k->image_saved, want, drawn[i])
                                    : pc_ui_text_image_render(k->image, want, drawn[i]));
        remake_fails = 0;
        if (!ok && debug > 0)
            fprintf(stderr, "[ui] atlas image %d,%d %dx%d (made %d) not drawn at %dx\n", k->x, k->y, k->w, k->h, k->made, want);
    }
    if (ok) {
        memcpy(source, shadow, (size_t)old_w * old_h * sizeof *source);
        ok = make_atlas(want);
    }
    if (!ok) {
        fprintf(stderr, "[ui] the atlas's images not made again at %dx: let go\n", want);
        for (int i = 0; drawn && i < n; i++)
            free(drawn[i]);
        free(drawn), free(kept), free(place), free(source);
        pc_ui_upscale_refactor_end();
        return 0;
    }
    for (int i = 0; i < n; i++) {
        const entry* k = &kept[i];
        int x, y, found;
        allocate(k->w, k->h, &x, &y); /* (the places planned: the same shelves in the same order) */
        entry* e = find_entry(k->hash, k->w, k->h, &found);
        if (!e || found) { /* (not met: the entries kept are distinct, the atlas new) */
            free(drawn[i]);
            continue;
        }
        *e = *k;
        e->x = (uint16_t)x, e->y = (uint16_t)y;
        ++entry_count;
        entry_texels += (long)k->w * k->h;
        for (int r = 0; r < k->h; r++) {
            memcpy(shadow + (size_t)(y + r) * atlas_w + x, source + (size_t)(k->y + r) * old_w + k->x, (size_t)k->w * 2);
            for (int c = 0; c < k->w; c++)
                moved_at[(size_t)(k->y + r) * old_w + k->x + c] = (uint16_t)(i + 1);
        }
        moved[i][0] = (int16_t)(x - k->x), moved[i][1] = (int16_t)(y - k->y);
        if (pending_count == MAX_PENDING || pending_text_count == MAX_PENDING)
            pc_ui_upscale_prepare();
        if (k->made == MADE_SPRITE) {
            pending[pending_count++] = (pending_entry){ x, y, k->w, k->h };
            continue;
        }
        pending_texts[pending_text_count++] = (pending_text){ x, y, k->w, k->h, drawn[i] };
    }
    moved_w = old_w, moved_h = old_h;
    pc_ui_upscale_prepare();
    fprintf(stderr, "[ui] the atlas's %d images made again at %dx (%d that no kept draw samples let go)\n", n, want, unused);
    free(drawn), free(kept), free(place), free(source);
    return 1;
}

/* ---- statistics and self-check ---- */

void pc_ui_upscale_get_stats(pc_ui_upscale_stats* s)
{
    *s = stats;
    s->entries = entry_count;
    s->texels = entry_texels;
    s->factor = atlas_factor;
}
static int read_level(int x, int y, int w, int h, uint32_t* out)
{
#ifdef ROOD_VULKAN
    if (pc_vk_on())
        return vk_read_image(&vk_levels[atlas_levels], VK_IMAGE_ASPECT_COLOR_BIT, x, y, w, h, out, 4);
#endif
    if (!gl_verify_fbo)
        gl_GenFramebuffers(1, &gl_verify_fbo);
    gl_BindFramebuffer(GL_FRAMEBUFFER, gl_verify_fbo);
    gl_FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gl_levels[atlas_levels], 0);
    gl_ReadBuffer(GL_COLOR_ATTACHMENT0);
    gl_PixelStorei(GL_PACK_ALIGNMENT, 4);
    gl_ReadPixels(x, y, w, h, GL_RED_INTEGER, GL_UNSIGNED_INT, out);
    gl_BindFramebuffer(GL_FRAMEBUFFER, 0);
    return 1;
}
int pc_ui_upscale_verify(long* mismatches, long* foreign)
{
    *mismatches = *foreign = 0;
    if (!atlas_factor)
        return 0;
    pc_ui_upscale_prepare();
    int checked = 0, f = atlas_factor;
    for (int s = 0; s < ENTRY_SLOTS; s++) {
        const entry* e = &entries[s];
        if (!e->hash || e->text) /* font-drawn glyphs are not MMPX */
            continue;
        uint16_t* texels = malloc((size_t)e->w * e->h * 2);
        uint32_t* gpu = malloc((size_t)e->w * f * e->h * f * 4);
        uint32_t* cpu = NULL;
        if (texels && gpu) {
            for (int r = 0; r < e->h; r++)
                memcpy(texels + r * e->w, shadow + (size_t)(e->y + r) * atlas_w + e->x, (size_t)e->w * 2);
            cpu = magnify_cpu(texels, e->w, e->h, atlas_levels);
        }
        if (cpu && read_level(e->x * f, e->y * f, e->w * f, e->h * f, gpu)) {
            ++checked;
            static uint8_t present[65536 / 8];
            memset(present, 0, sizeof present);
            for (int k = 0; k < e->w * e->h; k++)
                present[texels[k] >> 3] |= (uint8_t)(1 << (texels[k] & 7));
            for (long i = 0; i < (long)e->w * f * e->h * f; i++) {
                if (gpu[i] != cpu[i])
                    ++*mismatches;
                if (gpu[i] > 0xffff || !(present[gpu[i] >> 3] & (1 << (gpu[i] & 7))))
                    ++*foreign;
            }
        }
        free(texels);
        free(gpu);
        free(cpu);
    }
    return checked;
}

/* ---- sub-pixel 2D placement (pc_ui_subpixel) ----
 *
 * The PS1 draws 2D at whole pixels, and the game's text code positions
 * glyphs in 16.16 fixed point that the packet truncates: while a talk
 * bubble zooms open or shut its text is scaled, and the truncation makes
 * the glyphs' spacing and sizes jump a pixel at a time. The glyph emitter
 * (fixed_font_char.zig) records the unrounded corners by its item's key
 * (draw_items.h pc_frame_item_key) and the frame it was made in; the
 * polygon path takes them for the item of that key in that frame whose
 * whole-pixel corners still match (a slot holds another item the next
 * frame). */
extern unsigned pc_frame_serial(void) __attribute__((weak)); /* draw_items.c */
static unsigned precise_frame(void) { return pc_frame_serial ? pc_frame_serial() : 0; }
#define PRECISE_SLOTS 4096
static struct {
    uintptr_t packet;
    unsigned frame; /* the frame its item was made in (pc_frame_serial) */
    uint32_t xy[4]; /* the corners as the packet holds them (x | y << 16) */
    float f[8];
} precise[PRECISE_SLOTS];
void pc_ui_precise_quad(const void* packet, const float* corners)
{
    unsigned s = (unsigned)(((uintptr_t)packet >> 2) * 2654435761u) & (PRECISE_SLOTS - 1);
    if (debug > 2)
        fprintf(stderr, "[ui] glyph %p at %.3f,%.3f..%.3f,%.3f\n", packet, corners[0], corners[1], corners[6], corners[7]);
    ++stats.recorded;
    precise[s].packet = (uintptr_t)packet;
    precise[s].frame = precise_frame();
    for (int i = 0; i < 4; i++) {
        precise[s].xy[i] = (uint32_t)(uint16_t)(int16_t)floorf(corners[i * 2])
                         | (uint32_t)(uint16_t)(int16_t)floorf(corners[i * 2 + 1]) << 16;
        precise[s].f[i * 2] = corners[i * 2], precise[s].f[i * 2 + 1] = corners[i * 2 + 1];
    }
}
/* The recorded corners whatever pc_ui_subpixel is (ui_text_layout line
 * places scaled glyphs from them). */
/* The slot holding the recorded corners of the glyph whose key is `packet` in this frame, -1 none. */
int pc_ui_precise_slot(const void* packet)
{
    unsigned s = (unsigned)(((uintptr_t)packet >> 2) * 2654435761u) & (PRECISE_SLOTS - 1);
    return precise[s].packet == (uintptr_t)packet && precise[s].frame == precise_frame() ? (int)s : -1;
}
int pc_ui_precise_find(int slot, const unsigned* xy, int count, float* corners)
{
    if (count != 4 || slot < 0)
        return 0;
    for (int i = 0; i < 4; i++)
        if (precise[slot].xy[i] != xy[i])
            return 0;
    memcpy(corners, precise[slot].f, sizeof precise[slot].f);
    return 1;
}
int pc_ui_precise_lookup(int slot, const unsigned* xy, int count, float* corners)
{
    if (!PC_UI_DRAW_SETTING(subpixel, pc_ui_subpixel) || count != 4)
        return 0;
    if (debug > 2)
        fprintf(stderr, "[ui] 2D quad: %s\n", slot >= 0 ? "recorded" : "not recorded");
    if (slot < 0)
        return 0;
    for (int i = 0; i < 4; i++)
        if (precise[slot].xy[i] != xy[i])
            return 0;
    memcpy(corners, precise[slot].f, sizeof precise[slot].f);
    ++stats.precise;
    for (int i = 0; i < 8; i++)
        if (corners[i] != floorf(corners[i])) {
            ++stats.fractional;
            break;
        }
    return 1;
}

/* ---- where magnified 2D was drawn (tests: RPC ui_upscale mask) ---- */
static uint8_t drawn[512][1024 / 8];
void pc_ui_upscale_note(float x0, float y0, float x1, float y1)
{
    int a = (int)floorf(x0), b = (int)floorf(y0), c = (int)ceilf(x1), d = (int)ceilf(y1);
    a = a < 0 ? 0 : a, b = b < 0 ? 0 : b, c = c > 1024 ? 1024 : c, d = d > 512 ? 512 : d;
    for (int y = b; y < d; y++)
        for (int x = a; x < c; x++)
            drawn[y][x >> 3] |= (uint8_t)(1 << (x & 7));
}
int pc_ui_upscale_mask(const char* path)
{
    FILE* f = fopen(path, "wb");
    if (!f)
        return -1;
    fprintf(f, "P5\n1024 512\n255\n");
    for (int y = 0; y < 512; y++)
        for (int x = 0; x < 1024; x++)
            fputc(drawn[y][x >> 3] & (1 << (x & 7)) ? 255 : 0, f);
    memset(drawn, 0, sizeof drawn);
    return fclose(f) ? -1 : 0;
}

/* Cached regions as VRAM rectangles of their texels (x0, y0, x1, y1
 * inclusive) and colour depth, up to `max` (tests). */
int pc_ui_upscale_regions(int (*out)[5], int max)
{
    int n = 0;
    for (int i = 0; i < LOCATION_SLOTS && n < max; i++) {
        const location* l = &locations[i];
        if (!l->key || !l->hash || frame - l->last_used > 4)
            continue; /* drawn in the last frames only */
        unsigned page = (unsigned)(l->key >> 48) & 0x1f, depth = (unsigned)(l->key >> 53) & 3;
        int u0 = (int)(l->key >> 24) & 255, v0 = (int)(l->key >> 16) & 255, u1 = (int)(l->key >> 8) & 255,
            v1 = (int)l->key & 255;
        int tx = (int)(page & 15) * 64, ty = (int)((page >> 4) & 1) * 256, shift = depth == 0 ? 2 : depth == 1 ? 1 : 0;
        out[n][0] = tx + (u0 >> shift), out[n][1] = ty + v0, out[n][2] = tx + (u1 >> shift), out[n][3] = ty + v1;
        out[n][4] = (int)depth;
        ++n;
    }
    return n;
}
