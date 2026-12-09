#include "common.h"

#define VS_PARTICLE_ORIGIN_FUNCTION vs_effect_quickshock_0_origin
#define VS_PARTICLE_TARGET_FUNCTION vs_effects_plg082TexturedParticlesSetTarget
#define VS_PARTICLE_CONTROL_FUNCTION vs_effects_plg082TexturedParticlesSetControl
#define VS_PARTICLE_RENDER_FUNCTION vs_effects_plg082TexturedParticlesDraw
#define VS_PARTICLE_DISPATCH_FUNCTION vs_effect_quickshock_0
#define VS_PARTICLE_CORNER_STATE vs_effects_plg156ParticleEmissionCounter
#include "pc/src/game/EFFECT/particleSetup.h"

#include "pc/src/game/EFFECT/particleRender.h"

#include "pc/src/game/EFFECT/particleDispatch.h"

#define VS_GRID_FUNCTION vs_effect_quickshock_1
#include "pc/src/game/EFFECT/grids.h"
