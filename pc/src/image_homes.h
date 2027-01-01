#ifndef ROOD_IMAGE_HOMES_H
#define ROOD_IMAGE_HOMES_H

/* TEMPORARY PLACEMENT (T5 slice 6, pc/docs/plans/2026-12-22-t5-texture-space.md; goes with the texture space, T5 slices 9-10).
 *
 * The game asks for its images by name and size (gpu.h pc_image_create) and names them in its draws by handle and image-space texels; it holds no
 * place in the texture space. Until the space is gone the host still puts each image somewhere in it, and this is where: the rectangle the game
 * itself used, so every picture stays as it was. One host table, read by boot_sdk.c alone; not a setting. The names are the images' public names
 * (the HD packs' keys: "subsystem.what"), so they stay as they are once given.
 *
 * Images whose rectangles are the same share a home: the game loads one of them at a time there, as it did. */

#include "upload_mode.h"

typedef struct {
    const char* name;
    pc_image_kind kind;
    unsigned char depth; /* a texture's texel size: 0 4-bit, 1 8-bit, 2 16-bit (its page's colour mode) */
    short x, y, w, h;    /* its home in the space, in 16-bit words */
} pc_image_home;

/* (host memory, out of the game's saved state: the table is the host's and its names point into host memory) */
static const pc_image_home pc_image_homes[] __attribute__((section(".data.rood_host_names"))) = {
    /* The interface (SYSTEM.DAT, INITBTL 18.c _loadSystemDat, and its fonts: vs_menu_frameworkInitGameInterface). The fonts' last rows
     * hold the menus' and the HUD's CLUTs. */
    { "interface.icons", PC_IMAGE_TEXTURE, 0, 768, 0, 64, 224 },
    { "interface.battle_sheet", PC_IMAGE_TEXTURE, 0, 448, 256, 64, 256 },
    { "interface.grid0", PC_IMAGE_TEXTURE, 0, 32, 256, 32, 128 },
    { "interface.grid1", PC_IMAGE_TEXTURE, 0, 160, 256, 32, 128 },
    { "effect.system_sprites", PC_IMAGE_TEXTURE, 0, 512, 256, 64, 256 },
    { "interface.fixed_palettes", PC_IMAGE_PALETTE, 0, 768, 240, 256, 1 },
    { "interface.font0", PC_IMAGE_TEXTURE, 0, 832, 0, 64, 224 },
    { "interface.font1", PC_IMAGE_TEXTURE, 0, 896, 0, 64, 224 },
    { "interface.font2", PC_IMAGE_TEXTURE, 0, 960, 66, 64, 158 },
    /* The title's own copies of the interface (TITLE 22C.c _initTitleCardScreen: its file menu's save screen) and its debug font. */
    { "title.ui_page0", PC_IMAGE_TEXTURE, 0, 768, 0, 64, 224 },
    { "title.ui_page1", PC_IMAGE_TEXTURE, 0, 448, 256, 64, 256 },
    { "title.font0", PC_IMAGE_TEXTURE, 0, 832, 0, 64, 224 },
    { "title.font1", PC_IMAGE_TEXTURE, 0, 896, 0, 64, 224 },
    { "title.debug_font", PC_IMAGE_TEXTURE, 0, 960, 66, 64, 158 },
    /* A file's row in those lists: its palette row (MENU7 and TITLE _drawFileMenuElement), with the location palette put in its place for the row's
     * picture, then put back. */
    { "card.palette", PC_IMAGE_PALETTE, 0, 768, 227, 256, 1 },
    { "card.location_palette", PC_IMAGE_PALETTE, 0, 768, 227, 256, 1 },
    { "title.card_palette", PC_IMAGE_PALETTE, 0, 768, 227, 256, 1 },
    { "title.location_palette", PC_IMAGE_PALETTE, 0, 768, 227, 256, 1 },
    { "title.save_menu_palette", PC_IMAGE_PALETTE, 0, 768, 227, 256, 1 }, /* (the title's save screen background's: TITLE _initTitleCardScreen) */
};

