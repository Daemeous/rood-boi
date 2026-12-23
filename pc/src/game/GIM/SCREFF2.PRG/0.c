#include "common.h"
#include "0.h"
#include "pc/src/game/SLUS_010.40/31724.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/573B8.h"
#include "pc/src/game/spriteItem.h"
#include <libgte.h>
#include "gpu.h"

void vs_setScreenBlurDepth(int arg0)
{
    vs_effects_screenEffectOverlay->blurDepth = arg0;
    if (vs_effects_screenEffectOverlay->blurActive == 0) {
        if (arg0 != 0) {
            vs_effects_screenEffectOverlay->blurActive = 1U;
            vs_render_reserveTexturePages(0x1B, 5, 6);
        }
    } else if (arg0 == 0) {
        vs_effects_screenEffectOverlay->blurActive = 0U;
        vs_render_retireTexturePages(0x1B, 5, 6);
    }
}

void vs_effects_drawScreenBlur(void)
{
    int temp_v0;
    int var_s0;
    int x;
    int var_s2;
    int y;
    u_long* temp_s4;

    temp_s4 = vs_scratch_menu()->orderingTable;

    for (y = 192; y >= 0; y -= 32) {
        for (var_s2 = 0x100; var_s2 >= 0; var_s2 -= 64) {
            for (x = 0x40; x >= 0; x -= 0x20) {
                int s5 = pc_frames_page(PC_FRAME_EFFECT, var_s2, 0, semiTransparencyQuarterFront);

                if (x == 0x40) {
                    vs_battle_spriteItem(temp_s4, 0x160, (var_s2 + 2) | ((y + 30) << 16),
                        0x40000 | 0x40, s5 | 0xE1000200, (y + 0x1C) << 8);
                } else {
                    vs_battle_spriteItem(temp_s4, 0x160, (var_s2 + x + 0x1E) | ((y + 2) << 16),
                        0x1C0004, s5 | 0xE1000200, (x + 0x1C) | (y << 8));
                }
            }
        }
    }

    for (y = 192; y >= 0; y -= 32) {
        for (x = 0x120; x >= 0; x -= 32) {
            for (var_s0 = 0; var_s0 < 3; ++var_s0) {
                int brightness, xy, wh;

                switch (var_s0) {
                case 0:
                    brightness = 0x160;
                    xy = (x + 2) | ((y + 2) << 16);
                    wh = 0x1C001C;
                    break;
                case 1:
                    brightness = 0x160;
                    xy = ((x - 2) & 0xFFFF) | ((y - 2) << 16);
                    wh = 0x200020;
                    break;
                default:
                    brightness = 0x60;
                    xy = x | (y << 0x10);
                    wh = 0x200020;
                    break;
                }

                temp_v0 = pc_frames_page(PC_FRAME_EFFECT, x & 0x1C0, 0, var_s0 == 0 ? semiTransparencyQuarterFront : semiTransparencyHalf);

                vs_battle_spriteItem(
                    temp_s4, brightness, xy, wh, temp_v0 | 0xE1000200, (x & 0x20) | (y << 8));
            }
        }
    }

    /* The picture's own screen area (the sprites above draw in it) and, drawn last, the display's again: items drawn in
     * the reverse of the order they are made in, so the last is made first. */
    var_s0 = vs_effects_screenEffectOverlay->blurDepth - 3;
    vs_battle_maskItem(temp_s4 + var_s0, 1);
    vs_battle_tileFlatItem(temp_s4 + var_s0, 0, 0, 0, 0x140 | (0xE0 << 16));
    {
        /* the effect's frame (the display drawn into it, then sampled above), then the frame shown again */
        int w, h, at = pc_frames_xy(PC_FRAME_EFFECT, 0, 0);
        pc_frames_size(PC_FRAME_EFFECT, &w, &h);
        vs_battle_areaItem(temp_s4 + var_s0, at & 0xFFFF, at >> 16, w, h, 1, at & 0xFFFF, at >> 16);
        at = pc_frames_xy(vs_main_frameBuf == 0 ? PC_FRAME_1 : PC_FRAME_0, 0, 0);
        pc_frames_size(vs_main_frameBuf == 0 ? PC_FRAME_1 : PC_FRAME_0, &w, &h);
        vs_battle_maskItem(temp_s4, 0);
        vs_battle_areaItem(temp_s4, at & 0xFFFF, at >> 16, w, h, 1, at & 0xFFFF, at >> 16);
    }
}

void vs_effects_setScreenLensDistortion(short arg0, short arg1)
{
    vs_effects_screenEffectOverlay->lensZoom = arg0;
    vs_effects_screenEffectOverlay->lensDistortion = arg1;
}
