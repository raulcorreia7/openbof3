#version 450
layout(set = 2, binding = 0) uniform sampler2D u_albedo;
layout(set = 2, binding = 1) uniform sampler2D u_brightmap;
layout(set = 2, binding = 2) uniform sampler2D u_normal_map;
layout(set = 2, binding = 3) uniform sampler2D u_orm_map;
layout(set = 2, binding = 4) uniform sampler2D u_emissive_map;
layout(std140, set = 3, binding = 0) uniform SceneHdUniforms {
    vec4 ambient_hd;
    vec4 sun_dir_gain;
    vec4 sun_emissive;
    vec4 gi_sky_ground;
    vec4 gi_bounce_pbr;
    vec4 weather_fog;
    vec4 water_wet_time;
    vec4 viewport_inv;
    vec4 local_pos_rad[64];
    vec4 local_col_int[64];
    vec4 occlusion_reveal;  // x=mode(0..7), y=wall_opacity, z=rim_intensity, w=edge_softness
    vec4 material_meta;     // x=has_normal, y=has_orm, z=has_emissive, w=packed_receiver_flags
    vec4 battle_occlusion;  // x=is_battle, y=battle_side, z=focus_u, w=focus_v
    vec4 continuity_params; // x=ambient_scale, y=water_intensity, z=grade_strength, w=shadow_opacity
} u_scene;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 2) in vec3 v_normal;
layout(location = 3) in vec4 v_world_pos;
layout(location = 0) out vec4 out_hdr;
layout(location = 1) out vec4 out_receiver;

vec4 build_receiver_output_flagged(float alpha, float extra_flags) {
    float actor_mode = u_scene.viewport_inv.w;
    float actor_mask = (actor_mode > 0.5 && alpha > 0.01) ? 1.0 : 0.0;
    float grounded_mask = (actor_mode > 0.5 && actor_mode < 1.5) ? smoothstep(0.15, 0.65, alpha) : 0.0;
    float view_depth = max(clamp(gl_FragCoord.z, 0.0, 1.0), 1e-4);
    uint base_flags = uint(max(u_scene.material_meta.w, 0.0) + 0.5);
    uint add_flags = uint(max(extra_flags, 0.0) + 0.5);
    return vec4(view_depth, grounded_mask, float(base_flags | add_flags), actor_mask);
}

vec4 build_receiver_output(float alpha) {
    return build_receiver_output_flagged(alpha, 0.0);
}

vec4 sample_albedo(vec2 texel_uv) {
    return texture(u_albedo, texel_uv / vec2(textureSize(u_albedo, 0)));
}

vec4 sample_brightmap(vec2 texel_uv) {
    return texture(u_brightmap, texel_uv / vec2(textureSize(u_albedo, 0)));
}

vec4 sample_normal_map(vec2 texel_uv) {
    return texture(u_normal_map, texel_uv / vec2(textureSize(u_albedo, 0)));
}

vec4 sample_orm_map(vec2 texel_uv) {
    return texture(u_orm_map, texel_uv / vec2(textureSize(u_albedo, 0)));
}

vec4 sample_emissive_map(vec2 texel_uv) {
    return texture(u_emissive_map, texel_uv / vec2(textureSize(u_albedo, 0)));
}

vec3 srgb_to_linear(vec3 c) {
    vec3 s = max(c, vec3(0.0));
    return mix(s / 12.92, pow((s + vec3(0.055)) / 1.055, vec3(2.4)), step(vec3(0.04045), s));
}

float eval_water_mask(vec3 c) {
    float cyan_excess = min(c.g, c.b) - c.r;
    float chroma = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
    float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
    return smoothstep(0.10, 0.19, cyan_excess) * smoothstep(0.30, 0.44, c.b) *
           smoothstep(0.14, 0.24, chroma) * smoothstep(0.08, 0.16, luma);
}

