#version 450
#include "common/color.glsl"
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
    vec4 material_meta;     // x=normal (0 absent, 1 XYZ, 2 XY), y=has_orm, z=has_emissive, w=packed_receiver_flags
    vec4 battle_occlusion;  // x=is_battle, y=battle_side, z=focus_u, w=focus_v
    vec4 continuity_params; // x=ambient_scale, y=water_intensity, z=grade_strength, w=shadow_opacity
    vec4 eye_near;
    vec4 right_half_focal;
    vec4 up_half_focal;
    vec4 forward_far;
} u_scene;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 2) in vec3 v_normal;
layout(location = 3) in vec4 v_world_pos;
layout(location = 0) out vec4 out_hdr;
layout(location = 1) out vec4 out_receiver;

vec4 build_receiver_output(float alpha) {
    float actor_mode = u_scene.viewport_inv.w;
    float actor_mask = (actor_mode > 0.5 && alpha > 0.01) ? 1.0 : 0.0;
    float grounded_mask = (actor_mode > 0.5 && actor_mode < 1.5) ? smoothstep(0.15, 0.65, alpha) : 0.0;
    float view_depth = max(clamp(gl_FragCoord.z, 0.0, 1.0), 1e-4);
    uint base_flags = uint(max(u_scene.material_meta.w, 0.0) + 0.5);
    return vec4(view_depth, grounded_mask, float(base_flags & 127u), actor_mask);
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

bool palette_blend() {
    return (uint(u_scene.material_meta.w + 0.5) & 1024u) != 0u;
}

vec3 scene_color(vec3 linear_rgb) {
    return palette_blend() ? linear_to_srgb(linear_rgb) : linear_rgb;
}

// The 244..330 degree hue sector excludes blue water, cyan light and red spell effects.
bool violet_pigment(vec3 c) {
    float red = c.r - c.g;
    float blue = c.b - c.g;
    return blue > 0.0 && red * 15.0 >= blue && blue * 2.0 >= red;
}

float emission_pulse(float time_sec) {
    return time_sec > 0.0 ? 0.94 + 0.06 * sin(time_sec * 0.30 * 6.28318530718) : 1.0;
}

// HDR effects retain their overbright response without clamping the destination to palette white.
vec3 effect_radiance(vec3 pigment, bool glow) {
    vec3 radiance = pow(pigment, vec3(1.25)) * 1.15;
    if (!glow) return radiance;
    float peak = max(pigment.r, max(pigment.g, pigment.b));
    float chroma = peak - min(pigment.r, min(pigment.g, pigment.b));
    float w = smoothstep(0.30, 0.80, peak) * smoothstep(0.14, 0.32, chroma);
    if (w <= 0.01) return radiance;
    return radiance + (pigment / max(peak, 1e-4)) * (0.32 * w * emission_pulse(u_scene.water_wet_time.z));
}

vec3 eval_hue_locked_crystal_emission(vec3 pigment, float time_sec) {
    float peak = max(pigment.r, pigment.b);
    float weight = smoothstep(0.015, 0.09, peak - pigment.g);
    float lift = min(peak * 0.08 * weight * emission_pulse(time_sec), 1.0 - peak);
    return (pigment / max(peak, 1e-4)) * lift;
}

// Dynamic triangles and billboards arrive preprojected. Invert their hardware
// depth with the same basis as the retained mesh vertex shader.
vec3 receiver_world_position() {
    if (v_world_pos.w > 0.5) return v_world_pos.xyz;
    vec2 offset = (v_world_pos.xy - 0.5) * vec2(1.0, -1.0);
    float near_p = u_scene.eye_near.w;
    float far_p = u_scene.forward_far.w;
    float depth = near_p * far_p / (far_p - gl_FragCoord.z * (far_p - near_p));
    vec3 ray = u_scene.forward_far.xyz
             + u_scene.right_half_focal.xyz * (offset.x / u_scene.right_half_focal.w)
             + u_scene.up_half_focal.xyz * (offset.y / u_scene.up_half_focal.w);
    return u_scene.eye_near.xyz + ray * depth;
}

// Vertex normals cross the mesh ABI without tangents. Recover the sampled
// triangle's U axis and handedness, including mirrored atlas regions.
vec3 mapped_world_normal(vec3 receiver, vec2 texel_uv, vec3 n, vec3 detail) {
    vec3 dx = dFdx(receiver), dy = dFdy(receiver);
    vec2 ux = dFdx(texel_uv), uy = dFdy(texel_uv);
    float det = ux.x * uy.y - ux.y * uy.x;
    vec3 t = dx * uy.y - dy * ux.y;
    vec3 b = dy * ux.x - dx * uy.x;
    t -= n * dot(t, n);
    // Constant UVs and neutral billboard normals can collapse a basis axis.
    float handed = dot(cross(n, t), b);
    if (det * det <= 1e-8 * dot(ux, ux) * dot(uy, uy) ||
        handed * handed <= 1e-8 * dot(t, t) * dot(b, b)) return vec3(0.0);
    t = normalize(t) * sign(det);
    b = cross(n, t) * sign(handed);
    return t * detail.x + b * detail.y + n * detail.z;
}

// Two swells and a shorter crest move in world space, independently of animated
// atlas slots. Fade subpixel crests and leave alpha, palette and shore texels intact.
vec3 water_surface(vec3 pigment, float strength, vec2 texel_uv, bool painted) {
    vec2 p = receiver_world_position().xz;
    float t = u_scene.water_wet_time.z;
    vec2 waves = vec2(dot(p, vec2(1.34, 0.57)), dot(p, vec2(-0.74, 2.12)));
    float ridge = dot(p, vec2(3.47, 5.31));
    if (painted) {
        // Painter-ordered surfaces lack world-space depth. Follow their own
        // swatches rather than moving a screen-sized highlight across the scene.
        waves = texel_uv * (6.28318530718 / 16.0);
        ridge = waves.x + waves.y;
    }
    vec2 swell = sin(waves + vec2(1.12, -1.48) * t);
    float phase = ridge + 1.75 * swell.x + 1.16 * swell.y - 2.34 * t;
    float detail = 1.0 - smoothstep(1.0, 3.14, fwidth(phase));
    float crest = smoothstep(0.48, 1.0, sin(phase)) - 0.23;
    float response = dot(swell, vec2(0.050, 0.035)) + detail * crest * 0.13;
    // With relighting disabled the authored crest is the upper bound.
    if (u_scene.ambient_hd.a <= 0.001) response = min(response, 0.0);
    float peak = max(pigment.r, max(pigment.g, pigment.b));
    return pigment * min(1.0 + response * min(strength, 1.6), 1.0 / max(peak, 1e-4));
}

vec4 shade_hd_lit(vec4 base_srgb, vec2 texel_uv) {
    if (base_srgb.a <= 0.01) discard;
    uint meta_flags = uint(max(u_scene.material_meta.w, 0.0) + 0.5);
    bool is_abr_emissive = ((meta_flags & 128u) != 0u);
    bool is_abr_subtractive = ((meta_flags & 256u) != 0u);
    bool meta_is_water = ((meta_flags & 2u) != 0u);
    float water_str = u_scene.water_wet_time.y;
    if (meta_is_water && water_str > 0.001 && u_scene.eye_near.w > 0.0) {
        base_srgb.rgb = water_surface(base_srgb.rgb, water_str, texel_uv, (meta_flags & 2048u) != 0u);
    }
    if (is_abr_emissive || is_abr_subtractive) {
        // B + F and B + F/4 blend in palette space. The lighting pass decodes the sum once.
        vec3 pigment = clamp(base_srgb.rgb, vec3(0.0), vec3(1.0));
        bool glow = !meta_is_water && u_scene.ambient_hd.a > 0.001;
        if (!palette_blend()) {
            out_receiver = vec4(0.0);
            return vec4(is_abr_emissive ? effect_radiance(pigment, glow) : srgb_to_linear(pigment), base_srgb.a);
        }
        if (is_abr_emissive && glow && violet_pigment(pigment)) {
            pigment += eval_hue_locked_crystal_emission(pigment, u_scene.water_wet_time.z);
        }
        out_receiver = is_abr_emissive ? vec4(0.0, 0.0, kAdditiveLayer, 1.0) : vec4(0.0);
        return vec4(pigment, base_srgb.a);
    }
    float actor_mode = u_scene.viewport_inv.w;
    float actor_mask = (actor_mode > 0.5) ? 1.0 : 0.0;
    out_receiver = build_receiver_output(base_srgb.a);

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
        return vec4(scene_color(base_lin * base_scale + emissive), base_srgb.a);
    }

    vec2 shaded_uv = texel_uv;
    vec3 n = length(v_normal) > 0.001 ? normalize(v_normal) : vec3(0.0, 1.0, 0.0);
    // Preprojected flat artwork uses a placeholder up normal and a fixed viewing angle.
    bool projected = u_scene.eye_near.w > 0.0 && gl_FragCoord.z > 0.0;
    bool receives_light = projected && u_scene.local_pos_rad[0].w > 0.0;
    bool mesh_view = projected && actor_mask < 0.5 &&
                     (v_world_pos.w > 0.5 || dot(v_normal.xz, v_normal.xz) > 1e-6);
    bool mapped = projected && actor_mask < 0.5 && u_scene.material_meta.x > 0.5;
    vec3 receiver = (mesh_view || receives_light || mapped) ? receiver_world_position() : vec3(0.0);
    vec3 mapped_n = vec3(0.0);
    float mipVariance = 0.0;
    if (u_scene.material_meta.x > 0.5) {
        vec4 nm_sample = sample_normal_map(shaded_uv);
        // Subtle parallax micro-relief on close opaque world surfaces (never displaces sprite outlines).
        if ((meta_flags & 512u) != 0u && actor_mask < 0.5 && !meta_is_water && nm_sample.a < 0.995) {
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
        bool normal_xy = u_scene.material_meta.x > 1.5;
        // Only a filtered XYZ mip encodes angular variance in its length.
        float lod = textureQueryLod(u_normal_map, texel_uv / vec2(textureSize(u_albedo, 0))).x;
        if (!normal_xy && lod > 0.0) {
            float meanLength = clamp(length(nm), 1e-4, 1.0);
            mipVariance = (1.0 - meanLength) / meanLength;
        }
        if (normal_xy) nm.z = sqrt(max(1.0 - dot(nm.xy, nm.xy), 0.0));
        vec3 detail = normalize(vec3(nm.xy, normal_xy ? nm.z : max(nm.z, 0.15)));
        if (mapped) mapped_n = mapped_world_normal(receiver, texel_uv, n, detail);
        if (length(nm) > 0.05) {
            vec3 detail_n = detail.xzy;
            // 4-ALU Reoriented Normal Mapping (Y-up frame) preserves geometric slope.
            vec3 t = n + vec3(0.0, 1.0, 0.0);
            vec3 u = vec3(-detail_n.x, detail_n.y, -detail_n.z);
            if (t.y > 0.001) {
                n = normalize(t * (dot(t, u) / t.y) - u);
            } else {
                n = detail_n;
            }
        } else {
            mapped_n = vec3(0.0);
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

    float wetness = meta_is_water ? 0.0 : clamp(u_scene.water_wet_time.x, 0.0, 1.0);
    float anim_t = u_scene.water_wet_time.z;
    float pbr_str = max(u_scene.gi_bounce_pbr.a, 0.0);
    float gi_str = clamp(u_scene.gi_sky_ground.a, 0.0, 1.0);

    vec2 surface_world_xz = (v_world_pos.w > 0.5) ? (v_world_pos.xz * 1.25) : (texel_uv * 0.085);

    // Estimate roughness before using the derivative frame. Higher-order
    // derivatives of the recovered axes are undefined.
    vec3 dndx = dFdx(n);
    vec3 dndy = dFdy(n);
    float dsum = dot(dndx, dndx) + dot(dndy, dndy);
    float variance = min(0.25 * dsum + 2.0 * mipVariance, 0.18);
    if (dot(mapped_n, mapped_n) > 0.0) {
        n = mapped_n;
        mesh_view = true;
    }
    vec3 view_dir = normalize(mesh_view ? u_scene.eye_near.xyz - receiver : vec3(0.0, 0.42, 0.91));
    float base_rough = authored_rough > 0.0 ? authored_rough : 0.68;
    float roughness = mix(base_rough, 0.24, wetness);
    float ndv = clamp(dot(n, view_dir), 0.0, 1.0);
    vec3 f0 = mix(vec3(0.04), base_lin, authored_metal);
    vec3 fresnel_rgb = f0 + (vec3(1.0) - f0) * pow(1.0 - ndv, 4.0);

    // Wet absorption darkens damp ground slightly before reflective specular/GI response.
    vec3 albedo_lin = base_lin * (1.0 - 0.12 * wetness);

    // Directional sun wrap diffuse + PBR specular using a 1.00x convex ambient/sun partition.
    vec3 sun_dir = length(u_scene.sun_dir_gain.xyz) > 0.001
        ? normalize(u_scene.sun_dir_gain.xyz)
        : normalize(vec3(0.35, 0.85, 0.40));
    float sun_ndl = clamp(dot(n, sun_dir) * 0.55 + 0.45, 0.0, 1.0);
    vec3 sun_rad = u_scene.sun_emissive.rgb * u_scene.sun_dir_gain.w;
    vec3 base_diffuse = u_scene.ambient_hd.rgb * (0.72 * pbr_ao) + sun_rad * (sun_ndl * 0.28);
    vec3 spec_acc = vec3(0.0);
    if (!meta_is_water && (pbr_str > 0.001 || wetness > 0.02 || authored_rough > 0.0)) {
        float spec_gain = max(max(pbr_str * 0.14, authored_metal * 0.30), wetness * 0.18);
        spec_acc += sun_rad * fresnel_rgb * eval_ggx_spec(n, sun_dir, view_dir, roughness, variance) * spec_gain;
    }

    // Non-emissive crystal dielectric Fresnel sheen on high-chroma translucent/faceted scenery
    // (zero emission, zero bloom, zero hue shift; preserves original vivid crystal palette).
    if (actor_mask < 0.5 && !meta_is_water && authored_metal < 0.25 && pbr_str > 0.001) {
        float srgb_peak = max(base_srgb.r, max(base_srgb.g, base_srgb.b));
        float srgb_min = min(base_srgb.r, min(base_srgb.g, base_srgb.b));
        float chroma = (srgb_peak - srgb_min) / max(srgb_peak, 1e-4);
        float facet_gate = smoothstep(0.34, 0.62, chroma) * smoothstep(0.42, 0.78, srgb_peak);
        if (facet_gate > 0.01) {
            float crystal_fresnel = pow(1.0 - ndv, 3.0);
            float crystal_spec = eval_ggx_spec(n, sun_dir, view_dir, 0.22, variance);
            vec3 sheen = violet_pigment(base_srgb.rgb) ? base_lin * dot(sun_rad, vec3(0.2126, 0.7152, 0.0722))
                                                       : mix(base_lin, sun_rad, 0.28);
            spec_acc += sheen * (crystal_spec * 0.055 + crystal_fresnel * 0.045) * facet_gate * pbr_str;
        }
    }

    // Unified per-pixel local point lights (world torches, spells, fireflies, impacts).
    vec3 local_diffuse = vec3(0.0);
    vec3 local_gi_bounce = vec3(0.0);
    for (int i = 0; receives_light && i < 64; ++i) {
        float rad = u_scene.local_pos_rad[i].w;
        if (rad <= 0.0) break;
        float lint = u_scene.local_col_int[i].w;
        vec3 delta = (u_scene.local_pos_rad[i].xyz - receiver) / rad;
        float q2 = dot(delta, delta);
        if (q2 >= 1.0) continue;
        float win = max(1.0 - q2, 0.0);
        vec3 lrgb = u_scene.local_col_int[i].rgb;
        float lpeak = max(lrgb.r, max(lrgb.g, lrgb.b));
        float lmin = min(lrgb.r, min(lrgb.g, lrgb.b));
        float lfocus = smoothstep(0.65, 0.95, (lpeak - lmin) / max(lpeak, 1e-4));
        float atten = ((win * win) / (1.0 + mix(2.5, 4.2, lfocus) * q2)) * lint;
        vec3 ldir = q2 > 1e-8 ? delta * inversesqrt(q2) : n;
        float l_ndl = clamp(dot(n, ldir) * 0.65 + 0.35, 0.0, 1.0);
        vec3 lcol = lrgb * atten;
        local_diffuse += lcol * l_ndl;
        local_gi_bounce += lcol * mix(0.075, 0.045, lfocus);
        if (!meta_is_water && (pbr_str > 0.001 || wetness > 0.02 || authored_rough > 0.0)) {
            float lspec_gain = max(pbr_str * 0.14, wetness * 0.20);
            spec_acc += lcol * fresnel_rgb * eval_ggx_spec(n, ldir, view_dir, roughness, variance) * lspec_gain;
        }
    }

    // Restrained hemispheric GI sky-ground bounce (<= 0.08) + strict unlit gain cap (<= 1.05x).
    float hemi = clamp(n.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 gi_hemi = min(mix(u_scene.gi_bounce_pbr.rgb, u_scene.gi_sky_ground.rgb, hemi) * (gi_str * 0.08 * pbr_ao),
                       vec3(0.08));
    vec3 env_reflect = u_scene.gi_sky_ground.rgb * fresnel_rgb * (wetness * 0.16);

    vec3 kD = (vec3(1.0) - clamp(fresnel_rgb, vec3(0.0), vec3(1.0))) * (1.0 - authored_metal);
    vec3 spec_shaped = spec_acc / (vec3(1.0) + spec_acc / vec3(0.12));
    vec3 cosmetic_lift = min(spec_shaped + env_reflect, vec3(0.12));

    float albedo_peak = max(base_srgb.r, max(base_srgb.g, base_srgb.b));
    bool is_ink_or_transparent = (base_srgb.a < 0.5) || (albedo_peak < 0.08);
    if (is_ink_or_transparent) {
        cosmetic_lift = vec3(0.0);
    }

    vec3 kd_weight = mix(vec3(1.0), kD, clamp(pbr_str, 0.0, 1.0));
    vec3 base_mult = min((base_diffuse + gi_hemi) * kd_weight, vec3(1.05));
    vec3 local_mult = (local_diffuse + local_gi_bounce) * kd_weight;
    // A shared shoulder bounds overlapping pulses without clipping channels independently.
    float local_peak = max(local_mult.r, max(local_mult.g, local_mult.b));
    vec3 total_mult = base_mult + local_mult / (1.0 + local_peak / 0.75);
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
    vec3 encoded = scene_color(fogged + emissive);
    if (palette_blend() && actor_mask < 0.5 && !meta_is_water) {
        // The contact channel is unused on scenery. Retain the brightness below
        // additive layers so daylight adaptation never scales the overlay itself.
        float value = dot(encoded, vec3(0.2126, 0.7152, 0.0722));
        out_receiver.g = min(value + 0.055, 2.4 * value);
    }
    return vec4(encoded, base_srgb.a);
}
