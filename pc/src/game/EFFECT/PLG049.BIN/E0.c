#define VS_TRAIL_ORIGIN_FUNCTION vs_spiritSurge_0_origin
#define VS_TRAIL_TARGET_FUNCTION vs_effects_plg049TrailSetTarget
#define VS_TRAIL_CONTROL_FUNCTION vs_effects_plg049TrailSetControl
#define VS_TRAIL_INIT_FUNCTION vs_effects_plg049NinePointTrailInit
#define VS_TRAIL_UPDATE_FUNCTION vs_effects_plg049NinePointTrailAdvance
#define VS_TRAIL_RENDER_FUNCTION vs_effects_plg049NinePointTrailDraw
#define VS_TRAIL_DISPATCH_FUNCTION vs_spiritSurge_renderTrails
#define VS_TRAIL_CORNER_STATE vs_effects_plg049TrailEmissionCounter
#include "pc/src/game/EFFECT/trails9.h"

/**
 * Concentric text circles over caster
 */
#define VS_RING_FUNCTION vs_spiritSurge_1
#define VS_RING_COLORS vs_effects_plg049RingColorFactors
#include "pc/src/game/EFFECT/rings.h"

/**
 * Target impact
 */
#define VS_TILED_RING_FUNCTION vs_spiritSurge_2
#define VS_TILED_RING_COLORS vs_effects_plg049TiledRingColorFactors
#include "pc/src/game/EFFECT/tiledRings.h"

/**
 * Column of light and particles on cast
 */
#define VS_ROTATING_SURFACE_FUNCTION vs_spiritSurge_3
#include "pc/src/game/EFFECT/rotatingSurfaces.h"
