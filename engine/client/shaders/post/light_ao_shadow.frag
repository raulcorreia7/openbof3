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

// Receiver-aware 2x2 C0 gather that rejects corners across depth walls.
vec4 sample_rc_c0_receiver_aware(vec2 sample_uv, float mid_depth) {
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
    for (int k = 0; k < 4; ++k) {
        vec2 cuv = clamp((i0 + offsets[k] + vec2(0.5)) * inv_grid, vec2(0.0), vec2(1.0));
        float c_depth = texture(u_scene_receiver, cuv).r;
        bool compatible = (mid_depth <= 0.0005) || (c_depth <= 0.0005) || (abs(c_depth - mid_depth) < 0.025);
        if (compatible) {
            float w = bweights[k];
            accum += texture(u_rc_c0, cuv) * w;
            w_sum += w;
        }
    }
    if (w_sum > 1e-4) {
        return accum / w_sum;
    }
    return texture(u_rc_c0, sample_uv);
}

// C1+C0 wall-occluded cone steering (exact transport/confidence weight).
vec3 eval_cone_steering(vec4 c0, vec4 c1) {
    float I = luma709(c0.rgb);
    if (I <= 0.00015) {
        return vec3(0.0);
    }
    vec2 M = c1.xy;
    float T = c1.z;
    float m_len = length(M);
    float confidence = smoothstep(0.10, 0.55, m_len / (T + 0.006));
    float transport = smoothstep(0.06, 0.46, 8.0 * I / max(T, 0.00001));
    float day = clamp(u_light.flags_env.y, 0.0, 1.0);
    float localBlend = clamp(u_light.flags_env.z, 0.0, 1.0);
    float weight = 0.85 * (1.0 - day) * (1.0 - localBlend) * confidence * transport *
                   smoothstep(0.00015, 0.0025, I);
    vec2 steer_dir = m_len > 1e-5 ? (-M / m_len) : vec2(0.0);
    return vec3(steer_dir, weight);
}

// 18-tap (6x3) indoor boot contact shadow pool around grounded actors.
float eval_indoor_boot_contact(vec2 sample_uv, float floor_depth, vec2 steer_dir, float steer_weight) {
    vec2 logical_px = max(u_light.scene_info.xy / vec2(320.0, 240.0), vec2(1.0));
    vec2 inv_sz = u_light.scene_info.zw;
    vec2 shift = steer_dir * (steer_weight * 2.5);
    float indoor_contact = 0.0;

    for (int iy = -1; iy <= 1; ++iy) {
        float oy = float(iy) * 3.0 - 2.0;
        for (int ix = 0; ix < 6; ++ix) {
            float ox = (float(ix) - 2.5) * 4.0;
            vec2 tap_uv = sample_uv + (vec2(ox, oy) - shift) * logical_px * inv_sz;
            if (tap_uv.x < 0.0 || tap_uv.x > 1.0 || tap_uv.y < 0.0 || tap_uv.y > 1.0) {
                continue;
            }
            vec4 s_rcv = texture(u_scene_receiver, tap_uv);
            // Grounded actor sample with floor depth continuity check.
            if (s_rcv.a > 0.5 && s_rcv.g > 0.5 && abs(s_rcv.r - floor_depth) < 0.15) {
                vec2 d = vec2(ox / 10.0, oy / 6.0);
                float w = pow(clamp(1.0 - dot(d, d), 0.0, 1.0), 3.0);
                indoor_contact = max(indoor_contact, w);
            }
        }
    }
    return indoor_contact;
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
        vec4 c0 = sample_rc_c0_receiver_aware(uv, mid_depth);
        vec4 c1 = texture(u_rc_c1, uv);
        steer = eval_cone_steering(c0, c1);
        if (actor_mask > 0.5) {
            float irrad = 1.0 + luma709(c0.rgb) * gi_str;
            float actor_gain = clamp(1.0 + 0.35 * (irrad - 1.0), 0.80, 1.18);
            hdr *= actor_gain;
        } else if (mid_depth > 0.0005) {
            hdr += c0.rgb * gi_str;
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
