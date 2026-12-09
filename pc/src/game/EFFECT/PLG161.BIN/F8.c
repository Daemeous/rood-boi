#include "common.h"

#define VS_ROTATING_SURFACE_FUNCTION vs_effect_gigaTempest_0
#include "pc/src/game/EFFECT/rotatingSurfaces.h"

#define VS_RING_FUNCTION vs_effect_gigaTempest_1
#define VS_RING_COLORS vs_effects_plg161RingColorFactors
#define VS_RING_TRANSPOSED
#include "pc/src/game/EFFECT/rings.h"

#define VS_TRAIL_ORIGIN_FUNCTION vs_effects_plg161NinePointTrailSetOrigin
#define VS_TRAIL_TARGET_FUNCTION vs_effects_plg161NinePointTrailSetTarget
#define VS_TRAIL_CONTROL_FUNCTION vs_effects_plg161NinePointTrailSetControl
#define VS_TRAIL_INIT_FUNCTION vs_effects_plg161NinePointTrailInit
#define VS_TRAIL_UPDATE_FUNCTION vs_effects_plg161NinePointTrailAdvance
#define VS_TRAIL_RENDER_FUNCTION vs_effects_plg161NinePointTrailDraw
#define VS_TRAIL_DISPATCH_FUNCTION vs_effect_gigaTempest_2
#define VS_TRAIL_CORNER_STATE vs_effects_plg161TrailEmissionCounter
#include "pc/src/game/EFFECT/trails9.h"

#define VS_GRID_FUNCTION vs_effect_gigaTempest_3
#include "pc/src/game/EFFECT/grids.h"

#define VS_RING_FUNCTION vs_effect_gigaTempest_4
#define VS_RING_COLORS vs_effects_plg161RingColorFactors2
#include "pc/src/game/EFFECT/rings.h"
