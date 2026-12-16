// The linear session (vk_hw.c): a region of the colour target held as light while semi-transparent draws are blended
// into it by the pipelines' blend state. In: the target's encoded colours (decoded into the scratch image over the
// region; the decode also stores them as they are, for the encode's put-back). Out: the scratch image's light, encoded back over
// the region. The alpha is carried as it is.
#extension GL_GOOGLE_include_directive : require
#include "blend_style.glsl"
layout(location = 0) out vec4 color;
#ifdef SOURCE_MS
layout(binding = 0) uniform sampler2DMS source;
#ifdef ENCODE
layout(binding = 1) uniform sampler2DMS before; // the target as it was over the region (vk_hw.c linear_before)
#else
layout(binding = 2, rgba16f) uniform writeonly image2DMS before; // the decode stores it there
#endif
#else
layout(binding = 0) uniform sampler2D source;
#ifdef ENCODE
layout(binding = 1) uniform sampler2D before;
#else
layout(binding = 2, rgba16f) uniform writeonly image2D before;
#endif
#endif
void main() {
#ifdef SOURCE_MS
    vec4 c = texelFetch(source, ivec2(gl_FragCoord.xy), gl_SampleID);
#else
    vec4 c = texelFetch(source, ivec2(gl_FragCoord.xy), 0);
#endif
#ifdef ENCODE
#ifdef SOURCE_MS
    vec4 was = texelFetch(before, ivec2(gl_FragCoord.xy), gl_SampleID);
#else
    vec4 was = texelFetch(before, ivec2(gl_FragCoord.xy), 0);
#endif
    // A channel whose light is still the one decoded from the target (within half a step of the 16-bit light it was
    // stored as; 2^-14: the smallest normal's exponent, the step below it) is the target's own value: the round trip
    // through 16-bit light is not exact (a dark value's light has fewer steps than the value), and repeating it at every
    // session moved what the draws left alone.
    vec3 decoded = blend_decode(was.rgb);
    vec3 half_step = exp2(floor(log2(max(abs(c.rgb), vec3(6.103515625e-05)))) - 11.0);
    bvec3 kept = lessThanEqual(abs(decoded - c.rgb), half_step * 1.01);
    color = vec4(mix(blend_encode(c.rgb), was.rgb, kept), c.a);
#else
#ifdef SOURCE_MS
    imageStore(before, ivec2(gl_FragCoord.xy), gl_SampleID, c);
#else
    imageStore(before, ivec2(gl_FragCoord.xy), c);
#endif
    color = vec4(blend_decode(c.rgb), c.a);
#endif
}
