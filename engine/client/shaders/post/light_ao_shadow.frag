#version 450
layout(set = 2, binding = 0) uniform sampler2D u_hdr_scene;
layout(set = 2, binding = 1) uniform sampler2D u_scene_receiver;
layout(set = 2, binding = 2) uniform sampler2D u_rc_c0;
layout(set = 2, binding = 3) uniform sampler2D u_rc_c1;
layout(std140, set = 3, binding = 0) uniform LightAoUniforms {
    vec4 scene_info;    // xy = scene size, zw = inv scene size
    vec4 rc_grid_info;  // xy = rc grid size, zw = inv rc grid size
    vec4 strengths;     // x = gi_strength, y = ao_strength, z = shadow_strength, w = contact_strength
    vec4 flags_env;     // x = light_flags, y = day_factor, z = local_blend, w = rc_enabled
    vec4 shadow_params; // xy = sun_cast_dir_2d, z = shadow_strength_scale, w = base_light_scale
} u_light;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_lit;

float luma709(vec3 c) {
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

// Fused receiver-aware 2x2 C0 gather: rejects corners across depth walls and reports non-black signal.
vec4 sample_rc_c0_receiver_aware(vec2 sample_uv, float mid_depth, out bool any_signal) {
    vec2 grid_sz = max(u_light.rc_grid_info.xy, vec2(1.0));
    vec2 inv_grid = u_light.rc_grid_info.zw;
    vec2 gp = sample_uv * grid_sz - vec2(0.5);
    vec2 i0 = floor(gp);
    vec2 f = clamp(gp - i0, vec2(0.0), vec2(1.0));

    vec2 offsets[4] = vec2[4](vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0), vec2(1.0, 1.0));
    float bweights[4] = float[4](
        (1.0 - f.x) * (1.0 - f.y),
        f.x * (1.0 - f.y),
        (1.0 - f.x) * f.y,
        f.x * f.y
    );

    vec4 accum = vec4(0.0);
    float w_sum = 0.0;
    float max_luma = 0.0;
    for (int k = 0; k < 4; ++k) {
        vec2 cuv = clamp((i0 + offsets[k] + vec2(0.5)) * inv_grid, vec2(0.0), vec2(1.0));
        vec4 c0_tap = texture(u_rc_c0, cuv);
        max_luma = max(max_luma, max(c0_tap.r, max(c0_tap.g, c0_tap.b)));
        if (max(c0_tap.r, max(c0_tap.g, c0_tap.b)) <= 1e-5) {
            continue;
        }
        float c_depth = texture(u_scene_receiver, cuv).r;
        bool compatible = (mid_depth <= 0.0005) || (c_depth <= 0.0005) || (abs(c_depth - mid_depth) < 0.020);
        if (compatible) {
            float w = bweights[k];
            accum += c0_tap * w;
            w_sum += w;
        }
    }
    any_signal = (max_luma > 1e-5);
    if (!any_signal) {
        return vec4(0.0);
    }
    if (w_sum > 1e-4) {
        return accum / w_sum;
    }
    return vec4(0.0);
}

// C1+C0 wall-occluded cone steering with near-wall rejection against opposing lamps behind close walls.
vec3 eval_cone_steering(vec2 sample_uv, float mid_depth, vec4 c0, vec4 c1) {
    float I = luma709(c0.rgb);
    if (I <= 0.00015) {
        return vec3(0.0);
    }
    vec2 M = c1.xy;
    float T = c1.z;
    float m_len = length(M);
    vec2 steer_dir = m_len > 1e-5 ? (-M / m_len) : vec2(0.0);
    // Reject opposing lamp steering when a close depth wall sits immediately toward the light source.
    if (mid_depth > 0.0005 && m_len > 1e-5) {
        vec2 light_dir = -steer_dir;
        vec2 wall_uv = clamp(sample_uv + light_dir * 4.0 * u_light.scene_info.zw, vec2(0.0), vec2(1.0));
        vec4 wall_rcv = texture(u_scene_receiver, wall_uv);
        if (wall_rcv.r > 0.0005 && wall_rcv.a < 0.5 && wall_rcv.r < mid_depth - 0.020) {
            return vec3(0.0);
        }
    }
    float confidence = smoothstep(0.10, 0.55, m_len / (T + 0.006));
    float transport = smoothstep(0.06, 0.46, 8.0 * I / max(T, 0.00001));
    float day = clamp(u_light.flags_env.y, 0.0, 1.0);
    float localBlend = clamp(u_light.flags_env.z, 0.0, 1.0);
    float weight = 0.85 * (1.0 - day) * (1.0 - localBlend) * confidence * transport *
                   smoothstep(0.00015, 0.0025, I);
    return vec3(steer_dir, weight);
}