// Organic dual-layer domain-warped analytic interference caustic (world/texel anchored, zero static grid).
float eval_fluid_caustic(vec2 wp, float anim_t) {
    vec2 warp = vec2(
        sin(wp.y * 0.85 + anim_t * 0.62) + 0.5 * cos(wp.x * 0.63 - wp.y * 0.48 - anim_t * 0.41),
        cos(wp.x * 0.82 - anim_t * 0.54) + 0.5 * sin(wp.x * 0.51 + wp.y * 0.69 + anim_t * 0.37)
    ) * 0.38;
    vec2 q = wp + warp;
    vec2 p0 = vec2(q.x * 0.94 - q.y * 0.34, q.x * 0.34 + q.y * 0.94) * 1.15 + vec2(anim_t * 0.55, -anim_t * 0.32);
    vec2 p1 = vec2(q.x * 0.72 + q.y * 0.69, -q.x * 0.69 + q.y * 0.72) * 1.62 +
              vec2(-anim_t * 0.44, anim_t * 0.52);
    float w0 = sin(p0.x + cos(p0.y * 1.15 + anim_t * 0.7)) + cos(p0.y - sin(p0.x * 0.95 - anim_t * 0.6));
    float w1 = sin(p1.x - cos(p1.y * 1.10 - anim_t * 0.8)) + cos(p1.y + sin(p1.x * 1.05 + anim_t * 0.65));
    float r0 = clamp(1.0 - abs(w0) * 0.62, 0.0, 1.0);
    float r1 = clamp(1.0 - abs(w1) * 0.62, 0.0, 1.0);
    float c0 = r0 * r0;
    float c1 = r1 * r1;
    return clamp(c0 * 0.58 + c1 * 0.42, 0.0, 1.0);
}

// Dual-anchored water ripple currents: continuous in world XZ for moving camera/boats AND 2*pi-periodic
// in texel space (16-texel tile stride) so scrolling-UV water quads travel locked to the scrolling texels
// with zero tile-boundary seams on static tile atlases.
vec2 eval_water_currents(vec2 world_p, vec2 texel_uv, float anim_t, out vec2 caustic_coord) {
    const float kTwoPi = 6.28318530718;
    vec2 uv_phase = (texel_uv * 0.0625) * kTwoPi;
    vec2 flow = vec2(0.80, 0.35) * anim_t;
    vec2 curl_warp = vec2(
        sin(world_p.y * 0.92 + anim_t * 0.74) + 0.45 * cos(world_p.x * 0.71 - anim_t * 0.52),
        cos(world_p.x * 0.88 - anim_t * 0.66) + 0.45 * sin(world_p.y * 0.77 + anim_t * 0.48)
    ) * 0.42;
    vec2 wp = world_p + curl_warp;
    // World-anchored dual-octave swells + 2*pi-periodic texel-locked surface micro-ripples.
    float w0 = sin(wp.x * 2.15 + wp.y * 1.18 + flow.x * 2.1) +
               0.50 * sin(wp.x * 4.35 - wp.y * 2.95 + flow.y * 3.2) +
               0.32 * sin(uv_phase.x + uv_phase.y * 0.5 + flow.x * 1.4);
    float w1 = cos(wp.x * 1.52 - wp.y * 2.65 + flow.x * 2.5) +
               0.50 * cos(wp.x * 3.55 + wp.y * 4.60 - flow.y * 2.7) +
               0.32 * cos(uv_phase.x * 0.5 - uv_phase.y - flow.y * 1.6);
    vec2 texel_drift = vec2(sin(uv_phase.x), sin(uv_phase.y)) * 0.30;
    caustic_coord = world_p * 0.95 + texel_drift + flow * 0.42;
    return vec2(w0, w1);
}

// 4-tap cardinal shoreline bank openness probe in texel space (0 = tight shoreline bank, 1 = deep open water).
float eval_shoreline_bank_openness(vec2 texel_uv) {
    const vec2 kDirs[4] = vec2[4](
        vec2(1.0, 0.0), vec2(-1.0, 0.0), vec2(0.0, 1.0), vec2(0.0, -1.0)
    );
    float water_hits = 0.0;
    for (int k = 0; k < 4; ++k) {
        vec4 tap = sample_albedo(texel_uv + kDirs[k] * 3.5);
        if (tap.a > 0.25) {
            water_hits += eval_water_mask(tap.rgb);
        }
    }
    return clamp(water_hits * 0.25, 0.0, 1.0);
}

