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
    vec4 local_pos_rad[16];
    vec4 local_col_int[16];
    vec4 occlusion_reveal;  // x=mode(0..7), y=wall_opacity, z=rim_intensity, w=edge_softness
    vec4 material_meta;     // x=has_normal, y=has_orm, z=has_emissive, w=packed_receiver_flags
    vec4 battle_occlusion;  // x=is_battle, y=battle_side, z=focus_u, w=focus_v
    vec4 continuity_params; // x=ambient_scale, y=water_intensity, z=grade_strength, w=shadow_opacity
} u_scene;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 2) in vec3 v_normal;
layout(location = 0) out vec4 out_hdr;
layout(location = 1) out vec4 out_receiver;

vec4 build_receiver_output_flagged(float alpha, float extra_flags) {
    float actor_mode = u_scene.viewport_inv.w;
    float actor_mask = (actor_mode > 0.5 && alpha > 0.01) ? 1.0 : 0.0;
    float grounded_mask = (actor_mode > 0.5 && actor_mode < 1.5 && alpha > 0.01) ? 1.0 : 0.0;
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
    return pow(max(c, vec3(0.0)), vec3(2.2));
}

float eval_water_mask(vec3 c) {
    float cyan_excess = min(c.g, c.b) - c.r;
    float chroma = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
    float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
    return smoothstep(0.055, 0.135, cyan_excess) * smoothstep(0.18, 0.30, c.b) *
           smoothstep(0.07, 0.16, chroma) * smoothstep(0.06, 0.14, luma);
}

vec2 voronoi_hash22(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
}

// World-space Voronoi cellular distance ridge (F2 - F1) for organic intersecting water caustics.
float eval_voronoi_caustic(vec2 wp, float anim_t) {
    vec2 cell = floor(wp);
    vec2 f = fract(wp);
    float f1 = 8.0;
    float f2 = 8.0;
    for (int j = -1; j <= 1; ++j) {
        for (int i = -1; i <= 1; ++i) {
            vec2 g = vec2(float(i), float(j));
            vec2 rnd = voronoi_hash22(cell + g);
            vec2 pt = 0.5 + 0.42 * sin(anim_t * 1.35 + 6.2831853 * rnd);
            vec2 diff = g + pt - f;
            float d = length(diff);
            if (d < f1) {
                f2 = f1;
                f1 = d;
            } else if (d < f2) {
                f2 = d;
            }
        }
    }
    float ridge = clamp(1.0 - (f2 - f1) * 1.55, 0.0, 1.0);
    return pow(ridge, 3.0);
}

// 8-tap radial shoreline bank openness probe in texel space (0 = tight shoreline bank, 1 = deep open water).
float eval_shoreline_bank_openness(vec2 texel_uv) {
    const vec2 kDirs[8] = vec2[8](
        vec2(1.0, 0.0), vec2(0.7071, 0.7071), vec2(0.0, 1.0), vec2(-0.7071, 0.7071),
        vec2(-1.0, 0.0), vec2(-0.7071, -0.7071), vec2(0.0, -1.0), vec2(0.7071, -0.7071)
    );
    float water_hits = 0.0;
    for (int k = 0; k < 8; ++k) {
        vec4 tap = sample_albedo(texel_uv + kDirs[k] * 3.5);
        if (tap.a > 0.25) {
            water_hits += eval_water_mask(tap.rgb);
        }
    }
    return clamp(water_hits * 0.125, 0.0, 1.0);
}

float eval_ggx_spec(vec3 n, vec3 l, vec3 v, float roughness) {
    vec3 h = normalize(l + v);
    float ndh = max(dot(n, h), 0.0);
    float a = max(roughness * roughness, 0.02);
    float a2 = a * a;
    float denom = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / max(3.14159265 * denom * denom, 0.001);
}

