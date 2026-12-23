#version 450

// Hi-Z screen-space reflections ray march with thickness test, edge fade, and GTAO/Bloom/CMAA2 combine hook.

layout(set = 2, binding = 0) uniform sampler2D u_hdr_color;
layout(set = 2, binding = 1) uniform sampler2D u_hiz_depth;
layout(set = 2, binding = 2) uniform sampler2D u_gtao_map;
layout(set = 2, binding = 3) uniform sampler2D u_bloom_map;

layout(set = 3, binding = 0) uniform SsrHizParams {
    vec4 march_params;   // x: max_steps, y: step_uv, z: thickness, w: ssr_strength
    vec4 combine_params; // x: gtao_strength, y: bloom_strength, z: inv_width, w: inv_height
} u_params;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

vec3 EstimateNormal(vec2 uv, vec2 texel) {
    float d_l = texture(u_hiz_depth, uv - vec2(texel.x, 0.0)).r;
    float d_r = texture(u_hiz_depth, uv + vec2(texel.x, 0.0)).r;
    float d_d = texture(u_hiz_depth, uv - vec2(0.0, texel.y)).r;
    float d_u = texture(u_hiz_depth, uv + vec2(0.0, texel.y)).r;
    return normalize(vec3(d_l - d_r, d_d - d_u, 2.0 * max(texel.x, texel.y)));
}

void main() {
    vec2 texel = u_params.combine_params.zw;
    vec3 base = texture(u_hdr_color, v_uv).rgb;
    float depth = texture(u_hiz_depth, v_uv).r;
    vec3 normal = EstimateNormal(v_uv, texel);
    vec2 refl_dir = normalize(normal.xy + vec2(0.0, 1e-4));

    int max_steps = clamp(int(u_params.march_params.x), 1, 64);
    float step_uv = u_params.march_params.y;
    float thickness = max(u_params.march_params.z, 1e-4);

    vec3 refl_color = vec3(0.0);
    float hit_weight = 0.0;
    vec2 march_uv = v_uv;
    for (int i = 1; i <= max_steps; ++i) {
        march_uv += refl_dir * step_uv;
        if (march_uv.x < 0.0 || march_uv.x > 1.0 || march_uv.y < 0.0 || march_uv.y > 1.0) {
            break;
        }
        float lod = floor(log2(max(float(i), 1.0)));
        float sample_depth = textureLod(u_hiz_depth, march_uv, lod).r;
        float diff = sample_depth - depth;
        if (diff > 0.0 && diff < thickness) {
            vec2 edge = smoothstep(vec2(0.0), vec2(0.1), march_uv) *
                        smoothstep(vec2(0.0), vec2(0.1), vec2(1.0) - march_uv);
            hit_weight = edge.x * edge.y * (1.0 - float(i) / float(max_steps));
            refl_color = texture(u_hdr_color, march_uv).rgb;
            break;
        }
    }

    float gtao = mix(1.0, texture(u_gtao_map, v_uv).r, u_params.combine_params.x);
    vec3 bloom = texture(u_bloom_map, v_uv).rgb * u_params.combine_params.y;
    vec3 shaded = base * gtao + refl_color * hit_weight * u_params.march_params.w + bloom;
    out_color = vec4(shaded, 1.0);
}