// Specular-AA (screen-space normal variance) + Smith-GGX microfacet specular.
float eval_ggx_spec(vec3 n, vec3 l, vec3 v, float roughness, float variance) {
    vec3 half_vec = l + v;
    vec3 h = half_vec * inversesqrt(max(dot(half_vec, half_vec), 1e-6));
    float ndh = max(dot(n, h), 0.0);
    float ndl = max(dot(n, l), 0.001);
    float ndv = max(dot(n, v), 0.001);
    float a2 = clamp(roughness * roughness * roughness * roughness + variance, 0.0004, 1.0);
    float denom = ndh * ndh * (a2 - 1.0) + 1.0;
    float d_term = a2 / max(3.14159265 * denom * denom, 0.001);
    float k = (roughness + 1.0) * (roughness + 1.0) * 0.125;
    float g_v = ndv / max(ndv * (1.0 - k) + k, 0.001);
    float g_l = ndl / max(ndl * (1.0 - k) + k, 0.001);
    // The incident cosine cancels N.L in the Cook-Torrance denominator.
    return d_term * g_v * g_l / (4.0 * ndv);
}

// Hue-locked crystal emission matching bof3-enhanced: preserves authored pigment hue (<= 2 deg delta)
// with slow 0.30 Hz organic breathing (< 10% modulation, XAG 118 safe; static when time_sec <= 0).
vec3 eval_hue_locked_crystal_emission(vec3 pigment, float min_peak, float max_peak,
                                      float chroma_min, float gain, float time_sec) {
    float peak = max(pigment.r, max(pigment.g, pigment.b));
    float chroma = peak - min(pigment.r, min(pigment.g, pigment.b));
    float w = smoothstep(min_peak, max_peak, peak) *
              smoothstep(chroma_min, chroma_min + 0.18, chroma);
    if (w <= 0.01) {
        return vec3(0.0);
    }
    vec3 hue_locked = pigment / max(peak, 1e-4);
    float pulse = time_sec > 0.0
        ? (0.94 + 0.06 * sin(time_sec * 0.30 * 6.28318530718))
        : 1.0;
    return hue_locked * min(gain * w * pulse, 0.72);
}

// Preserves PS1 sRGB additive luminance and hue (B + F / B + 0.25*F) in linear HDR:
// PS1 GP0 textured modulation clamps (texel * vertex / 128) to [0, 1] before blending; a gentle 1.25
// transfer curve reproduces PS1 sRGB additive brilliance and amethyst hue without gamma-2.2 blue shift.
vec3 eval_abr_emissive_linear(vec3 c_srgb) {
    vec3 c = clamp(c_srgb, vec3(0.0), vec3(1.0));
    return pow(c, vec3(1.25)) * 1.15;
}