vec4 shade_hd_lit(vec4 base_srgb, vec2 texel_uv) {
    if (base_srgb.a <= 0.01) discard;
    uint meta_flags = uint(max(u_scene.material_meta.w, 0.0) + 0.5);
    bool meta_is_water = ((meta_flags & 2u) != 0u);
    float actor_mode = u_scene.viewport_inv.w;
    float actor_mask = (actor_mode > 0.5) ? 1.0 : 0.0;
    float water_str = max(u_scene.water_wet_time.y, 0.0);
    float water_mask = 0.0;
    if (water_str > 0.001 && actor_mask < 0.5) {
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
        emissive += srgb_to_linear(em.rgb) * em.a * 2.5;
    }
    if (u_scene.ambient_hd.a <= 0.001) {
        float base_scale = max(u_scene.water_wet_time.w, 0.01);
        return vec4(base_lin * base_scale + emissive, base_srgb.a);
    }

    vec3 n = length(v_normal) > 0.001 ? normalize(v_normal) : vec3(0.0, 1.0, 0.0);
    if (u_scene.material_meta.x > 0.5) {
        vec3 nm = sample_normal_map(texel_uv).xyz * 2.0 - vec3(1.0);
        if (length(nm) > 0.05) {
            vec3 detail_n = normalize(vec3(nm.x, max(nm.z, 0.15), nm.y));
            n = normalize(mix(n, detail_n, 0.75));
        }
    }

    float pbr_ao = 1.0;
    float authored_rough = -1.0;
    float authored_metal = 0.0;
    if (u_scene.material_meta.y > 0.5) {
        vec4 orm = sample_orm_map(texel_uv);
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
    if (water_mask > 0.02) {
        vec2 flow = vec2(0.80, 0.35) * anim_t;
        vec2 wp = frag_uv * vec2(18.0 * aspect, 18.0);
        // Multi-octave water currents + clamped shoreline refraction offset.
        float w0 = sin(wp.x * 2.6 + wp.y * 1.4 + flow.x * 2.1) + 0.5 * sin(wp.x * 5.4 - wp.y * 3.6 + flow.y * 3.4);
        float w1 = cos(wp.x * 1.8 - wp.y * 3.2 + flow.x * 2.7) + 0.5 * cos(wp.x * 4.2 + wp.y * 5.8 - flow.y * 2.8);
        float ripple_amp = 0.075 * water_str * water_mask;
        n = normalize(n + vec3(w0 * ripple_amp, 0.0, w1 * ripple_amp));
        vec2 refr_off = clamp(vec2(w0, w1) * (0.45 * water_str * water_mask), vec2(-1.2), vec2(1.2));
        vec4 refr_srgb = sample_albedo(texel_uv + refr_off);
        if (refr_srgb.a > 0.5 && eval_water_mask(refr_srgb.rgb) > 0.02) {
            base_lin = mix(base_lin, srgb_to_linear(refr_srgb.rgb), 0.35 * water_mask);
        }

        // 8-tap shoreline bank openness + Beer-Lambert spectral depth absorption.
        float bank_openness = eval_shoreline_bank_openness(texel_uv);
        float base_luma = dot(base_srgb.rgb, vec3(0.2126, 0.7152, 0.0722));
        float water_depth = clamp(bank_openness * (0.42 + 0.58 * (1.0 - base_luma)), 0.0, 1.0);
        vec3 beer_trans = exp(-water_depth * vec3(0.42, 0.14, 0.06) * 2.6);
        vec3 deep_scatter = vec3(0.012, 0.052, 0.088) * water_depth;
        base_lin = mix(base_lin, base_lin * beer_trans + deep_scatter, 0.52 * water_mask * clamp(water_str, 0.0, 1.0));

        // Dual-layer world-space Voronoi cellular caustics strongest in sunlit shallows.
        float vor_a = eval_voronoi_caustic(wp * 0.65 + flow * 0.45, anim_t);
        float vor_b = eval_voronoi_caustic(wp * 1.15 - flow.yx * 0.38, anim_t * 1.25);
        float shallow_weight = mix(1.0, 0.38, water_depth);
        water_caustic = clamp(vor_a * 0.68 + vor_b * 0.52, 0.0, 1.0) * shallow_weight * water_str * water_mask;

        // Shoreline bank foam driven by 8-tap openness gradient.
        float bank_edge = smoothstep(0.04, 0.35, water_mask) * (1.0 - smoothstep(0.32, 0.82, bank_openness));
        float foam_wave = 0.55 + 0.45 * sin(wp.x * 3.8 + wp.y * 4.2 - anim_t * 3.1);
        water_foam = bank_edge * foam_wave * 0.26 * water_str;
    }

    vec3 view_dir = normalize(vec3(0.0, 0.42, 0.91));
    float base_rough = authored_rough > 0.0 ? authored_rough : mix(0.68, 0.12, water_mask);
    float roughness = mix(base_rough, 0.24, wetness * (1.0 - water_mask));
    float ndv = clamp(dot(n, view_dir), 0.0, 1.0);
    vec3 f0 = mix(vec3(0.04), base_lin, authored_metal);
    vec3 fresnel_rgb = f0 + (vec3(1.0) - f0) * pow(1.0 - ndv, 4.0);

    // Wet absorption darkens damp ground slightly before reflective specular/GI response.
    vec3 albedo_lin = base_lin * (1.0 - 0.12 * wetness * (1.0 - water_mask));

    // Directional sun wrap diffuse + PBR specular.
    vec3 sun_dir = length(u_scene.sun_dir_gain.xyz) > 0.001
        ? normalize(u_scene.sun_dir_gain.xyz)
        : normalize(vec3(0.35, 0.85, 0.40));
    float sun_ndl = clamp(dot(n, sun_dir) * 0.55 + 0.45, 0.0, 1.0);
    vec3 sun_rad = u_scene.sun_emissive.rgb * u_scene.sun_dir_gain.w;
    vec3 diffuse_acc = u_scene.ambient_hd.rgb * pbr_ao + sun_rad * (sun_ndl * 0.65);
    vec3 spec_acc = vec3(0.0);
    if (pbr_str > 0.001 || water_mask > 0.02 || wetness > 0.02 || authored_rough > 0.0) {
        float spec_gain = max(max(pbr_str * 0.16, authored_metal * 0.35), max(water_mask * 0.34, wetness * 0.22));
        spec_acc += sun_rad * fresnel_rgb * eval_ggx_spec(n, sun_dir, view_dir, roughness) * spec_gain;
    }

    // Unified per-pixel local point lights (world torches, spells, fireflies, impacts).
    vec3 local_gi_bounce = vec3(0.0);
    for (int i = 0; i < 16; ++i) {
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
        float atten = ((win * win) / (1.0 + 2.5 * q2)) * lint;
        vec3 ldir = normalize(vec3(delta.x, 0.35, -delta.y));
        float l_ndl = clamp(dot(n, ldir) * 0.65 + 0.35, 0.0, 1.0);
        vec3 lcol = u_scene.local_col_int[i].rgb * atten;
        diffuse_acc += lcol * l_ndl;
        local_gi_bounce += lcol * 0.22;
        if (pbr_str > 0.001 || water_mask > 0.02 || wetness > 0.02 || authored_rough > 0.0) {
            float lspec_gain = max(pbr_str * 0.20, max(water_mask * 0.42, wetness * 0.28));
            spec_acc += lcol * fresnel_rgb * eval_ggx_spec(n, ldir, view_dir, roughness) * lspec_gain;
        }
    }

    // Hemispheric Radiance Cascades / GI sky-ground bounce + planar sky/wet reflection.
    float hemi = clamp(n.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 gi_hemi = mix(u_scene.gi_bounce_pbr.rgb, u_scene.gi_sky_ground.rgb, hemi) * (gi_str * 0.38 * pbr_ao);
    vec3 env_reflect = u_scene.gi_sky_ground.rgb * fresnel_rgb * max(water_mask * 0.46, wetness * 0.26);

    vec3 cosmetic_lift =
        min(spec_acc + env_reflect + sun_rad * (water_caustic * 0.28) + vec3(water_foam), vec3(0.52));
    vec3 total_mult = diffuse_acc + gi_hemi + local_gi_bounce;
    if (actor_mask > 0.5) {
        float albedo_peak = max(base_srgb.r, max(base_srgb.g, base_srgb.b));
        bool is_ink_or_transparent = (base_srgb.a < 0.5) || (albedo_peak < 0.08);
        vec3 max_mult = is_ink_or_transparent ? vec3(1.0) : vec3(1.22);
        total_mult = clamp(total_mult, vec3(0.55), max_mult);
        float max_actor_lift = is_ink_or_transparent ? 0.0 : min(0.025, 0.06 * albedo_peak);
        cosmetic_lift = min(cosmetic_lift, vec3(max_actor_lift));
    }

    vec3 lit = albedo_lin * total_mult + cosmetic_lift;
    lit = mix(base_lin, lit, u_scene.ambient_hd.a);

    float fog_depth = clamp(gl_FragCoord.z, 0.0, 1.0);
    float mist_wave = 0.85 + 0.15 * sin(frag_uv.x * 6.5 * aspect + anim_t * 0.55 + sin(frag_uv.y * 4.0 - anim_t * 0.35));
    float fog_factor = clamp(u_scene.weather_fog.a * mist_wave * mix(0.35, 1.0, fog_depth), 0.0, 0.60);
    vec3 fogged = mix(lit, u_scene.weather_fog.rgb, fog_factor);
    return vec4(fogged + emissive, base_srgb.a);
}
