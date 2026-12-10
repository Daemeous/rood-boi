// The linear session (vk_hw.c): a region of the colour target held as light while semi-transparent draws are blended
// into it by the pipelines' blend state. In: the target's encoded colours (decoded into the scratch image over the
// region). Out: the scratch image's light, encoded back over the region. The alpha is carried as it is.
#extension GL_GOOGLE_include_directive : require
#include "blend_style.glsl"
layout(location = 0) out vec4 color;
#ifdef SOURCE_MS
layout(binding = 0) uniform sampler2DMS source;
#else
layout(binding = 0) uniform sampler2D source;
#endif
void main() {
#ifdef SOURCE_MS
    vec4 c = texelFetch(source, ivec2(gl_FragCoord.xy), gl_SampleID);
#else
    vec4 c = texelFetch(source, ivec2(gl_FragCoord.xy), 0);
#endif
#ifdef ENCODE
    color = vec4(blend_encode(c.rgb), c.a);
#else
    color = vec4(blend_decode(c.rgb), c.a);
#endif
}
