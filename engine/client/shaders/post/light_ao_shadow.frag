#version 450
#include "common/color.glsl"
layout(set = 2, binding = 0) uniform sampler2D u_hdr_scene;
layout(set = 2, binding = 1) uniform sampler2D u_scene_receiver;
layout(set = 2, binding = 2) uniform sampler2D u_rc_c0;
layout(set = 2, binding = 3) uniform sampler2D u_rc_c1;
layout(set = 2, binding = 4) uniform sampler2D u_shadow_mask;
layout(set = 2, binding = 5) uniform sampler2D u_shadow_atlas;
layout(set = 2, binding = 6) uniform sampler2D u_scene_depth;
layout(std140, set = 3, binding = 0) uniform LightAoUniforms {
    vec4 scene_info;         // xy = scene size, zw = inv scene size
    vec4 rc_grid_info;       // xy = rc grid size, zw = inv rc grid size
    vec4 strengths;          // x = gi_strength, y = ao_strength, z = shadow_strength, w = contact_strength
    vec4 flags_env;          // x = light_flags, y = day_factor, z = local_blend, w = rc_enabled
    vec4 shadow_params;      // xy = sun_cast_dir_2d, z = shadow_strength_scale, w = base_light_scale
    vec4 occlusion_reveal;   // x = mode (0..7), y = wall_opacity, z = rim_intensity, w = edge_softness
    vec4 battle_occlusion;   // x = is_battle, y = focus_side (0/1/2), z = focus_u, w = focus_v
    vec4 water_cloud_params; // x = anim_time, y = water_strength, z = overcast_cloud, w = wetness
    vec4 continuity_params;  // x = ambient_scale, y = shadow_opacity, z = water_intensity, w = grade_strength
    vec4 world_cam_anchor;   // xy = camera target XZ, zw = world span XY (0 when 2D)
    vec4 world_cam_basis;    // xy = right XZ (unit), zw = forward XZ (unit)
    vec4 depth_params;       // x = near_plane, y = far_plane, z = has_world_cam (0/1), w = cast mask and legacy contact bits
    vec4 cam_eye_fx;         // xyz = world camera eye, w = focal_x
    vec4 cam_right_fy;       // xyz = world camera right, w = focal_y
    vec4 cam_up_near;        // xyz = world camera up, w = near_plane
    vec4 cam_fwd_far;        // xyz = world camera forward, w = far_plane
    vec4 palette_balance;
} u_light;
struct ShadowCascadeParam {
    vec4 light_vp_row0;
    vec4 light_vp_row1;
    vec4 light_vp_row2;
    vec4 light_vp_row3;
    vec4 split_depths_and_texel; // x=near, y=far, z=texelWorldSize, w=blendMargin
    vec4 bias_and_pcf;           // x=normalOffsetBias, y=slopeDepthBias, z=constantDepthBias, w=pcfRadiusTexels
    vec4 atlas_rect;             // xy=atlasUvOffset, zw=atlasUvScale
};
layout(std140, set = 3, binding = 1) uniform ShadowCascadeHostUniforms {
    ShadowCascadeParam cascades[4];
    vec4 light_dir_and_count; // xyz=normalized dir toward directional light, w=active cascade count [0..4]
    vec4 shadow_params;       // x=shadowStrength, y=invShadowMapResolution, z=alphaCutout, w=uintBitsToFloat(flags)
} u_shadow;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_lit;

vec4 sample_radiance(vec2 pos, vec4 receiver) {
    bool palette_blend = (uint(u_light.flags_env.x + 0.5) & 16u) != 0u;
    vec4 color = texture(u_hdr_scene, pos);
    return vec4(scene_radiance(color.rgb, receiver, palette_blend, u_light.palette_balance.rgb), color.a);
}

