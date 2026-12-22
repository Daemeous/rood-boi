#include "pc/src/fixed_angle.h"
#include "common.h"
#include "0.h"
#include "pc/src/game/SLUS_010.40/31724.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/573B8.h"
#include "pc/src/game/spriteItem.h"
#include <libgte.h>

void vs_effects_setScreenEdgeGlow(int arg0) { vs_effects_screenEffectOverlay->vignetteEnabled = arg0; }

static int vs_effects_screenDistortionEllipsePoint(int arg0, int arg1)
{
    int var_s1;

    var_s1 = 8 - ((arg0 + 8) & 0xF);
    if (var_s1 < 0) {
        var_s1 = -var_s1;
    }
    var_s1 += 0x40;
    return ((((((vs_core_mathCosineQ12(arg0 << 6) * arg1 * 0xB) >> 0xF) * var_s1) >> 6) + 0xA0) & 0xFFFF)
         | ((((((vs_core_mathSineQ12(arg0 << 6) * arg1) >> 0xC) * var_s1) >> 6) + 0x70) << 0x10);
}

/* The border's ring: four semi-transparent triangles from the corner `arg0` to the points arg1 + 1 and arg1 round the edge. */
static void vs_effects_screenDistortionAppendVignetteCorner(int arg0, int arg1, void** arg3)
{
    int var_s2;

    for (var_s2 = arg1; var_s2 < arg1 + 4; ++var_s2) {
        const int rgb[3] = { 0xFFFFFF, 0xA0A0A0, 0xA0A0A0 };
        const int xy[3] = { arg0, vs_effects_screenDistortionEllipsePoint(var_s2 + 1, 0x80), vs_effects_screenDistortionEllipsePoint(var_s2, 0x80) };

        vs_battle_shadedItem((unsigned*)arg3, 3, 1, rgb, xy);
    }
}

void vs_effects_drawScreenEdgeGlow(void)
{
    int i;
    void** temp_s4;

    temp_s4 = vs_scratch_menu()->overlayOrderingTable;
    vs_effects_screenDistortionAppendVignetteCorner(0xE00140, 6, temp_s4);
    vs_effects_screenDistortionAppendVignetteCorner(0xE00000, 0x16, temp_s4);
    vs_effects_screenDistortionAppendVignetteCorner(0, 0x26, temp_s4);
    vs_effects_screenDistortionAppendVignetteCorner(0x140, 0x36, temp_s4);

    for (i = 0; i < 0x40; ++i) {
        /* the glow's quad, drawn in the additive mode: the mode is made after it (drawn first) */
        const int rgb[4] = { 0xA0A0A0, 0xA0A0A0, 0, 0 };
        const int xy[4] = { vs_effects_screenDistortionEllipsePoint(i + 1, 0x80), vs_effects_screenDistortionEllipsePoint(i, 0x80), vs_effects_screenDistortionEllipsePoint(i + 1, 0x60),
            vs_effects_screenDistortionEllipsePoint(i, 0x60) };

        vs_battle_shadedItem((unsigned*)temp_s4, 4, 1, rgb, xy);
        vs_battle_modeItem((unsigned*)temp_s4, 0x220);
    }
}