vec4 shade_hd_lit(vec4 base_srgb, vec2 texel_uv) {
    if (base_srgb.a <= 0.01) discard;
    uint meta_flags = uint(max(u_scene.material_meta.w, 0.0) + 0.5);
    bool is_abr_emissive = ((meta_flags & 128u) != 0u);
    bool is_abr_subtractive = ((meta_flags & 256u) != 0u);
    if (is_abr_emissive || is_abr_subtractive) {
        // ABR semi-transparent effects never overwrite underlying scene_receiver depth/flags
        // and bypass opaque cave ambient_hd, kD, sun_ndl, gi_hemi, pbr_ao, and weather_fog.
        // Match PS1 GP0 8-bit textured modulation saturation [0, 1] on ABR effects.
        vec3 abr_srgb = clamp(base_srgb.rgb, vec3(0.0), vec3(1.0));
        out_receiver = vec4(0.0);
        vec3 abr_lin = is_abr_emissive ? eval_abr_emissive_linear(abr_srgb)
                                       : srgb_to_linear(abr_srgb);
        if (is_abr_emissive && u_scene.ambient_hd.a > 0.001) {
            float anim_t = u_scene.water_wet_time.z;
            vec3 crystal_emit = eval_hue_locked_crystal_emission(
                abr_srgb, 0.30, 0.80, 0.14, 0.32, anim_t);
            abr_lin += crystal_emit;
        }
        return vec4(abr_lin, base_srgb.a);
    }
    bool meta_is_water = ((meta_flags & 2u) != 0u);
    float actor_mode = u_scene.viewport_inv.w;
    float actor_mask = (actor_mode > 0.5) ? 1.0 : 0.0;
    float water_str = max(u_scene.water_wet_time.y, 0.0);
    float water_mask = 0.0;
    // An explicit floor takes priority over color heuristics on blue stone and ice.
    bool dry_floor = (meta_flags & 32u) != 0u && !meta_is_water;
    if (water_str > 0.001 && actor_mask < 0.5 && !dry_floor) {
        water_mask = meta_is_water ? max(eval_water_mask(base_srgb.rgb), 0.85) : eval_water_mask(base_srgb.rgb);
    }
    float extra_flags = (water_mask > 0.20) ? 2.0 : 0.0;
    out_receiver = build_receiver_output_flagged(base_srgb.a, extra_flags);

    vec3 base_lin = srgb_to_linear(base_srgb.rgb);
    vec3 emissive = vec3(0.0);
    if (u_scene.sun_emissive.a > 0.0) {
        vec4 bm = sample_brightmap(texel_uv);
        emissive += srgb_to_linear(bm.rgb) * bm.a * u_scene.sun_emissive.a;
    }
    if (u_scene.material_meta.z > 0.5) {
        vec4 em = sample_emissive_map(texel_uv);
        emissive += srgb_to_linear(em.rgb) * em.a * 1.15;
    }
    if (u_scene.ambient_hd.a <= 0.001) {
        float base_scale = max(u_scene.water_wet_time.w, 0.01);
        return vec4(base_lin * base_scale + emissive, base_srgb.a);
    }

    vec2 shaded_uv = texel_uv;
    vec3 n = length(v_normal) > 0.001 ? normalize(v_normal) : vec3(0.0, 1.0, 0.0);
    if (u_scene.material_meta.x > 0.5) {
        vec4 nm_sample = sample_normal_map(shaded_uv);
        // Subtle parallax micro-relief on close opaque world surfaces (never displaces sprite outlines).
        if ((meta_flags & 512u) != 0u && actor_mask < 0.5 && water_mask <= 0.02 && nm_sample.a < 0.995) {
            float height = clamp(nm_sample.a, 0.0, 1.0) - 0.5;
            vec3 pom_v = normalize(vec3(0.0, 0.42, 0.91));
            float graze_fade = smoothstep(0.25, 0.65, max(dot(n, pom_v), 0.0));
            vec2 pom_off = clamp(vec2(pom_v.x, pom_v.y) * (height * 0.35 * graze_fade), vec2(-0.5), vec2(0.5));
            vec2 candidate = texel_uv + pom_off;
            vec4 pom_albedo = tint * sample_albedo(candidate);
            if (pom_albedo.a > 0.5) {
                shaded_uv = candidate;
                base_lin = srgb_to_linear(pom_albedo.rgb);
                nm_sample = sample_normal_map(shaded_uv);
            }
        }
        vec3 nm = nm_sample.xyz * 2.0 - vec3(1.0);
        if (length(nm) > 0.05) {
            vec3 detail_n = normalize(vec3(nm.x, max(nm.z, 0.15), nm.y));
            // 4-ALU Reoriented Normal Mapping (Y-up frame) preserves geometric slope.
            vec3 t = n + vec3(0.0, 1.0, 0.0);
            vec3 u = vec3(-detail_n.x, detail_n.y, -detail_n.z);
            if (t.y > 0.001) {
                n = normalize(t * (dot(t, u) / t.y) - u);
            } else {
                n = detail_n;
            }
        }
    }

    float pbr_ao = 1.0;
    float authored_rough = -1.0;
    float authored_metal = 0.0;
    if (u_scene.material_meta.y > 0.5) {
        vec4 orm = sample_orm_map(shaded_uv);
        pbr_ao = clamp(orm.r, 0.25, 1.0);
        authored_rough = clamp(orm.g, 0.05, 1.0);
        authored_metal = clamp(orm.b, 0.0, 1.0);
    }

    vec2 frag_uv = gl_FragCoord.xy * u_scene.viewport_inv.xy;
    float aspect = max(u_scene.viewport_inv.z, 0.5);
    float wetness = clamp(u_scene.water_wet_time.x, 0.0, 1.0);
    float anim_t = u_scene.water_wet_time.z;
    float pbr_str = max(u_scene.gi_bounce_pbr.a, 0.0);
    float gi_str = clamp(u_scene.gi_sky_ground.a, 0.0, 1.0);

    float water_caustic = 0.0;
    float water_foam = 0.0;
    vec2 surface_world_xz = (v_world_pos.w > 0.5) ? (v_world_pos.xz * 1.25) : (texel_uv * 0.085);
    if (water_mask > 0.02) {
        // World-anchored + texel-locked domain-warped water currents (never pinned to viewport glass).
        vec2 caustic_coord = surface_world_xz;
        vec2 wave_pair = eval_water_currents(surface_world_xz, texel_uv, anim_t, caustic_coord);
        float w0 = wave_pair.x;
        float w1 = wave_pair.y;
        float ripple_amp = 0.065 * water_str * water_mask;
        n = normalize(n + vec3(w0 * ripple_amp, 0.0, w1 * ripple_amp));
        vec2 refr_off = clamp(vec2(w0, w1) * (0.28 * water_str * water_mask), vec2(-0.85), vec2(0.85));
        vec4 refr_srgb = tint * sample_albedo(texel_uv + refr_off);
        if (refr_srgb.a > 0.5 && eval_water_mask(refr_srgb.rgb) > 0.02) {
            base_lin = mix(base_lin, srgb_to_linear(refr_srgb.rgb), 0.24 * water_mask);
        }

        // 4-tap shoreline bank openness + subtle Beer-Lambert depth absorption.
        float bank_openness = (water_mask > 0.08) ? eval_shoreline_bank_openness(texel_uv) : 0.5;
        float base_luma = dot(base_srgb.rgb, vec3(0.2126, 0.7152, 0.0722));
        float water_depth = clamp(bank_openness * (0.42 + 0.58 * (1.0 - base_luma)), 0.0, 1.0);
        vec3 beer_trans = exp(-water_depth * vec3(0.32, 0.11, 0.05) * 1.8);
        vec3 deep_scatter = vec3(0.010, 0.044, 0.076) * water_depth;
        base_lin = mix(base_lin, base_lin * beer_trans + deep_scatter, 0.22 * water_mask * clamp(water_str, 0.0, 1.0));

        // World/texel-locked organic interference caustics strongest in sunlit shallows.
        float shallow_weight = mix(1.0, 0.38, water_depth);
        water_caustic = eval_fluid_caustic(caustic_coord, anim_t) * shallow_weight * water_str * water_mask;

        // Delicate world-anchored shoreline bank foam driven by 4-tap openness gradient.
        float bank_edge = smoothstep(0.04, 0.35, water_mask) * (1.0 - smoothstep(0.32, 0.82, bank_openness));
        float foam_wave = 0.55 + 0.45 * sin(caustic_coord.x * 2.9 + caustic_coord.y * 3.1 - anim_t * 2.8);
        water_foam = bank_edge * foam_wave * 0.14 * water_str;
    }

    vec3 dndx = dFdx(n);
    vec3 dndy = dFdy(n);
    float variance = min(dot(dndx, dndx) + dot(dndy, dndy), 0.18);
    vec3 view_dir = normalize(vec3(0.0, 0.42, 0.91));
    float base_rough = authored_rough > 0.0 ? authored_rough : mix(0.68, 0.12, water_mask);
    float roughness = mix(base_rough, 0.24, wetness * (1.0 - water_mask));
    float ndv = clamp(dot(n, view_dir), 0.0, 1.0);
    vec3 f0 = mix(vec3(0.04), base_lin, authored_metal);
    vec3 fresnel_rgb = f0 + (vec3(1.0) - f0) * pow(1.0 - ndv, 4.0);

    // Wet absorption darkens damp ground slightly before reflective specular/GI response.
    vec3 albedo_lin = base_lin * (1.0 - 0.12 * wetness * (1.0 - water_mask));

    // Directional sun wrap diffuse + PBR specular using a 1.00x convex ambient/sun partition.
    vec3 sun_dir = length(u_scene.sun_dir_gain.xyz) > 0.001
        ? normalize(u_scene.sun_dir_gain.xyz)
        : normalize(vec3(0.35, 0.85, 0.40));
    float sun_ndl = clamp(dot(n, sun_dir) * 0.55 + 0.45, 0.0, 1.0);
    vec3 sun_rad = u_scene.sun_emissive.rgb * u_scene.sun_dir_gain.w;
    vec3 base_diffuse = u_scene.ambient_hd.rgb * (0.72 * pbr_ao) + sun_rad * (sun_ndl * 0.28);
    vec3 spec_acc = vec3(0.0);
    if (pbr_str > 0.001 || water_mask > 0.02 || wetness > 0.02 || authored_rough > 0.0) {
        float spec_gain = max(max(pbr_str * 0.14, authored_metal * 0.30), max(water_mask * 0.20, wetness * 0.18));
        spec_acc += sun_rad * fresnel_rgb * eval_ggx_spec(n, sun_dir, view_dir, roughness, variance) * spec_gain;
    }

    // Non-emissive crystal dielectric Fresnel sheen on high-chroma translucent/faceted scenery
    // (zero emission, zero bloom, zero hue shift; preserves original vivid crystal palette).
    if (actor_mask < 0.5 && water_mask <= 0.02 && authored_metal < 0.25 && pbr_str > 0.001) {
        float srgb_peak = max(base_srgb.r, max(base_srgb.g, base_srgb.b));
        float srgb_min = min(base_srgb.r, min(base_srgb.g, base_srgb.b));
        float chroma = (srgb_peak - srgb_min) / max(srgb_peak, 1e-4);
        float facet_gate = smoothstep(0.34, 0.62, chroma) * smoothstep(0.42, 0.78, srgb_peak);
        if (facet_gate > 0.01) {
            float crystal_fresnel = pow(1.0 - ndv, 3.0);
            float crystal_spec = eval_ggx_spec(n, sun_dir, view_dir, 0.22, variance);
            vec3 hue_locked = mix(base_lin, sun_rad, 0.28);
            spec_acc += hue_locked * (crystal_spec * 0.055 + crystal_fresnel * 0.045) * facet_gate * pbr_str;
        }
    }

    // Unified per-pixel local point lights (world torches, spells, fireflies, impacts).
    vec3 local_diffuse = vec3(0.0);
    vec3 local_gi_bounce = vec3(0.0);
    for (int i = 0; i < 64; ++i) {
        float rad = u_scene.local_pos_rad[i].w;
        float lint = u_scene.local_col_int[i].w;
        if (rad <= 0.0001 || lint <= 0.0001) continue;
        vec2 delta = vec2((u_scene.local_pos_rad[i].x - frag_uv.x) * aspect,
                          u_scene.local_pos_rad[i].y - frag_uv.y);
        float dist = length(delta);
        if (dist >= rad) continue;
        float q = dist / rad;
        float q2 = q * q;
        float win = max(1.0 - q2, 0.0);
        vec3 lrgb = u_scene.local_col_int[i].rgb;
        float lpeak = max(lrgb.r, max(lrgb.g, lrgb.b));
        float lmin = min(lrgb.r, min(lrgb.g, lrgb.b));
        float lfocus = smoothstep(0.65, 0.95, (lpeak - lmin) / max(lpeak, 1e-4));
        float atten = ((win * win) / (1.0 + mix(2.5, 4.2, lfocus) * q2)) * lint;
        vec3 ldir = normalize(vec3(delta.x, 0.35, -delta.y));
        float l_ndl = clamp(dot(n, ldir) * 0.65 + 0.35, 0.0, 1.0);
        vec3 lcol = lrgb * atten;
        local_diffuse += lcol * l_ndl;
        local_gi_bounce += lcol * mix(0.075, 0.045, lfocus);
        if (pbr_str > 0.001 || water_mask > 0.02 || wetness > 0.02 || authored_rough > 0.0) {
            float lspec_gain = max(pbr_str * 0.14, max(water_mask * 0.22, wetness * 0.20));
            spec_acc += lcol * fresnel_rgb * eval_ggx_spec(n, ldir, view_dir, roughness, variance) * lspec_gain;
        }
    }

    // Restrained hemispheric GI sky-ground bounce (<= 0.08) + strict unlit gain cap (<= 1.05x).
    float hemi = clamp(n.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 gi_hemi = min(mix(u_scene.gi_bounce_pbr.rgb, u_scene.gi_sky_ground.rgb, hemi) * (gi_str * 0.08 * pbr_ao),
                       vec3(0.08));
    vec3 env_reflect = u_scene.gi_sky_ground.rgb * fresnel_rgb * max(water_mask * 0.18, wetness * 0.16);

    vec3 kD = (vec3(1.0) - clamp(fresnel_rgb, vec3(0.0), vec3(1.0))) * (1.0 - authored_metal);
    vec3 spec_shaped = spec_acc / (vec3(1.0) + spec_acc / vec3(0.12));
    vec3 caustic_tint = mix(sun_rad, base_lin * 1.35 + vec3(0.08, 0.14, 0.18), 0.45);
    vec3 cosmetic_lift =
        min(spec_shaped + env_reflect + caustic_tint * (water_caustic * 0.11) + vec3(water_foam), vec3(0.12));

    float albedo_peak = max(base_srgb.r, max(base_srgb.g, base_srgb.b));
    bool is_ink_or_transparent = (base_srgb.a < 0.5) || (albedo_peak < 0.08);
    if (is_ink_or_transparent) {
        cosmetic_lift = vec3(0.0);
    }

    vec3 kd_weight = mix(vec3(1.0), kD, clamp(pbr_str, 0.0, 1.0));
    vec3 base_mult = min((base_diffuse + gi_hemi) * kd_weight, vec3(1.05));
    vec3 local_mult = (local_diffuse + local_gi_bounce) * kd_weight;
    vec3 total_mult = base_mult + local_mult;
    total_mult = total_mult / (vec3(1.0) + max(total_mult - vec3(1.05), vec3(0.0)) * 0.85);
    if (actor_mask > 0.5) {
        vec3 max_mult = is_ink_or_transparent ? vec3(1.0) : vec3(1.04);
        total_mult = clamp(total_mult, vec3(0.84), max_mult);
        float max_actor_lift = is_ink_or_transparent ? 0.0 : min(0.015, 0.04 * albedo_peak);
        cosmetic_lift = min(cosmetic_lift, vec3(max_actor_lift));
    }

    vec3 lit = albedo_lin * total_mult + cosmetic_lift;
    lit = mix(base_lin, lit, u_scene.ambient_hd.a);

    float fog_depth = clamp(gl_FragCoord.z, 0.0, 1.0);
    vec2 mist_p = surface_world_xz * 0.42;
    float mist_wave = 0.85 + 0.15 * sin(mist_p.x * 1.35 + anim_t * 0.55 + sin(mist_p.y * 1.15 - anim_t * 0.35));
    float fog_factor = clamp(u_scene.weather_fog.a * mist_wave * mix(0.35, 1.0, fog_depth), 0.0, 0.60);
    vec3 fogged = mix(lit, u_scene.weather_fog.rgb, fog_factor);
    return vec4(fogged + emissive, base_srgb.a);
}