/* The images the game loads only while a screen is up, into pages it shares over time with others (the help, the end screens, the card
 * screens' sheet, the GIM pictures: the game's page reservations, vs_render_reserveTexturePages): placed images (pc_image_alloc), not homes
 * (the GIM pictures, whose pages the GIM file chooses, place theirs by the pages the game reserved: vs_render_updateGimImageSet).
 * pc_image_create of one of these names places it here when it is not placed already; its loader gives it up where the game retires its
 * pages (pc_image_release_named: freed after the game's own retirement frames, pc_image_advance_retirements). Until the draws carry handles
 * (T8) the place is the one the game used, so the picture stays. */
static const pc_image_home pc_image_shared[] __attribute__((section(".data.rood_host_names"))) = {
    /* MENUF's end screens: each .DIS file's pages, a 64 x 255 sheet each, and its palette row (a CLUT every 16 colours). */
    { "end_screen.congratulations.0", PC_IMAGE_TEXTURE, 0, 832, 256, 64, 255 },
    { "end_screen.congratulations.1", PC_IMAGE_TEXTURE, 0, 896, 256, 64, 255 },
    { "end_screen.congratulations.2", PC_IMAGE_TEXTURE, 0, 960, 256, 64, 255 },
    { "end_screen.congratulations_palette", PC_IMAGE_PALETTE, 0, 768, 511, 160, 1 },
    { "end_screen.time_attack_end.0", PC_IMAGE_TEXTURE, 0, 832, 256, 64, 255 },
    { "end_screen.time_attack_end_palette", PC_IMAGE_PALETTE, 0, 768, 511, 160, 1 },
    { "end_screen.time_attack_start.0", PC_IMAGE_TEXTURE, 0, 832, 256, 64, 255 },
    { "end_screen.time_attack_start.1", PC_IMAGE_TEXTURE, 0, 896, 256, 64, 255 },
    { "end_screen.time_attack_start_palette", PC_IMAGE_PALETTE, 0, 768, 511, 160, 1 },
    { "end_screen.cube_puzzle_start.0", PC_IMAGE_TEXTURE, 0, 832, 256, 64, 255 },
    { "end_screen.cube_puzzle_start.1", PC_IMAGE_TEXTURE, 0, 896, 256, 64, 255 },
    { "end_screen.cube_puzzle_start_palette", PC_IMAGE_PALETTE, 0, 768, 511, 160, 1 },
    { "end_screen.cube_puzzle_quit.0", PC_IMAGE_TEXTURE, 0, 832, 256, 64, 255 },
    { "end_screen.cube_puzzle_quit_palette", PC_IMAGE_PALETTE, 0, 768, 511, 160, 1 },
    /* The memory card screens' sheet (MENU7 _initMemcard; the title's copy: TITLE 22C.c). */
    { "card.sheet", PC_IMAGE_TEXTURE, 0, 800, 256, 224, 256 },
    { "title.card_sheet", PC_IMAGE_TEXTURE, 0, 800, 256, 224, 256 },
    /* The title's save screen background (TITLE _initTitleCardScreen: 320 x 240 texels at 8 bits over two pages, black either side of its
     * picture), given up as the title is left; and the logos the title shows first, given up once shown. */
    { "title.save_menu_bg", PC_IMAGE_TEXTURE, 1, 640, 256, 160, 240 },
    { "title.publisher_logo", PC_IMAGE_TEXTURE, 0, 320, 0, 64, 48 },
    { "title.publisher_logo_palette", PC_IMAGE_PALETTE, 0, 320, 64, 16, 1 },
    { "title.developer_logo", PC_IMAGE_TEXTURE, 0, 0, 240, 32, 14 },
    /* The help (MENUE): its sprite tiles' three sheets (15 rows of tiles: the page's last 16 rows are its CLUTs) and its CLUTs. */
    { "help.sprites.0", PC_IMAGE_TEXTURE, 0, 832, 256, 64, 240 },
    { "help.sprites.1", PC_IMAGE_TEXTURE, 0, 896, 256, 64, 240 },
    { "help.sprites.2", PC_IMAGE_TEXTURE, 0, 960, 256, 64, 240 },
    { "help.palettes", PC_IMAGE_PALETTE, 0, 768, 496, 256, 16 },
};

#endif