// Smooth circular continuous radial Gaussian boot contact shadow kernel (zero squariness or 1-px jitter).
float eval_indoor_boot_contact(vec2 sample_uv, float floor_depth, vec2 steer_dir, float steer_weight) {
    vec2 logical_px = max(u_light.scene_info.xy / vec2(320.0, 240.0), vec2(1.0));
    vec2 inv_sz = u_light.scene_info.zw;
    vec2 shift = steer_dir * (steer_weight * 2.5);
    const vec2 kRadii = vec2(9.0, 5.5);
    const float kBiasY = -2.5;

    float weighted_hit = 0.0;
    float weight_total = 0.0;

    // Center tap + 6 inner ring taps + 10 outer ring taps on smooth elliptical rings.
    const vec2 kTaps[17] = vec2[17](
        vec2(0.0, 0.0),
        vec2(0.45, 0.0), vec2(0.225, 0.39), vec2(-0.225, 0.39),
        vec2(-0.45, 0.0), vec2(-0.225, -0.39), vec2(0.225, -0.39),
        vec2(0.88, 0.0), vec2(0.712, 0.517), vec2(0.272, 0.837),
        vec2(-0.272, 0.837), vec2(-0.712, 0.517), vec2(-0.88, 0.0),
        vec2(-0.712, -0.517), vec2(-0.272, -0.837), vec2(0.272, -0.837), vec2(0.712, -0.517)
    );

    for (int k = 0; k < 17; ++k) {
        vec2 unit_p = kTaps[k];
        vec2 offset_px = vec2(unit_p.x * kRadii.x, unit_p.y * kRadii.y + kBiasY) - shift;
        vec2 tap_uv = sample_uv + offset_px * logical_px * inv_sz;
        float g = exp(-dot(unit_p, unit_p) * 2.4);
        weight_total += g;
        if (tap_uv.x < 0.0 || tap_uv.x > 1.0 || tap_uv.y < 0.0 || tap_uv.y > 1.0) {
            continue;
        }
        vec4 s_rcv = texture(u_scene_receiver, tap_uv);
        if (s_rcv.a > 0.5 && s_rcv.g > 0.5 && abs(s_rcv.r - floor_depth) < 0.15) {
            weighted_hit += g;
        }
    }
    float coverage = weighted_hit / max(weight_total, 1e-4);
    return clamp(1.0 - exp(-coverage * 5.5), 0.0, 1.0);
}

// 4-axis horizon ambient occlusion with slope & cross-floor rejection.
float eval_horizon_ao(vec2 sample_uv, float mid_depth) {
    vec2 inv_sz = u_light.scene_info.zw;
    vec2 dirs[4] = vec2[4](vec2(1.0, 0.0), vec2(-1.0, 0.0), vec2(0.0, 1.0), vec2(0.0, -1.0));
    float occ = 0.0;
    for (int a = 0; a < 4; ++a) {
        float max_h = 0.0;
        for (int r = 1; r <= 2; ++r) {
            float radius_px = float(r) * 2.5;
            vec2 tap_uv = clamp(sample_uv + dirs[a] * radius_px * inv_sz, vec2(0.0), vec2(1.0));
            vec4 n_rcv = texture(u_scene_receiver, tap_uv);
            if (n_rcv.r > 0.0005 && n_rcv.a < 0.5) {
                float dz = mid_depth - n_rcv.r;
                // Reject flat floor noise (< 0.0015) and unrelated foreground jumps (> 0.08).
                if (dz > 0.0015 && dz < 0.08) {
                    float slope = clamp(dz * 28.0 / float(r), 0.0, 1.0);
                    max_h = max(max_h, slope);
                }
            }
        }
        occ += max_h;
    }
    return occ * 0.25;
}

void main() {
    vec4 base_hdr = texture(u_hdr_scene, uv);
    vec3 hdr = max(base_hdr.rgb, vec3(0.0));
    vec4 rcv = texture(u_scene_receiver, uv);
    float mid_depth = rcv.r;
    float actor_mask = rcv.a;

    float gi_str = u_light.strengths.x;
    float ao_str = u_light.strengths.y;
    float shadow_str = u_light.strengths.z;
    float contact_str = u_light.strengths.w;
    bool rc_enabled = (u_light.flags_env.w > 0.5);
    uint light_flags = uint(u_light.flags_env.x + 0.5);
    bool modern_shadows = ((light_flags & 2u) != 0u);

    vec3 steer = vec3(0.0);
    if (rc_enabled && gi_str > 0.001) {
        bool any_rc_signal = false;
        vec4 c0 = sample_rc_c0_receiver_aware(uv, mid_depth, any_rc_signal);
        if (any_rc_signal) {
            vec4 c1 = texture(u_rc_c1, uv);
            steer = eval_cone_steering(uv, mid_depth, c0, c1);
            if (actor_mask > 0.5) {
                float irrad = 1.0 + luma709(c0.rgb) * gi_str;
                float actor_gain = clamp(1.0 + 0.35 * (irrad - 1.0), 0.80, 1.18);
                hdr *= actor_gain;
            } else if (mid_depth > 0.0005) {
                hdr += c0.rgb * gi_str;
            }
        }
    }

    if (actor_mask < 0.5 && mid_depth > 0.0005) {
        float shadow_darken = 0.0;
        if (modern_shadows || contact_str > 0.001) {
            float indoor_contact = eval_indoor_boot_contact(uv, mid_depth, steer.xy, steer.z);
            float contact_scale = max(shadow_str, contact_str) * max(u_light.shadow_params.z, 0.0);
            shadow_darken = max(shadow_darken, 0.42 * indoor_contact * contact_scale);
        }
        if (shadow_darken > 0.001) {
            hdr *= (1.0 - clamp(shadow_darken, 0.0, 0.65));
        }
        if (ao_str > 0.001) {
            float ao = eval_horizon_ao(uv, mid_depth);
            hdr *= (1.0 - clamp(ao * ao_str * 0.45, 0.0, 0.55));
        }
    }

    out_lit = vec4(hdr, base_hdr.a);
}
