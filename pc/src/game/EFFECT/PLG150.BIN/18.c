#include "common.h"

#define VS_TILED_RING_FUNCTION vs_effect_emeticBomb_0
#define VS_TILED_RING_COLORS vs_effects_plg150TiledRingColorFactors
#include "pc/src/game/EFFECT/tiledRings.h"

#define VS_GRID_FUNCTION vs_effect_emeticBomb_1
#include "pc/src/game/EFFECT/grids.h"

#define VS_SURFACE_FUNCTION vs_effect_emeticBomb_2
#define VS_SURFACE_VERTICES vs_effects_plg150SurfaceVertices
#include "pc/src/game/EFFECT/surfaces.h"

#define VS_RING_FUNCTION vs_effect_emeticBomb_3
#define VS_RING_COLORS vs_effects_plg150RingColorFactors
#define VS_RING_TRANSPOSED
#include "pc/src/game/EFFECT/rings.h"
