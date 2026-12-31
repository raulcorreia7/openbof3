#version 450
layout(set = 2, binding = 0) uniform sampler2D u_bloom_src;
layout(set = 2, binding = 1) uniform sampler2D u_bloom_base;
layout(std140, set = 3, binding = 0) uniform BloomBlurUniforms {
    vec4 step_scatter; // xy = texel step, z = scatter [0..1], w < 0 downsample, 0 separable blur, > 0 upsample weight
} u_blur;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_bloom;

// Reflect the kernel across the edge so a bright border does not repeat for every outside tap.
vec4 bloom_tap(vec2 coord) {
    return texture(u_bloom_src, 1.0 - abs(mod(coord, 2.0) - 1.0));
}

void main() {
    float blend_w = clamp(u_blur.step_scatter.w, 0.0, 1.0);
    float radius = mix(0.75, 1.25, clamp(u_blur.step_scatter.z, 0.0, 1.0));
    if (u_blur.step_scatter.w < 0.0) {
        // Four bilinear corners surround the source footprint at the next coarser scale.
        vec2 d = u_blur.step_scatter.xy;
        vec3 ring = bloom_tap(uv - d).rgb + bloom_tap(uv + d).rgb +
                    bloom_tap(uv + vec2(d.x, -d.y)).rgb + bloom_tap(uv + vec2(-d.x, d.y)).rgb;
        out_bloom = vec4(0.5 * bloom_tap(uv).rgb + 0.125 * ring, 1.0);
        return;
    }
    if (blend_w > 0.001) {
        // Energy-conserving 4-tap bilinear tent upsample blended with finer mip (sum of weights == 1.0).
        vec2 d = u_blur.step_scatter.xy * radius;
        vec3 up = 0.25 * (bloom_tap(uv + vec2(-d.x, -d.y)).rgb +
                          bloom_tap(uv + vec2( d.x, -d.y)).rgb +
                          bloom_tap(uv + vec2(-d.x,  d.y)).rgb +
                          bloom_tap(uv + vec2( d.x,  d.y)).rgb);
        vec3 base = texture(u_bloom_base, uv).rgb;
        out_bloom = vec4(mix(base, up, blend_w), 1.0);
        return;
    }

    // Energy-conserving 9-tap (5 bilinear fetch) separable Gaussian blur (w0 + 2*w1 + 2*w2 == 1.0).
    const float kW0 = 0.227027027;
    const float kW1 = 0.316216216;
    const float kW2 = 0.070270270;
    const float kOff1 = 1.384615385;
    const float kOff2 = 3.230769231;

    vec2 step_uv = u_blur.step_scatter.xy * radius;
    vec3 acc = bloom_tap(uv).rgb * kW0;
    acc += (bloom_tap(uv + step_uv * kOff1).rgb + bloom_tap(uv - step_uv * kOff1).rgb) * kW1;
    acc += (bloom_tap(uv + step_uv * kOff2).rgb + bloom_tap(uv - step_uv * kOff2).rgb) * kW2;
    out_bloom = vec4(acc, 1.0);
}
