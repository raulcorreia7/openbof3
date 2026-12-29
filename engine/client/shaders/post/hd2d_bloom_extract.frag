#version 450
layout(set = 2, binding = 0) uniform sampler2D u_hdr_scene;
layout(set = 2, binding = 1) uniform sampler2D u_scene_receiver;
layout(std140, set = 3, binding = 0) uniform BloomExtractUniforms {
    vec4 threshold_texel;
} u_bloom;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_bloom;

void main() {
    vec2 step_uv = u_bloom.threshold_texel.zw * 0.5;
    vec2 uv0 = uv + vec2(-step_uv.x, -step_uv.y);
    vec2 uv1 = uv + vec2( step_uv.x, -step_uv.y);
    vec2 uv2 = uv + vec2(-step_uv.x,  step_uv.y);
    vec2 uv3 = uv + vec2( step_uv.x,  step_uv.y);

    float m0 = 1.0 - step(0.75, texture(u_scene_receiver, uv0).a);
    float m1 = 1.0 - step(0.75, texture(u_scene_receiver, uv1).a);
    float m2 = 1.0 - step(0.75, texture(u_scene_receiver, uv2).a);
    float m3 = 1.0 - step(0.75, texture(u_scene_receiver, uv3).a);

    vec3 hdr = 0.25 * (
        texture(u_hdr_scene, uv0).rgb * m0 +
        texture(u_hdr_scene, uv1).rgb * m1 +
        texture(u_hdr_scene, uv2).rgb * m2 +
        texture(u_hdr_scene, uv3).rgb * m3
    );
    float peak = max(hdr.r, max(hdr.g, hdr.b));
    float threshold = u_bloom.threshold_texel.x;
    float knee = max(u_bloom.threshold_texel.y * threshold, 1e-4);
    float soft = clamp(peak - threshold + knee, 0.0, 2.0 * knee);
    soft = (soft * soft) / (4.0 * knee + 1e-5);
    float weight = max(soft, peak - threshold) / max(peak, 1e-5);
    out_bloom = vec4(hdr * max(weight, 0.0), 1.0);
}
