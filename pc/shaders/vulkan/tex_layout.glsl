#ifndef TEX_LAYOUT_GLSL
#define TEX_LAYOUT_GLSL
/* The resources image's layout (T5 slice 4), one copy for C (vk_hw.h) and the shaders (tex_pages.glsl, upload.frag, native_frag.glsl):
 * only #defines, which both read the same way. */
#define VK_TEX_PAGES_Y 0
#define VK_TEX_LAYERS 144 /* physical page layers (12 rows of 12): the 96 logical pages and the versions kept for a replay */
#define VK_TEX_LAYER_ROW 12
#define VK_TEX_PALETTES_Y 3072
#define VK_TEX_SLOTS 1024
#define VK_TEX_TABLE_Y 4096
#define VK_TEX_LOGICAL_PAGES 96 /* a table's head (a list's, the rays'): a logical page's physical layer (+ 1 for the rays) by depth * 32 + page */
#define VK_TEX_TABLE_HEAD 97    /* then the palette count; the (key << 16 | slot) pairs by key follow; a list's table then has the image count and
                                   the (image id << 16 | physical layer) pairs by id (native_frag.glsl list_image_layer) */
#define VK_TEX_IMAGE_IDS 128 /* host images by id, 1 to this: the image table's host images, then the actors' twins (images.h PC_IMAGE_HOSTS,
                                PC_IMAGE_TWINS; tex_provider.h PC_TEX_IMAGES) */
#define VK_TEX_RAYS_X 256 /* the rays' resolved table (gpu_hw.c pc_tex_resources_refresh; tex_pages.glsl ray_res): its head in the table's first row from
                             here, from the next row, VK_TEX_RAYS_W a row, the (key, slot) pairs by key */
#define VK_TEX_RAYS_W 768
#define VK_TEX_RAYS_IMAGES (VK_TEX_RAYS_X + VK_TEX_TABLE_HEAD) /* in the rays' head row after the pages': each host image's physical layer + 1
                                                                 by id - 1 (0: not made current for the rays; tex_pages.glsl ray_image_layer) */
#define VK_TEX_STAGE_X 1024 /* beside the table: an upload's picture, up to 1024 x 512 (upload.frag) */
#endif