float luma709(vec3 c) {
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

float bayer4x4(vec2 frag_px) {
    ivec2 p = ivec2(mod(floor(frag_px), 4.0));
    const float kMat[16] = float[16](
        0.0 / 16.0,  8.0 / 16.0,  2.0 / 16.0, 10.0 / 16.0,
       12.0 / 16.0,  4.0 / 16.0, 14.0 / 16.0,  6.0 / 16.0,
        3.0 / 16.0, 11.0 / 16.0,  1.0 / 16.0,  9.0 / 16.0,
       15.0 / 16.0,  7.0 / 16.0, 13.0 / 16.0,  5.0 / 16.0
    );
    return kMat[p.y * 4 + p.x];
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
        float c_depth = texture(u_scene_receiver, cuv).r;
        bool compatible = mid_depth > 0.0005 && c_depth > 0.0005 && abs(c_depth - mid_depth) < 0.016;
        if (compatible) {
            // Include compatible dark taps in the denominator to avoid bright seams.
            max_luma = max(max_luma, max(c0_tap.r, max(c0_tap.g, c0_tap.b)));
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

float linearize_view_depth(float hw_depth) {
    float near_p = max(u_light.depth_params.x, 0.05);
    float far_p = max(u_light.depth_params.y, near_p + 1.0);
    float denom = max(far_p - clamp(hw_depth, 0.0, 1.0) * (far_p - near_p), 1e-4);
    return (near_p * far_p) / denom;
}

bool boot_depths_compatible(float actor_depth, float floor_depth) {
    if (u_light.depth_params.z > 0.5) {
        float z_actor = linearize_view_depth(actor_depth);
        float z_floor = linearize_view_depth(floor_depth);
        float tol = max(1.35, z_floor * 0.10);
        return abs(z_actor - z_floor) < tol;
    }
    return abs(actor_depth - floor_depth) < 0.12;
}

// Smooth circular continuous radial Gaussian boot contact shadow kernel restricted to grounded foot-planes.
float eval_indoor_boot_contact(vec2 sample_uv, float floor_depth, vec2 steer_dir, float steer_weight) {
    // Uniform vertical logical scale prevents horizontal shadow stretching on 16:9 / 21:9 widescreen.
    float logical_scale = max(u_light.scene_info.y / 240.0, 1.0);
    vec2 inv_sz = u_light.scene_info.zw;
    vec2 shift = steer_dir * (steer_weight * 3.0);
    const vec2 kRadii = vec2(9.0, 5.5);
    const float kBiasY = -3.0;
    float foot_probe_dy = 5.0 * logical_scale * inv_sz.y;

    float weighted_hit = 0.0;
    float weight_total = 0.0;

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
        vec2 tap_uv = sample_uv + offset_px * logical_scale * inv_sz;
        float g = exp(-dot(unit_p, unit_p) * 2.4);
        weight_total += g;
        if (tap_uv.x < 0.0 || tap_uv.x > 1.0 || tap_uv.y < 0.0 || tap_uv.y > 1.0) {
            continue;
        }
        vec4 s_rcv = texture(u_scene_receiver, tap_uv);
        if (s_rcv.a > 0.5 && s_rcv.g > 0.05 && boot_depths_compatible(s_rcv.r, floor_depth)) {
            // Confirm this actor texel sits on the grounded lower boot edge (not an elevated head/wing/weapon).
            vec2 below_uv = vec2(tap_uv.x, min(tap_uv.y + foot_probe_dy, 1.0));
            vec4 below_rcv = texture(u_scene_receiver, below_uv);
            if (below_rcv.a < 0.5) {
                weighted_hit += g * s_rcv.g;
            }
        }
    }
    float coverage = weighted_hit / max(weight_total, 1e-4);
    return clamp(1.0 - exp(-coverage * 5.2), 0.0, 1.0);
}

// Receiver-buffer directional silhouette shadow projection for characters, enemies, and tall/wide
// bosses (both indoor and outdoor) using depth-compatible grounded caster traces.
float eval_receiver_directional_cast(vec2 sample_uv, float floor_depth, vec2 cast_dir, float day_factor) {
    float logical_scale = max(u_light.scene_info.y / 240.0, 1.0);
    vec2 inv_sz = u_light.scene_info.zw;
    float dir_len = length(cast_dir);
    vec2 dir = dir_len > 0.02 ? (cast_dir / dir_len) : vec2(0.72, 0.46);
    float shadow_reach = mix(42.0, 74.0, day_factor);
    vec2 ray_axis = vec2(dir.x * 0.72, 0.82 + max(dir.y, 0.0) * 0.45);

    float accum = 0.0;
    float max_hit = 0.0;
    for (int i = 0; i < 10; ++i) {
        float u = (float(i) + 0.5) * 0.10;
        float dist_px = shadow_reach * (u * u * 0.48 + u * 0.52);
        vec2 tap_uv = sample_uv - ray_axis * (dist_px * logical_scale) * inv_sz;
        if (tap_uv.x < 0.0 || tap_uv.x > 1.0 || tap_uv.y < 0.0 || tap_uv.y > 1.0) {
            break;
        }
        vec4 s_rcv = texture(u_scene_receiver, tap_uv);
        if (s_rcv.a > 0.5 && s_rcv.g > 0.05 && boot_depths_compatible(s_rcv.r, floor_depth)) {
            // Confirm continuous floor between receiver and caster to avoid projecting across ledges.
            vec2 mid_uv = mix(sample_uv, tap_uv, 0.5);
            vec4 mid_rcv = texture(u_scene_receiver, mid_uv);
            bool floor_ok = (mid_rcv.a > 0.5) || (mid_rcv.r <= 0.0005) ||
                            boot_depths_compatible(mid_rcv.r, floor_depth);
            if (floor_ok) {
                float falloff = (1.0 - smoothstep(10.0, shadow_reach, dist_px)) * s_rcv.g;
                accum += falloff * 0.34;
                max_hit = max(max_hit, falloff);
                if (accum >= 1.0) {
                    break;
                }
            }
        }
    }
    return clamp(max(max_hit * 0.82, min(accum, 1.0)), 0.0, 1.0);
}

// 6-direction (3 azimuths x 2 opposing directions x 3 steps) GTAO-style horizon ambient occlusion
// with view-space depth linearization and thin-occluder attenuation.
float eval_horizon_ao(vec2 sample_uv, float mid_depth) {
    vec2 inv_sz = u_light.scene_info.zw;
    const vec2 kDirs[6] = vec2[6](
        vec2(1.0, 0.0), vec2(-1.0, 0.0),
        vec2(0.5, 0.8660254), vec2(-0.5, -0.8660254),
        vec2(-0.5, 0.8660254), vec2(0.5, -0.8660254)
    );
    bool use_linear = (u_light.depth_params.z > 0.5);
    float z_mid = use_linear ? linearize_view_depth(mid_depth) : mid_depth;
    float occ = 0.0;
    for (int a = 0; a < 6; ++a) {
        float max_h = 0.0;
        for (int r = 1; r <= 3; ++r) {
            float radius_px = float(r) * 2.25;
            vec2 tap_uv = clamp(sample_uv + kDirs[a] * radius_px * inv_sz, vec2(0.0), vec2(1.0));
            vec4 n_rcv = texture(u_scene_receiver, tap_uv);
            if (n_rcv.r > 0.0005 && n_rcv.a < 0.5) {
                if (use_linear) {
                    float dz_view = z_mid - linearize_view_depth(n_rcv.r);
                    float max_step = max(1.8, z_mid * 0.14);
                    if (dz_view > 0.05 && dz_view < max_step) {
                        float thin_falloff = 1.0 - smoothstep(max_step * 0.55, max_step, dz_view);
                        float slope = clamp((dz_view / max(z_mid * 0.06, 0.25)) / float(r), 0.0, 1.0);
                        max_h = max(max_h, slope * thin_falloff);
                    }
                } else {
                    float dz = mid_depth - n_rcv.r;
                    if (dz > 0.0015 && dz < 0.08) {
                        float thin_falloff = 1.0 - smoothstep(0.045, 0.08, dz);
                        float slope = clamp(dz * 28.0 / float(r), 0.0, 1.0);
                        max_h = max(max_h, slope * thin_falloff);
                    }
                }
            }
        }
        occ += max_h;
    }
    return occ / 6.0;
}

// Smart Occlusion Reveal across all 8 modes (0=Off, 1=BacklitRim, 2=DitheredStipple, 3=SoftCutaway,
// 4=FresnelGlass, 5=CrystalEcho, 6=InkSilhouette, 7=Contour) with side-separated battle occlusion.
vec3 eval_occlusion_reveal(vec2 sample_uv, vec3 wall_hdr, vec4 rcv) {
    int mode = int(u_light.occlusion_reveal.x + 0.5);
    float rim_int = clamp(u_light.occlusion_reveal.z, 0.0, 1.0);
    if (mode <= 0 || rim_int <= 0.001) {
        return wall_hdr;
    }
    float wall_opacity = clamp(u_light.occlusion_reveal.y, 0.35, 1.0);
    float softness = clamp(u_light.occlusion_reveal.w, 0.0, 1.0);
    uint rcv_flags = uint(max(rcv.b, 0.0) + 0.5);
    bool flagged_occluder = ((rcv_flags & 1u) != 0u);
    float wall_depth = rcv.r;
    if (rcv.a > 0.5 || wall_depth <= 0.0005) {
        return wall_hdr;
    }

    bool is_battle = (u_light.battle_occlusion.x > 0.5);
    uint wall_side = ((rcv_flags & 8u) != 0u) ? 1u : (((rcv_flags & 16u) != 0u) ? 2u : 0u);

    // 8-direction two-ring probe detecting occluded actor pixels deeper than this occluder.
    const vec2 kDirs[8] = vec2[8](
        vec2(1.0, 0.0), vec2(0.7071, 0.7071), vec2(0.0, 1.0), vec2(-0.7071, 0.7071),
        vec2(-1.0, 0.0), vec2(-0.7071, -0.7071), vec2(0.0, -1.0), vec2(0.7071, -0.7071)
    );
    vec2 inv_sz = u_light.scene_info.zw;
    float probe_scale = mix(4.0, 12.0, softness);
    float near_hit = 0.0;
    float far_hit = 0.0;
    vec3 actor_col_acc = vec3(0.0);
    float actor_col_w = 0.0;
    float side_a_hits = 0.0;
    float side_b_hits = 0.0;

    for (int k = 0; k < 8; ++k) {
        for (int ring = 1; ring <= 2; ++ring) {
            float rad = probe_scale * float(ring);
            vec2 tap_uv = clamp(sample_uv + kDirs[k] * rad * inv_sz, vec2(0.0), vec2(1.0));
            vec4 t_rcv = texture(u_scene_receiver, tap_uv);
            if (t_rcv.a > 0.5 && t_rcv.r > wall_depth + 0.002) {
                uint t_flags = uint(max(t_rcv.b, 0.0) + 0.5);
                uint t_side = ((t_flags & 8u) != 0u) ? 1u : (((t_flags & 16u) != 0u) ? 2u : 0u);
                // Side-separated battle occlusion: ignore cross-side occluder bleed.
                if (is_battle && wall_side != 0u && t_side != 0u && wall_side != t_side) {
                    continue;
                }
                float w = (ring == 1) ? 1.0 : 0.6;
                if (ring == 1) near_hit += 0.125;
                else far_hit += 0.125;
                actor_col_acc += sample_radiance(tap_uv, t_rcv).rgb * w;
                actor_col_w += w;
                if (t_side == 1u) side_a_hits += w;
                else if (t_side == 2u) side_b_hits += w;
            }
        }
    }

    // Focus proxy for actors completely behind a flagged ENGINE_DRAW_META_FLAG_OCCLUDER wall.
    float focus_mask = 0.0;
    if (flagged_occluder && u_light.battle_occlusion.z >= 0.0 && u_light.battle_occlusion.w >= 0.0) {
        vec2 focus_uv = u_light.battle_occlusion.zw;
        float aspect = u_light.scene_info.x / max(u_light.scene_info.y, 1.0);
        vec2 d = vec2((sample_uv.x - focus_uv.x) * aspect, sample_uv.y - focus_uv.y);
        float focus_rad = mix(0.055, 0.105, softness);
        focus_mask = 1.0 - smoothstep(focus_rad * 0.35, focus_rad, length(d));
    }

    float neighbor_mask = clamp(near_hit * 1.45 + far_hit * 0.75, 0.0, 1.0);
    float reveal_mask = flagged_occluder ? max(neighbor_mask, focus_mask) : neighbor_mask;
    if (reveal_mask <= 0.005) {
        return wall_hdr;
    }

    vec3 actor_hint = (actor_col_w > 0.001) ? (actor_col_acc / actor_col_w) : vec3(0.85, 0.88, 0.94);
    vec3 rim_tint = vec3(0.95, 0.88, 0.72);
    if (is_battle) {
        if (side_b_hits > side_a_hits) {
            rim_tint = vec3(1.0, 0.56, 0.44);
        } else if (side_a_hits > 0.0 || u_light.battle_occlusion.y > 0.5 && u_light.battle_occlusion.y < 1.5) {
            rim_tint = vec3(0.62, 0.92, 1.0);
        }
    }
    float edge_band = clamp((near_hit * 2.0) * (1.0 - near_hit * 0.45) + focus_mask * (1.0 - focus_mask) * 3.0, 0.0, 1.0);
    vec3 softened_wall = wall_hdr * mix(1.0, wall_opacity, reveal_mask);

    if (mode == 1) {
        // BacklitRim: keeps wall ~90% solid with warm/side-tinted backlit silhouette rim.
        return softened_wall + rim_tint * (edge_band * rim_int * 0.52);
    }
    if (mode == 2) {
        // DitheredStipple: 4x4 Bayer ordered dither reveal through occluding wall.
        float threshold = bayer4x4(gl_FragCoord.xy);
        float stipple_cut = (1.0 - wall_opacity) * reveal_mask * (0.6 + 0.6 * rim_int);
        return (threshold < stipple_cut) ? mix(actor_hint, rim_tint, 0.25) : wall_hdr;
    }
    if (mode == 3) {
        // SoftCutaway: smooth feathered cutaway window down to wall_opacity.
        float cut = smoothstep(0.08, mix(0.85, 0.45, softness), reveal_mask) * (1.0 - wall_opacity);
        return mix(wall_hdr, mix(actor_hint, wall_hdr * 0.45, 0.35), clamp(cut * (0.75 + 0.5 * rim_int), 0.0, 0.85));
    }
    if (mode == 4) {
        // FresnelGlass: refractive translucent glass tint with grazing Fresnel rim.
        vec3 glass_tint = mix(actor_hint, vec3(0.68, 0.86, 0.98), 0.42);
        return mix(softened_wall, glass_tint, reveal_mask * (0.28 + 0.32 * rim_int)) +
               vec3(0.82, 0.94, 1.0) * (edge_band * rim_int * 0.42);
    }
    if (mode == 5) {
        // CrystalEcho: crystalline faceted cyan/violet echo through solid wall.
        float facet = 0.72 + 0.28 * sin(gl_FragCoord.x * 0.45 + gl_FragCoord.y * 0.35);
        vec3 crystal = mix(vec3(0.42, 0.82, 1.0), vec3(0.76, 0.54, 1.0), 0.35) * facet;
        return mix(softened_wall, crystal, reveal_mask * rim_int * 0.48) + crystal * (edge_band * rim_int * 0.36);
    }
    if (mode == 6) {
        // InkSilhouette: stylized sumi-e ink silhouette with subtle parchment rim.
        vec3 ink_fill = vec3(0.035, 0.032, 0.048);
        return mix(softened_wall, ink_fill, reveal_mask * rim_int * 0.62) +
               vec3(0.92, 0.88, 0.80) * (edge_band * rim_int * 0.28);
    }
    // mode == 7 (Contour): high-contrast topological contour isolines over solid wall.
    float iso = smoothstep(0.65, 0.95, abs(sin((reveal_mask * 12.0 + wall_depth * 60.0) * 3.14159)));
    return softened_wall + rim_tint * ((edge_band * 0.55 + iso * reveal_mask * 0.45) * rim_int * 0.60);
}

// Reconstructs world-anchored ground-plane XZ from screen UV + receiver depth using active camera basis.
vec2 reconstruct_world_xz(vec2 sample_uv, float depth) {
    if (u_light.world_cam_anchor.z <= 0.001 || u_light.world_cam_anchor.w <= 0.001) {
        return sample_uv * vec2(12.0, 12.0);
    }
    float depth_scale = mix(0.78, 1.32, clamp((depth - 0.50) * 2.0, 0.0, 1.0));
    vec2 centered = sample_uv - vec2(0.5);
    vec2 right_xz = u_light.world_cam_basis.xy;
    vec2 fwd_xz = u_light.world_cam_basis.zw;
    return u_light.world_cam_anchor.xy +
           right_xz * (centered.x * u_light.world_cam_anchor.z * depth_scale) -
           fwd_xz * (centered.y * u_light.world_cam_anchor.w * depth_scale);
}

// Wet floors only. Water never borrows a shifted screen sample.
vec3 eval_wet_floor_reflection(vec2 sample_uv, vec3 base_hdr, vec4 rcv) {
    float wetness = clamp(u_light.water_cloud_params.w, 0.0, 1.0);
    float refl_strength = wetness * 0.12;
    if (refl_strength <= 0.005 || rcv.a > 0.5) {
        return base_hdr;
    }
    float anim_t = u_light.water_cloud_params.x;
    vec2 wxz = reconstruct_world_xz(sample_uv, rcv.r);
    vec2 warp = vec2(sin(wxz.y * 1.15 + anim_t * 0.85), cos(wxz.x * 1.05 - anim_t * 0.72)) * 0.45;
    vec2 qp = wxz + warp;
    float wave = 0.65 * sin(qp.x * 3.1 + qp.y * 1.6 + anim_t * 2.4) +
                 0.35 * cos(qp.x * 1.9 - qp.y * 3.4 - anim_t * 1.9);
    float ripple_dx = wave * 0.0018;
    float refl_span = 0.09;
    vec2 refl_uv = vec2(clamp(sample_uv.x + ripple_dx, 0.0, 1.0), clamp(sample_uv.y - refl_span, 0.0, 1.0));
    vec4 refl_rcv = texture(u_scene_receiver, refl_uv);
    if (refl_rcv.r <= 0.0005) {
        return base_hdr;
    }
    vec3 refl_hdr = sample_radiance(refl_uv, refl_rcv).rgb;
    float fresnel = 0.45;
    return mix(base_hdr, refl_hdr, clamp(refl_strength * fresnel, 0.0, 0.22));
}

// Interior-preserving subpixel pixel-art silhouette AA + coherent pigment-tinted dark-ink
// outline continuity on exposed outer actor corners and lower sprite feet/hems.
vec3 eval_actor_silhouette_aa(vec2 sample_uv, vec3 actor_hdr) {
    vec2 inv_sz = u_light.scene_info.zw;
    bool sp_l = texture(u_scene_receiver, clamp(sample_uv + vec2(-inv_sz.x, 0.0), vec2(0.0), vec2(1.0))).a > 0.5;
    bool sp_r = texture(u_scene_receiver, clamp(sample_uv + vec2(inv_sz.x, 0.0), vec2(0.0), vec2(1.0))).a > 0.5;
    bool sp_u = texture(u_scene_receiver, clamp(sample_uv + vec2(0.0, -inv_sz.y), vec2(0.0), vec2(1.0))).a > 0.5;
    bool sp_d = texture(u_scene_receiver, clamp(sample_uv + vec2(0.0, inv_sz.y), vec2(0.0), vec2(1.0))).a > 0.5;
    int open_cardinals = (sp_l ? 0 : 1) + (sp_r ? 0 : 1) + (sp_u ? 0 : 1) + (sp_d ? 0 : 1);
    bool bottom_hem = (!sp_d && sp_u);
    if (open_cardinals < 2 && !bottom_hem) {
        return actor_hdr;
    }
    float luma = luma709(actor_hdr);
    float ink_gate = smoothstep(0.03, 0.14, luma);
    float edge_weight = (open_cardinals >= 3) ? 0.24 : ((open_cardinals >= 2) ? 0.14 : 0.10);
    vec3 pigment_ink = min(actor_hdr * 0.42 + vec3(0.015, 0.012, 0.018), actor_hdr);
    return mix(actor_hdr, pigment_ink, edge_weight * ink_gate);
}

// Fixed, symmetric taps in square scene pixels avoid temporal noise during camera pans.
float projected_shadow(vec2 at) {
    vec2 pixel = u_light.scene_info.zw * max(1.0, u_light.scene_info.y / 240.0);
    vec3 center = texture(u_shadow_mask, at).rgb;
    vec3 sum = center * 4.0;
    for (int i = 0; i < 8; ++i) {
        float angle = float(i) * 0.7853981634;
        vec2 delta = vec2(cos(angle), sin(angle)) * pixel;
        vec3 inner = texture(u_shadow_mask, at + delta * 0.78).rgb;
        vec3 outer = texture(u_shadow_mask, at + delta * 1.85).rgb;
        sum += inner * vec3(1.5, 1.0, 1.5) + outer * vec3(0.5, 1.0, 0.5);
        sum.g += texture(u_shadow_mask, at + delta * 3.2).g;
    }
    vec3 coverage = sum / vec3(20.0, 28.0, 20.0);
    return min(0.38, max(2.6 * coverage.r + 2.2 * coverage.g, 1.65 * coverage.b));
}

// Live host mirror of shadow_map_pbr.slang: exact per-texel Gather RPDB + cascade blend.
const uint kShadowFlagEnabled = 1u << 0u;
const uint kShadowFlagPoissonPcf = 1u << 1u;
const uint kShadowFlagCascadeBlend = 1u << 2u;
const float kTwoPiShadow = 6.28318530718;

vec3 safe_normalize3(vec3 v, vec3 fallback) {
    float len2 = dot(v, v);
    return len2 > 1e-8 ? (v * inversesqrt(len2)) : fallback;
}

float sample_precise_hw_depth(vec2 sample_uv, float fallback_rcv_depth) {
    if (u_light.depth_params.z > 1.5) {
        return texture(u_scene_depth, sample_uv).r;
    }
    return fallback_rcv_depth;
}

vec3 reconstruct_world_pos_from_uv(vec2 sample_uv, float hw_depth, out float out_view_z) {
    float cz = linearize_view_depth(hw_depth);
    out_view_z = cz;
    vec2 ndc = vec2(sample_uv.x * 2.0 - 1.0, 1.0 - sample_uv.y * 2.0);
    float cx = (ndc.x * cz) / max(u_light.cam_eye_fx.w, 1e-4);
    float cy = (ndc.y * cz) / max(u_light.cam_right_fy.w, 1e-4);
    return u_light.cam_eye_fx.xyz + u_light.cam_right_fy.xyz * cx +
           u_light.cam_up_near.xyz * cy + u_light.cam_fwd_far.xyz * cz;
}

vec3 reconstruct_world_normal(vec2 sample_uv, vec3 center_pos, float center_z) {
    vec2 inv_sz = u_light.scene_info.zw;
    vec2 uv_r = clamp(sample_uv + vec2(inv_sz.x, 0.0), vec2(0.0), vec2(1.0));
    vec2 uv_l = clamp(sample_uv - vec2(inv_sz.x, 0.0), vec2(0.0), vec2(1.0));
    vec2 uv_d = clamp(sample_uv + vec2(0.0, inv_sz.y), vec2(0.0), vec2(1.0));
    vec2 uv_u = clamp(sample_uv - vec2(0.0, inv_sz.y), vec2(0.0), vec2(1.0));

    float zr = sample_precise_hw_depth(uv_r, texture(u_scene_receiver, uv_r).r);
    float zl = sample_precise_hw_depth(uv_l, texture(u_scene_receiver, uv_l).r);
    float zd = sample_precise_hw_depth(uv_d, texture(u_scene_receiver, uv_d).r);
    float zu = sample_precise_hw_depth(uv_u, texture(u_scene_receiver, uv_u).r);

    float vz_r = center_z;
    float vz_l = center_z;
    float vz_d = center_z;
    float vz_u = center_z;
    vec3 pr = (zr > 0.0005 && zr < 0.99999) ? reconstruct_world_pos_from_uv(uv_r, zr, vz_r) : center_pos;
    vec3 pl = (zl > 0.0005 && zl < 0.99999) ? reconstruct_world_pos_from_uv(uv_l, zl, vz_l) : center_pos;
    vec3 pd = (zd > 0.0005 && zd < 0.99999) ? reconstruct_world_pos_from_uv(uv_d, zd, vz_d) : center_pos;
    vec3 pu = (zu > 0.0005 && zu < 0.99999) ? reconstruct_world_pos_from_uv(uv_u, zu, vz_u) : center_pos;

    vec3 dx = (abs(vz_r - center_z) <= abs(vz_l - center_z)) ? (pr - center_pos) : (center_pos - pl);
    vec3 dy = (abs(vz_u - center_z) <= abs(vz_d - center_z)) ? (pu - center_pos) : (center_pos - pd);
    vec3 n = safe_normalize3(cross(dx, dy), vec3(0.0, 1.0, 0.0));
    if (dot(n, -u_light.cam_fwd_far.xyz) < 0.0) {
        n = -n;
    }
    return n;
}

vec3 compute_receiver_normal_offset(vec3 world_pos, vec3 world_normal, vec3 light_dir,
                                    float normal_offset_bias, float texel_world_size) {
    vec3 n = safe_normalize3(world_normal, vec3(0.0, 1.0, 0.0));
    vec3 l = safe_normalize3(light_dir, vec3(0.0, 1.0, 0.0));
    float ndl = clamp(dot(n, l), 0.0, 1.0);
    float sin_angle = sqrt(max(1.0 - ndl * ndl, 0.0));
    float scale = max(normal_offset_bias, 0.0) * max(texel_world_size, 1e-6) * sin_angle;
    return world_pos + n * scale;
}

float compute_slope_scaled_depth_bias(float ndl, float slope_bias, float constant_bias) {
    float cos_theta = clamp(ndl, 0.08, 1.0);
    float tan_theta = sqrt(max(1.0 - cos_theta * cos_theta, 0.0)) / cos_theta;
    float bias = max(constant_bias, 0.0) + max(slope_bias, 0.0) * min(tan_theta, 4.0);
    return clamp(bias, 0.0, 0.025);
}

vec2 compute_receiver_plane_depth_gradient(vec3 world_normal, ShadowCascadeParam cascade) {
    vec3 n = safe_normalize3(world_normal, vec3(0.0, 1.0, 0.0));
    vec3 rx = cascade.light_vp_row0.xyz;
    vec3 ry = cascade.light_vp_row1.xyz;
    vec3 rz = cascade.light_vp_row2.xyz;
    float len_rx2 = dot(rx, rx);
    float len_ry2 = dot(ry, ry);
    float len_rz2 = dot(rz, rz);
    if (len_rx2 <= 1e-8 || len_ry2 <= 1e-8 || len_rz2 <= 1e-8) {
        return vec2(0.0);
    }
    float n_dot_z = dot(n, rz);
    float min_den = 0.15 * sqrt(len_rz2);
    float safe_n_dot_z = (n_dot_z >= 0.0 ? 1.0 : -1.0) * max(abs(n_dot_z), min_den);
    float inv_z_term = len_rz2 / safe_n_dot_z;
    float dz_dx = -(dot(n, rx) / len_rx2) * inv_z_term;
    float dz_dy = -(dot(n, ry) / len_ry2) * inv_z_term;
    vec2 atlas_scale = max(cascade.atlas_rect.zw, vec2(1e-5));
    return vec2(dz_dx * (2.0 / atlas_scale.x), dz_dy * (-2.0 / atlas_scale.y));
}

// Blocker search and visibility must use the same subtexel footprint and receiver plane.
vec4 shadow_depth_gaps(vec2 tap_uv, vec2 atlas_uv, float ref_z,
                       vec2 map_size, vec2 receiver_plane_grad, out vec4 weights) {
    vec4 depths = textureGather(u_shadow_atlas, tap_uv, 0);
    vec2 texel_coord = tap_uv * map_size - vec2(0.5);
    vec2 base_idx = floor(texel_coord);
    vec2 f = texel_coord - base_idx;
    vec2 uv00 = (base_idx + vec2(0.5)) / map_size;
    // Clamp per-texel and tap-offset RPDB depth shifts so 1px normal kinks at quad seams cannot spike.
    float center_shift = clamp(dot(uv00 - atlas_uv, receiver_plane_grad), -0.006, 0.006);
    float base_z = ref_z + center_shift;
    vec2 delta_z = clamp(receiver_plane_grad / map_size, vec2(-0.0025), vec2(0.0025));
    vec4 plane_z = base_z + vec4(delta_z.y, delta_z.x + delta_z.y, delta_z.x, 0.0);
    weights = vec4(1.0 - f.x, f.x, f.x, 1.0 - f.x) * vec4(f.y, f.y, 1.0 - f.y, 1.0 - f.y);
    return plane_z - depths;
}

float sample_shadow_bilinear_tap_rpdb(vec2 tap_uv, vec2 atlas_uv, float ref_z,
                                      vec2 map_size, vec2 receiver_plane_grad) {
    vec4 weights;
    vec4 gaps = shadow_depth_gaps(tap_uv, atlas_uv, ref_z, map_size, receiver_plane_grad, weights);
    return dot(weights, step(gaps, vec4(0.0)));
}

float sample_shadow_pcf_3x3(vec2 atlas_uv, vec2 atlas_min, vec2 atlas_max, float compare_depth,
                            vec2 inv_map_size, float pcf_radius_texels, vec2 receiver_plane_grad) {
    const float kWeights[9] = float[9](
        0.0625, 0.1250, 0.0625,
        0.1250, 0.2500, 0.1250,
        0.0625, 0.1250, 0.0625
    );
    const vec2 kOffsets[9] = vec2[9](
        vec2(-1.0, -1.0), vec2(0.0, -1.0), vec2(1.0, -1.0),
        vec2(-1.0, 0.0),  vec2(0.0, 0.0),  vec2(1.0, 0.0),
        vec2(-1.0, 1.0),  vec2(0.0, 1.0),  vec2(1.0, 1.0)
    );
    vec2 map_size = vec2(1.0) / max(inv_map_size, vec2(1e-5));
    float radius = clamp(pcf_radius_texels, 0.5, 4.0);
    float sum = 0.0;
    for (int i = 0; i < 9; ++i) {
        vec2 tap_uv = clamp(atlas_uv + kOffsets[i] * inv_map_size * radius, atlas_min, atlas_max);
        sum += sample_shadow_bilinear_tap_rpdb(tap_uv, atlas_uv, compare_depth, map_size,
                                               receiver_plane_grad) * kWeights[i];
    }
    return clamp(sum, 0.0, 1.0);
}

float sample_shadow_pcss(vec2 atlas_uv, vec2 atlas_min, vec2 atlas_max, float compare_depth,
                                  vec2 inv_map_size, float depth_to_texels, float rotation_rad,
                                  vec2 receiver_plane_grad) {
    const vec2 kPoisson[16] = vec2[16](
        vec2(-0.326212, -0.405810), vec2(-0.840144, -0.073580),
        vec2(-0.695914,  0.457137), vec2(-0.203345,  0.620716),
        vec2( 0.962340, -0.194983), vec2( 0.473434, -0.480026),
        vec2( 0.519456,  0.767022), vec2( 0.185461, -0.893124),
        vec2( 0.507431,  0.064425), vec2( 0.896420,  0.412458),
        vec2(-0.321940, -0.932615), vec2(-0.791559, -0.597710),
        vec2( 0.084000,  0.250000), vec2(-0.413600,  0.844200),
        vec2(-0.961200,  0.206400), vec2( 0.015700, -0.112500)
    );
    vec2 map_size = vec2(1.0) / max(inv_map_size, vec2(1e-5));

    float cs = cos(rotation_rad);
    float sn = sin(rotation_rad);
    mat2 rotation = mat2(cs, sn, -sn, cs);
    // Compare against the local receiver plane so a slope cannot become its own blocker.
    float separation = 0.0;
    float blockers = 0.0;
    for (int i = 0; i < 8; ++i) {
        vec2 probe = clamp(atlas_uv + rotation * kPoisson[2*i+1] * inv_map_size * 4.0, atlas_min, atlas_max);
        vec4 weights;
        vec4 gaps = shadow_depth_gaps(probe, atlas_uv, compare_depth, map_size, receiver_plane_grad, weights);
        separation += dot(weights, max(gaps, vec4(0.0)));
        blockers += dot(weights, vec4(greaterThan(gaps, vec4(0.0))));
    }
    // A thin caster can fall between probes. Keep the central comparison and introduce
    // the wider filter continuously as the projected blocker fills a texel.
    float center = sample_shadow_bilinear_tap_rpdb(atlas_uv, atlas_uv, compare_depth, map_size, receiver_plane_grad);
    if (blockers == 0.0) return center;
    // Orthographic light depth is linear. Project the angular sun radius onto this cascade.
    const float kSunSlope = 0.035;
    float radius = clamp(kSunSlope * depth_to_texels * separation / blockers, 1.0, 8.0);
    float sum = 0.0;
    for (int i = 0; i < 16; ++i) {
        vec2 rot = rotation * kPoisson[i];
        vec2 tap_uv = clamp(atlas_uv + rot * inv_map_size * radius, atlas_min, atlas_max);
        sum += sample_shadow_bilinear_tap_rpdb(tap_uv, atlas_uv, compare_depth, map_size,
                                               receiver_plane_grad);
    }
    return mix(center, clamp(sum * (1.0 / 16.0), 0.0, 1.0), min(blockers, 1.0));
}

uint select_shadow_cascade(float view_depth, uint count, out float out_blend) {
    uint selected = count - 1u;
    out_blend = 0.0;
    for (uint i = 0u; i < 4u; ++i) {
        if (i >= count) break;
        float split_far = u_shadow.cascades[i].split_depths_and_texel.y;
        if (view_depth <= split_far) {
            selected = i;
            float margin = max(u_shadow.cascades[i].split_depths_and_texel.w, 1e-4);
            if (i + 1u < count) {
                out_blend = smoothstep(split_far - margin, split_far, view_depth);
            }
            break;
        }
    }
    return selected;
}

float sample_single_cascade(ShadowCascadeParam cascade, vec3 world_pos, vec3 world_normal,
                            vec3 light_dir, vec2 inv_map_size, bool use_poisson, float rotation_rad) {
    vec3 n = safe_normalize3(world_normal, vec3(0.0, 1.0, 0.0));
    vec3 l = safe_normalize3(light_dir, vec3(0.0, 1.0, 0.0));
    float ndl = clamp(dot(n, l), 0.0, 1.0);
    vec3 biased_pos = compute_receiver_normal_offset(
        world_pos, n, l, cascade.bias_and_pcf.x, cascade.split_depths_and_texel.z);
    vec4 wp = vec4(biased_pos, 1.0);
    vec4 clip_pos = vec4(dot(cascade.light_vp_row0, wp), dot(cascade.light_vp_row1, wp),
                         dot(cascade.light_vp_row2, wp), dot(cascade.light_vp_row3, wp));
    if (abs(clip_pos.w) <= 1e-6) return 1.0;
    vec3 ndc = clip_pos.xyz / clip_pos.w;
    vec2 local_uv = vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
    if (local_uv.x < 0.0 || local_uv.x > 1.0 || local_uv.y < 0.0 || local_uv.y > 1.0 ||
        ndc.z <= 0.0 || ndc.z >= 1.0) {
        return 1.0;
    }
    float depth_bias = compute_slope_scaled_depth_bias(ndl, cascade.bias_and_pcf.y, cascade.bias_and_pcf.z);
    float compare_depth = clamp(ndc.z - depth_bias, 0.0, 1.0);
    vec2 receiver_plane_grad = compute_receiver_plane_depth_gradient(n, cascade);
    vec2 atlas_min = cascade.atlas_rect.xy + inv_map_size * 0.5;
    vec2 atlas_max = cascade.atlas_rect.xy + cascade.atlas_rect.zw - inv_map_size * 0.5;
    vec2 atlas_uv = cascade.atlas_rect.xy + local_uv * cascade.atlas_rect.zw;
    if (use_poisson) {
        float depth_step = length(cascade.light_vp_row2.xyz) * cascade.split_depths_and_texel.z;
        return sample_shadow_pcss(atlas_uv, atlas_min, atlas_max, compare_depth,
                                           inv_map_size, 1.0 / max(depth_step, 1e-8), rotation_rad,
                                           receiver_plane_grad);
    }
    return sample_shadow_pcf_3x3(atlas_uv, atlas_min, atlas_max, compare_depth,
                                 inv_map_size, cascade.bias_and_pcf.w, receiver_plane_grad);
}

float sample_cascaded_shadow_pcf(vec3 world_pos, vec3 world_normal, float view_depth) {
    uint flags = floatBitsToUint(u_shadow.shadow_params.w);
    uint count = uint(clamp(floor(u_shadow.light_dir_and_count.w + 0.5), 0.0, 4.0));
    if ((flags & kShadowFlagEnabled) == 0u || count == 0u || u_shadow.shadow_params.x <= 1e-4) {
        return 1.0;
    }
    float last_far = u_shadow.cascades[count - 1u].split_depths_and_texel.y;
    if (view_depth >= last_far) {
        return 1.0;
    }
    float blend_factor = 0.0;
    uint idx = select_shadow_cascade(view_depth, count, blend_factor);
    vec3 light_dir = safe_normalize3(u_shadow.light_dir_and_count.xyz, vec3(0.4, 0.85, 0.35));
    float inv_res = max(u_shadow.shadow_params.y, 1e-5);
    vec2 inv_map_size = vec2(inv_res, inv_res);
    bool use_poisson = (flags & kShadowFlagPoissonPcf) != 0u;
    // A fixed disk orientation keeps penumbrae still under camera movement and split blending.
    float rotation_rad = kTwoPiShadow * 0.125;

    float vis = sample_single_cascade(u_shadow.cascades[idx], world_pos, world_normal, light_dir,
                                      inv_map_size, use_poisson, rotation_rad);
    if ((flags & kShadowFlagCascadeBlend) != 0u && blend_factor > 1e-4 && (idx + 1u) < count) {
        float next_vis = sample_single_cascade(u_shadow.cascades[idx + 1u], world_pos, world_normal, light_dir,
                                               inv_map_size, use_poisson, rotation_rad);
        vis = mix(vis, next_vis, blend_factor);
    }
    return mix(1.0, vis, clamp(u_shadow.shadow_params.x, 0.0, 1.0));
}

// World-locked canopy/gobo light cookie modulation for outdoor daylight scenes (zero screen-space drift).
float eval_world_light_cookie(vec2 sample_uv, float mid_depth, float anim_t, float day_factor) {
    if (day_factor <= 0.25) return 1.0;
    vec2 wp = reconstruct_world_xz(sample_uv, mid_depth) * 0.52;
    vec2 wind = vec2(sin(anim_t * 0.65), cos(anim_t * 0.48)) * 0.12;
    vec2 p = wp + wind;
    float dapple = 0.5 + 0.30 * sin(p.x * 1.45 + sin(p.y * 1.15)) + 0.20 * cos(p.y * 1.65 - cos(p.x * 1.25));
    float strength = smoothstep(0.25, 0.85, day_factor) * 0.05;
    return mix(1.0 - strength, 1.0 + strength * 0.4, clamp(dapple, 0.0, 1.0));
}

void main() {
    vec4 rcv = texture(u_scene_receiver, uv);
    vec4 base_hdr = sample_radiance(uv, rcv);
    vec3 hdr = base_hdr.rgb;
    float mid_depth = rcv.r;
    float actor_mask = rcv.a;
    uint rcv_flags = uint(max(rcv.b, 0.0) + 0.5);
    bool is_water = ((rcv_flags & 2u) != 0u);

    float gi_str = u_light.strengths.x;
    float ao_str = u_light.strengths.y;
    float shadow_str = u_light.strengths.z;
    float contact_str = u_light.strengths.w;
    bool rc_enabled = (u_light.flags_env.w > 0.5);
    uint light_flags = uint(u_light.flags_env.x + 0.5);
    bool modern_shadows = ((light_flags & 2u) != 0u);
    bool modern_lighting = ((light_flags & 4u) != 0u);
    bool is_battle = (u_light.battle_occlusion.x > 0.5);

    float day_factor = clamp(u_light.flags_env.y, 0.0, 1.0);
    vec3 steer = vec3(0.0);
    bool any_rc_signal = false;
    vec4 c0 = vec4(0.0);
    if (rc_enabled && gi_str > 0.001) {
        c0 = sample_rc_c0_receiver_aware(uv, mid_depth, any_rc_signal);
        if (any_rc_signal) {
            vec4 c1 = texture(u_rc_c1, uv);
            steer = eval_cone_steering(uv, mid_depth, c0, c1);
        }
    }

    bool diorama = (light_flags & 1u) != 0u;
    bool additive_layer = rcv.b >= kAdditiveLayer;
    float ambient_vis = 1.0;
    if (actor_mask < 0.5 && mid_depth > 0.0005) {
        float outdoor_sky_lift = mix(1.0, diorama ? 0.92 : 0.72, day_factor);
        float shadow_darken = 0.0;
        uint shadow_sources = uint(u_light.depth_params.w + 0.5);
        if ((shadow_sources & 1u) != 0u && (rcv_flags & 32u) != 0u && (rcv_flags & 3u) == 0u) {
            shadow_darken = projected_shadow(uv);
        }
        if ((shadow_sources & 2u) != 0u && (rcv_flags & 3u) == 0u && (modern_shadows || contact_str > 0.001)) {
            vec2 sun_dir = u_light.shadow_params.xy;
            float sun_len = length(sun_dir);
            vec2 sun_cast = sun_len > 1e-4 ? (sun_dir / sun_len) : vec2(0.0);
            vec2 blend_steer = mix(steer.xy * steer.z, sun_cast * 0.85, day_factor);
            float steer_mag = length(blend_steer);
            vec2 cast_dir = steer_mag > 1e-4 ? (blend_steer / steer_mag) : vec2(0.0);
            float indoor_contact = eval_indoor_boot_contact(uv, mid_depth, cast_dir, clamp(steer_mag, 0.0, 1.0));
            float dir_cast = modern_shadows ? eval_receiver_directional_cast(uv, mid_depth, cast_dir, day_factor) : 0.0;
            // shadow_params.z already incorporates continuity_shadow_opacity on the CPU side.
            float contact_scale = max(shadow_str, contact_str) * max(u_light.shadow_params.z, 0.0);
            float combined = max(0.48 * indoor_contact, mix(0.32, 0.38, day_factor) * dir_cast);
            shadow_darken = max(shadow_darken, combined * contact_scale * outdoor_sky_lift);
        }
        uint csm_flags = floatBitsToUint(u_shadow.shadow_params.w);
        float csm_hw_depth = sample_precise_hw_depth(uv, mid_depth);
        if ((csm_flags & kShadowFlagEnabled) != 0u && u_light.depth_params.z > 0.5 &&
            csm_hw_depth > 0.0 && csm_hw_depth < 1.0 && (rcv_flags & 2u) == 0u &&
            u_light.cam_eye_fx.w > 1e-4) {
            float view_z = 0.0;
            vec3 world_pos = reconstruct_world_pos_from_uv(uv, csm_hw_depth, view_z);
            vec3 world_normal = reconstruct_world_normal(uv, world_pos, view_z);
            float csm_vis = sample_cascaded_shadow_pcf(world_pos, world_normal, view_z);
            if (csm_vis < 0.999) {
                // sample_cascaded_shadow_pcf already scales (1 - csm_vis) by shadow_strength;
                // apply user/continuity scale once without squaring shadow_strength.
                float csm_scale = max(u_light.shadow_params.z, 0.0);
                // Fade the sun terminator on grazing receivers so cliffs and rock faces never crush to black.
                vec3 csm_light_dir = safe_normalize3(u_shadow.light_dir_and_count.xyz, vec3(0.0, 1.0, 0.0));
                float terminator = smoothstep(0.08, 0.28, clamp(dot(world_normal, csm_light_dir), 0.0, 1.0));
                float csm_darken =
                    (1.0 - csm_vis) * mix(0.42, 0.48, day_factor) * terminator * csm_scale * outdoor_sky_lift;
                shadow_darken = max(shadow_darken, csm_darken);
            }
        }
        // World-anchored ocean-water cloud-shadow dampening (tracks world XZ across boat/camera travel).
        if (is_water && !is_battle) {
            shadow_darken *= 0.48;
            float cloud_t = u_light.water_cloud_params.x * 0.18;
            vec2 cloud_p = reconstruct_world_xz(uv, mid_depth) * 0.36;
            vec2 cloud_warp = vec2(sin(cloud_p.y * 0.9 + cloud_t * 0.8), cos(cloud_p.x * 0.8 - cloud_t * 0.6)) * 0.45;
            vec2 cp = cloud_p + cloud_warp;
            float cloud_wave = 0.5 + 0.32 * sin(cp.x * 1.15 + cp.y * 0.55 + cloud_t) +
                               0.18 * cos(cp.x * 0.62 - cp.y * 1.28 - cloud_t * 0.7);
            float overcast = clamp(u_light.water_cloud_params.z, 0.0, 1.0);
            hdr *= mix(1.0, 0.90 + 0.10 * cloud_wave, overcast * 0.65);
        }
        if (shadow_darken > 0.001) {
            float clamped_shadow = clamp(shadow_darken, 0.0, mix(0.52, 0.42, day_factor));
            float black_gate = smoothstep(0.001, 0.025, max(hdr.r, max(hdr.g, hdr.b)));
            // Limit reflected skylight to the pigment already present in the shadow.
            vec3 sky_lift = min(hdr * 0.14, vec3(0.012, 0.018, 0.032)) * (day_factor * clamped_shadow * black_gate);
            hdr = hdr * (1.0 - clamped_shadow) + sky_lift;
            ambient_vis *= (1.0 - clamped_shadow);
        }
        // Skip crevice horizon AO and wall occlusion reveal on open water pixels (saves 24 fetches/px).
        if (!(is_water && !is_battle)) {
            if (diorama && !additive_layer && modern_lighting && day_factor > 0.25 && u_light.depth_params.z > 0.5) {
                // Warm the sunlit midtones, leaving ink, saturated pigments and luminous peaks alone.
                float value = luma709(hdr);
                float mid = smoothstep(0.01, 0.12, value) * (1.0 - smoothstep(0.55, 0.85, value));
                float chroma = max(hdr.r, max(hdr.g, hdr.b)) - min(hdr.r, min(hdr.g, hdr.b));
                float key = day_factor * ambient_vis * mid * (1.0 - smoothstep(0.24, 0.48, chroma));
                float cookie = is_battle ? 1.0 : eval_world_light_cookie(uv, mid_depth, u_light.water_cloud_params.x, day_factor);
                hdr *= mix(vec3(1.0), vec3(1.075, 1.022, 0.95) * cookie, key);
            }
            if (ao_str > 0.001) {
                float ao = eval_horizon_ao(uv, mid_depth);
                float ao_darken = clamp(ao * ao_str * 0.45, 0.0, 0.55);
                hdr *= (1.0 - ao_darken);
                ambient_vis *= (1.0 - ao_darken);
            }
            if (any_rc_signal) {
                // Couple RC GI bounce against the 0.72 ambient floor and local AO/shadow;
                // cap unlit non-local-light gain at <= 1.05x.
                float eff_gi = gi_str * 0.72 * mix(1.0, 0.58, day_factor) * mix(1.0, ambient_vis, 0.55);
                float rc_peak = max(c0.r, max(c0.g, c0.b));
                float rc_min = min(c0.r, min(c0.g, c0.b));
                float rc_chroma = (rc_peak - rc_min) / max(rc_peak, 1e-4);
                float chroma_focus = smoothstep(0.62, 0.94, rc_chroma);
                vec3 rc_raw = c0.rgb * (eff_gi * mix(1.0, 0.78, chroma_focus));
                float shoulder = mix(2.4, 3.0, chroma_focus);
                vec3 rc_bounce = rc_raw / (vec3(1.0) + rc_raw * shoulder);
                float emitter_gate = smoothstep(0.10, 0.40, rc_peak);
                float peak = max(hdr.r, max(hdr.g, hdr.b));
                float bounce_gate = smoothstep(0.001, 0.020, peak);
                vec3 unlit_cap = hdr * 0.05;
                vec3 local_cap = vec3(0.12);
                vec3 bounce = min(rc_bounce, mix(unlit_cap, local_cap, emitter_gate)) * bounce_gate;
                if (additive_layer) {
                    // Bright emitters receive their own bounced light without a second color tint.
                    float gain = min(luma709(bounce) / max(luma709(hdr), 1e-4), local_cap.r / max(peak, 1e-4));
                    bounce = mix(bounce, hdr * gain, emitter_gate);
                }
                hdr += bounce;
            }
            hdr = eval_wet_floor_reflection(uv, hdr, rcv);
            hdr = eval_occlusion_reveal(uv, hdr, rcv);
        } else {
            if (any_rc_signal) {
                float eff_gi = gi_str * 0.72 * 0.55 * mix(1.0, 0.58, day_factor) * mix(1.0, ambient_vis, 0.55);
                // Incident light can brighten the native pigment but cannot paint a second image.
                hdr *= 1.0 + min(luma709(c0.rgb) * eff_gi, 0.08);
            }
        }
    } else if (actor_mask > 0.5) {
        if (any_rc_signal) {
            float eff_gi = gi_str * 0.72 * mix(1.0, 0.58, day_factor);
            float irrad = 1.0 + luma709(c0.rgb) * eff_gi;
            float actor_gain = clamp(1.0 + 0.25 * (irrad - 1.0), 0.84, 1.04);
            hdr *= actor_gain;
        }
        if (modern_lighting || gi_str > 0.001) {
            hdr = eval_actor_silhouette_aa(uv, hdr);
        }
    }

    out_lit = vec4(hdr, base_hdr.a);
}
