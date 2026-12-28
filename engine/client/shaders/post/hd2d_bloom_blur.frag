#version 450
layout(set = 2, binding = 0) uniform sampler2D u_bloom_src;
layout(std140, set = 3, binding = 0) uniform BloomBlurUniforms {
    vec4 step_scatter;
} u_blur;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_bloom;

void main() {
    const float kCenterWeight = 0.22702703;
    const float kSideWeight = 0.38648649;
    const float kBilinearOffset = 1.18181818;
    vec2 d = u_blur.step_scatter.xy * kBilinearOffset;
    vec3 acc = texture(u_bloom_src, uv).rgb * kCenterWeight;
    acc += (texture(u_bloom_src, uv + d).rgb + texture(u_bloom_src, uv - d).rgb) * kSideWeight;
    out_bloom = vec4(acc * mix(1.0, 1.15, clamp(u_blur.step_scatter.z, 0.0, 1.0)), 1.0);
}
