#include "common.h"

#define VS_MESH10_FUNCTION vs_effect_gravisAether_0
#define VS_MESH10_VERTICES vs_effects_plg153Mesh10Vertices
#define VS_MESH10_FACES vs_effects_plg153Mesh10Faces
#include "pc/src/game/EFFECT/meshes10.h"

#define VS_RING_FUNCTION vs_effect_gravisAether_1
#define VS_RING_COLORS vs_effects_plg153RingColorFactors
#define VS_RING_TRANSPOSED
#include "pc/src/game/EFFECT/rings.h"

#define VS_PARTICLE_ORIGIN_FUNCTION vs_effects_plg153TexturedParticlesSetOrigin
#define VS_PARTICLE_TARGET_FUNCTION vs_effects_plg153TexturedParticlesSetTarget
#define VS_PARTICLE_CONTROL_FUNCTION vs_effects_plg153TexturedParticlesSetControl
#define VS_PARTICLE_RENDER_FUNCTION vs_effects_plg153TexturedParticlesDraw
#define VS_PARTICLE_DISPATCH_FUNCTION vs_effect_gravisAether_2
#define VS_PARTICLE_CORNER_STATE vs_effects_plg153ParticleEmissionCounter
#include "pc/src/game/EFFECT/particleSetup.h"

#include "pc/src/game/EFFECT/particleRender.h"

#include "pc/src/game/EFFECT/particleDispatch.h"
