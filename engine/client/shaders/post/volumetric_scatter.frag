#version 450

// Froxel-assisted depth-aware volumetric light scattering and screen-space god-ray march.

layout(set = 2, binding = 0) uniform sampler2D u_depth_map;
layout(set = 2, binding = 1) uniform sampler2D u_shadow_atlas;
layout(set = 2, binding = 2) uniform sampler2D u_gi_radiance;

layout(set = 3, binding = 0) uniform VolumetricParams {
    vec4 sun_screen_and_density; // xy: sun uv, z: density, w: intensity
    vec4 scatter_params;         // x: anisotropy g, y: step_count, z: decay, w: exposure
    vec4 fog_color_and_gi;       // rgb: fog tint, w: gi bleed weight
} u_params;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_volumetrics;

const float kPi = 3.14159265;

float HenyeyGreenstein(float cos_theta, float g) {
    float g2 = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * cos_theta, 1e-4);
    return (1.0 - g2) / (4.0 * kPi * pow(denom, 1.5));
}

void main() {
    vec2 to_sun = u_params.sun_screen_and_density.xy - v_uv;
    float dist = length(to_sun);
    int steps = clamp(int(u_params.scatter_params.y), 1, 64);
    vec2 delta_uv = to_sun / float(steps);

    float scene_depth = texture(u_depth_map, v_uv).r;
    float g = clamp(u_params.scatter_params.x, -0.9, 0.9);
    float phase = HenyeyGreenstein(clamp(1.0 - dist, -1.0, 1.0), g);

    float weight = 1.0;
    float scatter_accum = 0.0;
    vec2 march_uv = v_uv;
    for (int i = 0; i < steps; ++i) {
        march_uv += delta_uv;
        vec2 clamped_uv = clamp(march_uv, vec2(0.0), vec2(1.0));
        float d = texture(u_depth_map, clamped_uv).r;
        float shadow = texture(u_shadow_atlas, clamped_uv).r;
        float visibility = (d >= scene_depth) ? 1.0 : 0.25;
        scatter_accum += visibility * shadow * weight;
        weight *= u_params.scatter_params.z;
    }

    float norm_scatter = (scatter_accum / float(steps)) * u_params.scatter_params.w;
    float transmittance = 1.0 - exp(-scene_depth * u_params.sun_screen_and_density.z);
    vec3 gi = texture(u_gi_radiance, v_uv).rgb * u_params.fog_color_and_gi.w;
    vec3 color = (u_params.fog_color_and_gi.rgb * (norm_scatter * phase) + gi) *
                 transmittance * u_params.sun_screen_and_density.w;

    out_volumetrics = vec4(color, clamp(transmittance, 0.0, 1.0));
}
