#version 450
layout(set = 2, binding = 0) uniform sampler2D u_albedo;
layout(set = 2, binding = 1) uniform sampler2D u_brightmap;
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
} u_scene;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 2) in vec3 v_normal;
layout(location = 0) out vec4 out_hdr;
layout(location = 1) out vec4 out_receiver;

vec4 build_receiver_output(float alpha) {
    float actor_mode = u_scene.viewport_inv.w;
    float actor_mask = (actor_mode > 0.5 && alpha > 0.01) ? 1.0 : 0.0;
    float grounded_mask = (actor_mode > 0.5 && actor_mode < 1.5 && alpha > 0.01) ? 1.0 : 0.0;
    float view_depth = max(clamp(gl_FragCoord.z, 0.0, 1.0), 1e-4);
    return vec4(view_depth, grounded_mask, 0.0, actor_mask);
}

vec4 sample_albedo(vec2 texel_uv) {
    return texture(u_albedo, texel_uv / vec2(textureSize(u_albedo, 0)));
}

vec4 sample_brightmap(vec2 texel_uv) {
    return texture(u_brightmap, texel_uv / vec2(textureSize(u_albedo, 0)));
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
    out_receiver = build_receiver_output(base_srgb.a);
    float actor_mask = out_receiver.a;
    vec3 base_lin = srgb_to_linear(base_srgb.rgb);
    vec3 emissive = vec3(0.0);
    if (u_scene.sun_emissive.a > 0.0) {
        vec4 bm = sample_brightmap(texel_uv);
        emissive = srgb_to_linear(bm.rgb) * bm.a * u_scene.sun_emissive.a;
    }
    if (u_scene.ambient_hd.a <= 0.001) {
        float base_scale = max(u_scene.water_wet_time.w, 0.01);
        return vec4(base_lin * base_scale + emissive, base_srgb.a);
    }

    vec3 n = length(v_normal) > 0.001 ? normalize(v_normal) : vec3(0.0, 1.0, 0.0);
    vec2 frag_uv = gl_FragCoord.xy * u_scene.viewport_inv.xy;
    float aspect = max(u_scene.viewport_inv.z, 0.5);
    float wetness = clamp(u_scene.water_wet_time.x, 0.0, 1.0);
    float water_str = max(u_scene.water_wet_time.y, 0.0);
    float anim_t = u_scene.water_wet_time.z;
    float pbr_str = max(u_scene.gi_bounce_pbr.a, 0.0);
    float gi_str = clamp(u_scene.gi_sky_ground.a, 0.0, 1.0);

    float water_mask = (water_str > 0.001 && actor_mask < 0.5) ? eval_water_mask(base_srgb.rgb) : 0.0;
    float water_caustic = 0.0;
    float water_foam = 0.0;
    if (water_mask > 0.02) {
        vec2 flow = vec2(0.80, 0.35) * anim_t;
        vec2 wp = frag_uv * vec2(42.0 * aspect, 42.0);
        // Multi-octave water currents + clamped shoreline refraction offset.
        float w0 = sin(wp.x * 1.3 + wp.y * 0.7 + flow.x * 2.1) + 0.5 * sin(wp.x * 2.7 - wp.y * 1.8 + flow.y * 3.4);
        float w1 = cos(wp.x * 0.9 - wp.y * 1.6 + flow.x * 2.7) + 0.5 * cos(wp.x * 2.1 + wp.y * 2.9 - flow.y * 2.8);
        float ripple_amp = 0.075 * water_str * water_mask;
        n = normalize(n + vec3(w0 * ripple_amp, 0.0, w1 * ripple_amp));
        vec2 refr_off = clamp(vec2(w0, w1) * (0.45 * water_str * water_mask), vec2(-1.2), vec2(1.2));
        vec4 refr_srgb = sample_albedo(texel_uv + refr_off);
        if (refr_srgb.a > 0.5 && eval_water_mask(refr_srgb.rgb) > 0.02) {
            base_lin = mix(base_lin, srgb_to_linear(refr_srgb.rgb), 0.35 * water_mask);
        }
        // Dual-layer animated caustics + shoreline foam along water-edge transition.
        float c0 = sin(wp.x * 1.7 + wp.y * 1.1 + flow.x * 2.4);
        float c1 = sin(wp.x * 1.2 - wp.y * 1.9 - flow.y * 2.6);
        float c2 = cos(wp.x * 2.3 - wp.y * 1.4 + flow.x * 1.8);
        water_caustic = pow(clamp(0.5 + 0.35 * (c0 * c1) + 0.15 * c2, 0.0, 1.0), 3.0) * water_str * water_mask;
        float shore_band = smoothstep(0.02, 0.28, water_mask) * (1.0 - smoothstep(0.45, 0.85, water_mask));
        float foam_wave = 0.55 + 0.45 * sin(wp.x * 1.9 + wp.y * 2.2 - anim_t * 3.1);
        water_foam = shore_band * foam_wave * 0.24 * water_str;
    }

    vec3 view_dir = normalize(vec3(0.0, 0.42, 0.91));
    float base_rough = mix(0.68, 0.12, water_mask);
    float roughness = mix(base_rough, 0.24, wetness * (1.0 - water_mask));
    float ndv = clamp(dot(n, view_dir), 0.0, 1.0);
    float fresnel = 0.04 + 0.96 * pow(1.0 - ndv, 4.0);

    // Wet absorption darkens damp ground slightly before reflective specular/GI response.
    vec3 albedo_lin = base_lin * (1.0 - 0.12 * wetness * (1.0 - water_mask));

    // Directional sun wrap diffuse + PBR specular.
    vec3 sun_dir = length(u_scene.sun_dir_gain.xyz) > 0.001
        ? normalize(u_scene.sun_dir_gain.xyz)
        : normalize(vec3(0.35, 0.85, 0.40));
    float sun_ndl = clamp(dot(n, sun_dir) * 0.55 + 0.45, 0.0, 1.0);
    vec3 sun_rad = u_scene.sun_emissive.rgb * u_scene.sun_dir_gain.w;
    vec3 diffuse_acc = u_scene.ambient_hd.rgb + sun_rad * (sun_ndl * 0.65);
    vec3 spec_acc = vec3(0.0);
    if (pbr_str > 0.001 || water_mask > 0.02 || wetness > 0.02) {
        float spec_gain = max(pbr_str * 0.16, max(water_mask * 0.34, wetness * 0.22));
        spec_acc += sun_rad * eval_ggx_spec(n, sun_dir, view_dir, roughness) * spec_gain;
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
        if (pbr_str > 0.001 || water_mask > 0.02 || wetness > 0.02) {
            float lspec_gain = max(pbr_str * 0.20, max(water_mask * 0.42, wetness * 0.28));
            spec_acc += lcol * eval_ggx_spec(n, ldir, view_dir, roughness) * lspec_gain;
        }
    }

    // Hemispheric Radiance Cascades / GI sky-ground bounce + wet/water sky reflection.
    float hemi = clamp(n.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 gi_hemi = mix(u_scene.gi_bounce_pbr.rgb, u_scene.gi_sky_ground.rgb, hemi) * (gi_str * 0.38);
    vec3 env_reflect = u_scene.gi_sky_ground.rgb * fresnel * max(water_mask * 0.42, wetness * 0.24);

    vec3 cosmetic_lift =
        min(spec_acc + env_reflect + sun_rad * (water_caustic * 0.24) + vec3(water_foam), vec3(0.48));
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
