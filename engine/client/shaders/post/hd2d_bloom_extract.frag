#version 450
layout(set = 2, binding = 0) uniform sampler2D u_hdr_scene;
layout(set = 2, binding = 1) uniform sampler2D u_scene_receiver;
layout(std140, set = 3, binding = 0) uniform BloomExtractUniforms {
    vec4 threshold_texel;
} u_bloom;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_bloom;

float bloom_allow_mask(vec2 sample_uv) {
    vec4 rcv = texture(u_scene_receiver, sample_uv);
    uint flags = uint(max(rcv.b, 0.0) + 0.5);
    bool no_bloom_flag = ((flags & 4u) != 0u);
    return (rcv.a > 0.75 || no_bloom_flag) ? 0.0 : 1.0;
}

float luma709(vec3 c) {
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

void main() {
    vec2 step_uv = u_bloom.threshold_texel.zw * 0.5;
    vec2 uv0 = uv + vec2(-step_uv.x, -step_uv.y);
    vec2 uv1 = uv + vec2( step_uv.x, -step_uv.y);
    vec2 uv2 = uv + vec2(-step_uv.x,  step_uv.y);
    vec2 uv3 = uv + vec2( step_uv.x,  step_uv.y);

    float m0 = bloom_allow_mask(uv0);
    float m1 = bloom_allow_mask(uv1);
    float m2 = bloom_allow_mask(uv2);
    float m3 = bloom_allow_mask(uv3);

    vec3 s0 = max(texture(u_hdr_scene, uv0).rgb, vec3(0.0)) * m0;
    vec3 s1 = max(texture(u_hdr_scene, uv1).rgb, vec3(0.0)) * m1;
    vec3 s2 = max(texture(u_hdr_scene, uv2).rgb, vec3(0.0)) * m2;
    vec3 s3 = max(texture(u_hdr_scene, uv3).rgb, vec3(0.0)) * m3;

    // Partial Karis weighting dampens thin high-intensity emitter firefly bloat while preserving broad lights.
    float w0 = m0 / (1.0 + luma709(s0) * 0.35);
    float w1 = m1 / (1.0 + luma709(s1) * 0.35);
    float w2 = m2 / (1.0 + luma709(s2) * 0.35);
    float w3 = m3 / (1.0 + luma709(s3) * 0.35);
    float w_sum = w0 + w1 + w2 + w3;
    float allow_frac = 0.25 * (m0 + m1 + m2 + m3);
    vec3 hdr = (w_sum > 1e-5) ? ((s0 * w0 + s1 * w1 + s2 * w2 + s3 * w3) / w_sum) * allow_frac : vec3(0.0);

    float peak = max(hdr.r, max(hdr.g, hdr.b));
    float min_c = min(hdr.r, min(hdr.g, hdr.b));
    float chroma_ratio = (peak - min_c) / max(peak, 1e-4);
    float chroma_focus = smoothstep(0.62, 0.94, chroma_ratio);

    float threshold = u_bloom.threshold_texel.x;
    float knee = max(u_bloom.threshold_texel.y * threshold * mix(1.0, 0.78, chroma_focus), 1e-4);
    float soft = clamp(peak - threshold + knee, 0.0, 2.0 * knee);
    soft = (soft * soft) / (4.0 * knee + 1e-5);
    float weight = max(soft, peak - threshold) / max(peak, 1e-5);
    float beam_restraint = mix(1.0, 0.84, chroma_focus * smoothstep(threshold, threshold + 0.85, peak));
    out_bloom = vec4(hdr * max(weight, 0.0) * beam_restraint, 1.0);
}
