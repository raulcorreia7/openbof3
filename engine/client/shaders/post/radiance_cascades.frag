#version 450

// 5-level Radiance Cascades GI screen-space solve and far-to-near cascade merge shader.

layout(set = 2, binding = 0) uniform sampler2D u_emissive_map;
layout(set = 2, binding = 1) uniform sampler2D u_depth_map;
layout(set = 2, binding = 2) uniform sampler2D u_coarse_cascade;

layout(set = 3, binding = 0) uniform RadianceCascadeParams {
    vec4 cascade_info; // x: level [0..4], y: total_levels, z: ray_length_uv, w: ray_steps
    vec4 merge_params; // x: coarse_weight, y: emissive_gain, z: inv_width, w: inv_height
} u_params;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_radiance;

const int kDirCount = 8;
const float kTwoPi = 6.2831853;
const float kDepthFalloff = 24.0;

vec4 TraceInterval(vec2 origin_uv, float origin_depth, vec2 dir, float step_uv, int steps) {
    vec3 accum = vec3(0.0);
    float transmittance = 1.0;
    for (int i = 1; i <= steps; ++i) {
        vec2 sample_uv = origin_uv + dir * (step_uv * float(i));
        if (sample_uv.x < 0.0 || sample_uv.x > 1.0 || sample_uv.y < 0.0 || sample_uv.y > 1.0) {
            transmittance = 0.0;
            break;
        }
        float d = texture(u_depth_map, sample_uv).r;
        float depth_weight = exp(-abs(d - origin_depth) * kDepthFalloff);
        vec3 em = texture(u_emissive_map, sample_uv).rgb * u_params.merge_params.y;
        accum += em * depth_weight * transmittance;
        if (d < origin_depth - 0.002) {
            transmittance *= 0.25;
        }
    }
    return vec4(accum / max(float(steps), 1.0), transmittance);
}

void main() {
    float center_depth = texture(u_depth_map, v_uv).r;
    float level = u_params.cascade_info.x;
    float total_levels = max(u_params.cascade_info.y, 1.0);
    int steps = max(int(u_params.cascade_info.w), 1);
    float step_uv = u_params.cascade_info.z * exp2(level) / float(steps);
    float angle_offset = level * 0.3926991;

    vec3 near_rad = vec3(0.0);
    float near_trans = 0.0;
    for (int d = 0; d < kDirCount; ++d) {
        float angle = angle_offset + (float(d) / float(kDirCount)) * kTwoPi;
        vec2 dir = vec2(cos(angle), sin(angle));
        vec4 traced = TraceInterval(v_uv, center_depth, dir, step_uv, steps);
        near_rad += traced.rgb;
        near_trans += traced.a;
    }
    near_rad /= float(kDirCount);
    near_trans /= float(kDirCount);

    vec3 result = near_rad;
    if (level + 1.0 < total_levels) {
        vec3 coarse = texture(u_coarse_cascade, v_uv).rgb;
        result += coarse * near_trans * u_params.merge_params.x;
    }
    out_radiance = vec4(result, 1.0);
}
