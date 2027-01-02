#version 450
layout(set = 2, binding = 0) uniform sampler2D u_hdr_scene;
layout(set = 2, binding = 1) uniform sampler2D u_bloom_tex;
layout(set = 2, binding = 2) uniform sampler2D u_scene_receiver;
#ifdef ENABLE_ORGANIC_AURA
layout(set = 2, binding = 3) uniform sampler2D u_aura_tex;
#endif
layout(std140, set = 3, binding = 0) uniform Hd2dCompositeUniforms {
    vec4 tonemap;        // x=exposure, y=contrast, z=saturation, w=op (0=None,1=Reinhard,2=Aces,3=Agx,4=PbrNeutral)
    vec4 bloom_vignette; // x=bloom_intensity, y=vignette_intensity, z=roundness, w=smoothness
    vec4 fade_flash;     // rgb=fade color, a=fade factor
    vec4 output_params;  // x=srgb_encode, y=color_grade (0..8), z=hdr_mode (0=SDR,1=scRGB,2=PQ), w=split_x (0=off)
    vec4 hdr_params;     // x=peak_nits, y=paper_white_nits, z=cas_sharpness, w=dof_max_blur_px
    vec4 post_fx_params; // x=dof_focus_y, y=dof_band_half, z=dof_falloff, w=grade_strength
    vec4 bloom_threshold; // x=linear bloom threshold, y=scene FXAA
} u_post;
#include "common/color.glsl"
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_color;

// Neutral 18%-grey midtone pre-exposure anchors for alternate tonemappers (zero SDR white-point inflation).
const float kReinhardMidtoneAnchor = 1.14728;
const float kAcesMidtoneAnchor = 0.723;
const float kAgxMidtoneAnchor = 0.84;

float luma709(vec3 c) {
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

vec3 TonemapReinhard(vec3 rgb, float headroom) {
    float h = max(headroom, 1.0);
    float wp = h * 2.0;
    float wp2 = wp * wp;
    vec3 v = max(rgb, vec3(0.0));
    return min((v * (1.0 + v / wp2)) / (1.0 + v), vec3(h));
}

vec3 TonemapAces(vec3 rgb, float headroom) {
    float h = max(headroom, 1.0);
    vec3 v = max(rgb, vec3(0.0)) / h;
    vec3 num = v * (2.51 * v + 0.03);
    vec3 den = v * (2.43 * v + 0.59) + 0.14;
    return clamp(num / max(den, vec3(1e-6)), vec3(0.0), vec3(1.0)) * h;
}

vec3 AgxContrastApprox(vec3 x) {
    vec3 v = clamp(x, vec3(0.0), vec3(1.0));
    vec3 x2 = v * v;
    vec3 x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * v + 31.96 * x4 - 6.868 * x2 * v + 0.4298 * x2 +
           0.1191 * v - 0.00232;
}

vec3 TonemapAgx(vec3 rgb, float headroom) {
    float h = max(headroom, 1.0);
    vec3 scaled = max(rgb, vec3(0.0)) / h;
    vec3 inset = vec3(
        dot(scaled, vec3(0.842479, 0.0784336, 0.0792237)),
        dot(scaled, vec3(0.0423282, 0.8784686, 0.0791661)),
        dot(scaled, vec3(0.0423756, 0.0784336, 0.8791430)));
    vec3 ev = clamp(log2(max(inset, vec3(1e-6))), vec3(-12.47393), vec3(4.026069));
    vec3 curved = max(AgxContrastApprox((ev - vec3(-12.47393)) / (4.026069 - (-12.47393))), vec3(0.0));
    vec3 outset = vec3(
        dot(curved, vec3(1.1968790, -0.0980208, -0.0990297)),
        dot(curved, vec3(-0.0528968, 1.1519031, -0.0989611)),
        dot(curved, vec3(-0.0529716, -0.0980434, 1.1510736)));
    return clamp(pow(max(outset, vec3(0.0)), vec3(2.2)), vec3(0.0), vec3(1.0)) * h;
}

// Palette-preserving Khronos-shoulder derivative: omits the 0.04 glTF dielectric dark-toe subtraction
// so darks and midtones below 0.80 linear remain strictly 1:1 (CIEDE2000 = 0.000) with smooth HDR roll-off.
vec3 tonemapKhronosPbrNeutral(vec3 rgb, float headroom) {
    float h = max(headroom, 1.0);
    vec3 color = max(rgb, vec3(0.0)) / h;
    const float startCompression = 0.80;
    const float desaturation = 0.15;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression) {
        return clamp(color, vec3(0.0), vec3(1.0)) * h;
    }
    const float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / (peak + d - startCompression);
    color *= newPeak / max(peak, 1e-6);
    float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
    return clamp(mix(color, vec3(newPeak), g), vec3(0.0), vec3(1.0)) * h;
}

vec3 apply_scene_tonemap(vec3 lin, int tone_op, float headroom, bool sdr) {
    if (tone_op == 1) {
        vec3 mapped = TonemapReinhard(lin * (sdr ? kReinhardMidtoneAnchor : 1.0), headroom);
        return clamp(mapped, vec3(0.0), vec3(headroom));
    }
    if (tone_op == 2) {
        vec3 mapped = TonemapAces(lin * (sdr ? kAcesMidtoneAnchor : 1.0), headroom);
        return clamp(mapped, vec3(0.0), vec3(headroom));
    }
    if (tone_op == 3) {
        vec3 mapped = TonemapAgx(lin * (sdr ? kAgxMidtoneAnchor : 1.0), headroom);
        return clamp(mapped, vec3(0.0), vec3(headroom));
    }
    if (tone_op == 4) {
        return clamp(tonemapKhronosPbrNeutral(lin, headroom), vec3(0.0), vec3(headroom));
    }
    return clamp(lin, vec3(0.0), vec3(headroom));
}

// A single gain around photographic middle gray preserves channel ratios. Taper
// it at the output ceiling so neither saturated colors nor HDR whites clip.
vec3 apply_contrast(vec3 c, float contrast, float headroom) {
    if (contrast == 1.0) return c;
    const float middle_gray = 0.18;
    float luminance = luma709(c);
    float balance = (luminance - middle_gray) / (luminance + middle_gray);
    float peak = max(c.r, max(c.g, c.b));
    return c * (1.0 + (contrast - 1.0) * balance * max(1.0 - peak / headroom, 0.0));
}

vec3 apply_color_grade(vec3 c, int grade, float headroom) {
    if (grade <= 0) return c;
    float luma = luma709(c);
    if (grade == 1) {
        vec3 warm = c * vec3(1.08, 1.01, 0.90) + vec3(0.015, 0.005, 0.0);
        return max(warm, vec3(0.0));
    }
    if (grade == 2) {
        vec3 cool = c * vec3(0.91, 0.99, 1.10) + vec3(0.0, 0.004, 0.014);
        return max(cool, vec3(0.0));
    }
    if (grade == 3) {
        vec3 sat = mix(vec3(luma), c, 1.18);
        return apply_contrast(max(sat, vec3(0.0)), 1.08, headroom);
    }
    if (grade == 4) {
        vec3 soft = mix(vec3(luma), c, 0.80);
        return max(soft * 0.90 + vec3(0.07), vec3(0.0));
    }
    if (grade == 5) {
        vec3 shade_tint = vec3(0.95, 0.98, 1.04);
        vec3 highlight_tint = vec3(1.03, 1.01, 0.96);
        float t = smoothstep(0.12, 0.82, luma);
        vec3 tinted = c * mix(shade_tint, highlight_tint, t);
        vec3 neutral = mix(vec3(luma), tinted, 0.96);
        return apply_contrast(neutral, 1.04, headroom);
    }
    if (grade == 6) {
        vec3 vib = mix(vec3(luma), c, 1.28);
        return max(vib * 1.03, vec3(0.0));
    }
    if (grade == 7) {
        vec3 shadow_tint = vec3(0.84, 0.90, 1.16);
        vec3 high_tint = vec3(1.10, 0.96, 0.86);
        float t = smoothstep(0.15, 0.80, luma);
        return max(c * mix(shadow_tint, high_tint, t), vec3(0.0));
    }
    vec3 sepia = vec3(
        dot(c, vec3(0.393, 0.769, 0.189)),
        dot(c, vec3(0.349, 0.686, 0.168)),
        dot(c, vec3(0.272, 0.534, 0.131)));
    return max(mix(c, sepia, 0.85), vec3(0.0));
}

vec3 linear_to_pq_st2084(vec3 linear_nits) {
    vec3 y = clamp(linear_nits / 10000.0, vec3(0.0), vec3(1.0));
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    vec3 ym = pow(y, vec3(m1));
    vec3 num = c1 + c2 * ym;
    vec3 den = 1.0 + c3 * ym;
    return pow(clamp(num / max(den, vec3(1e-6)), vec3(0.0), vec3(1.0)), vec3(m2));
}

// Tilt-Shift Depth of Field (CoC driven by PlanHd2dPasses TiltShiftDof pass parameters).
vec3 sample_tilt_shift_dof(vec2 sample_uv, vec3 center_hdr, bool is_actor) {
    float max_blur_px = u_post.hdr_params.w;
    if (is_actor || max_blur_px <= 0.05) {
        return center_hdr;
    }
    float focus_y = clamp(u_post.post_fx_params.x, 0.0, 1.0);
    float band_half = max(u_post.post_fx_params.y, 0.01);
    float falloff = max(u_post.post_fx_params.z, 0.02);
    float dist = max(abs(sample_uv.y - focus_y) - band_half, 0.0);
    float coc = smoothstep(0.0, falloff, dist);
    if (coc <= 0.01) {
        return center_hdr;
    }
    vec2 inv_sz = 1.0 / max(vec2(textureSize(u_hdr_scene, 0)), vec2(1.0));
    vec2 r = inv_sz * (coc * min(max_blur_px, 2.0 * float(textureSize(u_hdr_scene, 0).y) / 720.0) * 0.55);
    vec3 acc = center_hdr * 0.36;
    acc += max(texture(u_hdr_scene, clamp(sample_uv + vec2(r.x, 0.0), vec2(0.0), vec2(1.0))).rgb, vec3(0.0)) * 0.16;
    acc += max(texture(u_hdr_scene, clamp(sample_uv + vec2(-r.x, 0.0), vec2(0.0), vec2(1.0))).rgb, vec3(0.0)) * 0.16;
    acc += max(texture(u_hdr_scene, clamp(sample_uv + vec2(0.0, r.y), vec2(0.0), vec2(1.0))).rgb, vec3(0.0)) * 0.16;
    acc += max(texture(u_hdr_scene, clamp(sample_uv + vec2(0.0, -r.y), vec2(0.0), vec2(1.0))).rgb, vec3(0.0)) * 0.16;
    return acc;
}

float edge_luma(vec2 p) {
    return sqrt(max(luma709(textureLod(u_hdr_scene, p, 0.0).rgb), 0.0));
}

// FXAA edge search from post_fxaa.frag.slang, using perceptual luma on the linear HDR source.
vec3 smooth_edge(vec2 texel, vec3 center, float m, vec4 cross_luma, float span) {
    float n = cross_luma.x, s = cross_luma.y, w = cross_luma.z, e = cross_luma.w;
    float nw = edge_luma(uv - texel);
    float ne = edge_luma(uv + vec2(texel.x, -texel.y));
    float sw = edge_luma(uv + vec2(-texel.x, texel.y));
    float se = edge_luma(uv + texel);
    float h = abs(nw + sw - 2.0*w) + 2.0*abs(n + s - 2.0*m) + abs(ne + se - 2.0*e);
    float v = abs(nw + ne - 2.0*n) + 2.0*abs(w + e - 2.0*m) + abs(sw + se - 2.0*s);
    bool horizontal = h >= v;
    vec2 sides = horizontal ? vec2(n, s) : vec2(w, e);
    bool negative = abs(sides.x - m) >= abs(sides.y - m);
    float other = negative ? sides.x : sides.y;
    float midpoint = (m + other) * 0.5;
    float gradient = 0.25 * abs(other - m);
    vec2 normal = (horizontal ? vec2(0.0, texel.y) : vec2(texel.x, 0.0)) * (negative ? -1.0 : 1.0);
    vec2 tangent = texel - abs(normal);
    vec2 start = uv + 0.5 * normal;
    const float steps[6] = float[](1.0, 2.0, 3.5, 5.5, 9.5, 17.5);
    vec2 dist = vec2(0.0);
    vec2 delta = vec2(0.0);
    for (int i = 0; i < 6; ++i) {
        if (abs(delta.x) < gradient) {
            dist.x = steps[i];
            delta.x = edge_luma(start - dist.x * tangent) - midpoint;
        }
        if (abs(delta.y) < gradient) {
            dist.y = steps[i];
            delta.y = edge_luma(start + dist.y * tangent) - midpoint;
        }
        if (min(abs(delta.x), abs(delta.y)) >= gradient) break;
    }
    float nearest = dist.x < dist.y ? delta.x : delta.y;
    float offset = (nearest < 0.0) != (m < midpoint) ?
        0.5 - min(dist.x, dist.y) / max(dist.x + dist.y, 1.0) : 0.0;
    float avg = (2.0 * (n + s + w + e) + nw + ne + sw + se) / 12.0;
    float subpixel = smoothstep(0.0, span, abs(avg - m));
    offset = max(offset, 0.75 * subpixel * subpixel);
    return mix(center, textureLod(u_hdr_scene, uv + normal, 0.0).rgb, offset);
}

// Both operators need the same linear samples. Tone mapping the center first changes the brightness of flat areas.
vec3 filter_scene(vec3 center, vec4 receiver) {
    float sharpness = u_post.hdr_params.z;
    bool fxaa = u_post.bloom_threshold.y > 0.5;
    if ((!fxaa && sharpness <= 0.001) || receiver.b >= kAdditiveLayer) return center;
    vec2 texel = 1.0 / vec2(textureSize(u_hdr_scene, 0));
    vec2 x = vec2(texel.x, 0.0);
    vec2 y = vec2(0.0, texel.y);
    vec4 rn = textureLod(u_scene_receiver, uv - y, 0.0);
    vec4 rs = textureLod(u_scene_receiver, uv + y, 0.0);
    vec4 rw = textureLod(u_scene_receiver, uv - x, 0.0);
    vec4 re = textureLod(u_scene_receiver, uv + x, 0.0);
    if (max(max(rn.b, rs.b), max(rw.b, re.b)) >= kAdditiveLayer) return center;

    // Filter the finished silhouette, never individual sprite atlas cells or interior palette detail.
    bool actor = receiver.a > 0.5;
    bvec4 neighbors = greaterThan(vec4(rn.a, rs.a, rw.a, re.a), vec4(0.5));
    bool silhouette = actor ? !all(neighbors) : any(neighbors);
    if (silhouette) {
        if (!fxaa) return center;
    } else if (actor || min(receiver.r, min(min(rn.r, rs.r), min(rw.r, re.r))) <= 0.0) {
        return center;
    }
    vec3 n = textureLod(u_hdr_scene, uv - y, 0.0).rgb;
    vec3 s = textureLod(u_hdr_scene, uv + y, 0.0).rgb;
    vec3 w = textureLod(u_hdr_scene, uv - x, 0.0).rgb;
    vec3 e = textureLod(u_hdr_scene, uv + x, 0.0).rgb;
    if (fxaa) {
        float m = sqrt(luma709(center));
        vec4 l = sqrt(max(vec4(luma709(n), luma709(s), luma709(w), luma709(e)), vec4(0.0)));
        float lo = min(m, min(min(l.x, l.y), min(l.z, l.w)));
        float hi = max(m, max(max(l.x, l.y), max(l.z, l.w)));
        if (hi - lo >= max(0.0312, hi * 0.125)) return smooth_edge(texel, center, m, l, hi - lo);
    }
    if (silhouette) return center;
    vec3 detail = center - 0.25 * (n + s + w + e);
    float adapt = clamp(1.0 - length(detail) * 1.5, 0.15, 1.0);
    return max(center + detail * (clamp(sharpness, 0.0, 1.0) * 0.45 * adapt), vec3(0.0));
}

void main() {
    vec3 raw_hdr = max(texture(u_hdr_scene, uv).rgb, vec3(0.0));
    vec3 bloom = max(texture(u_bloom_tex, uv).rgb, vec3(0.0));
    vec4 rcv = texture(u_scene_receiver, uv);
    float actor_mask = rcv.a;
    uint rcv_flags = uint(max(rcv.b, 0.0) + 0.5);
    bool no_bloom = ((rcv_flags & 4u) != 0u);
    bool is_actor = actor_mask > 0.5;

    vec3 hdr = sample_tilt_shift_dof(uv, filter_scene(raw_hdr, rcv), is_actor);
    if (!is_actor && !no_bloom && u_post.bloom_vignette.x > 0.0) {
        vec3 highlight = bloom_highlight(raw_hdr, u_post.bloom_threshold.x);
        hdr = max(hdr + clamp(u_post.bloom_vignette.x, 0.0, 1.0) * (bloom - highlight), vec3(0.0));
    }
#ifdef ENABLE_ORGANIC_AURA
    bool is_occluder = ((rcv_flags & 1u) != 0u);
    bool is_water = ((rcv_flags & 2u) != 0u);
    bool is_abr = rcv.b >= kAdditiveLayer;
    if (!is_actor && !is_water && !is_abr && rcv.r > 0.0005) {
        ivec2 aura_sz = max(textureSize(u_aura_tex, 0), ivec2(1));
        ivec2 aura_px = clamp(ivec2(floor(uv * vec2(aura_sz))), ivec2(0), aura_sz - ivec2(1));
        vec4 aura_sample = texelFetch(u_aura_tex, aura_px, 0);
        bool blocked_occluder = is_occluder && (aura_sample.a <= 0.0005 || rcv.r < aura_sample.a - 0.002);
        if (!blocked_occluder) {
            hdr += max(aura_sample.rgb, vec3(0.0));
        }
    }
#endif
    hdr *= u_post.tonemap.x;
    if (is_actor) {
        hdr = min(hdr, vec3(1.18));
    }

    int hdr_mode = int(u_post.output_params.z + 0.5);
    bool is_sdr = (hdr_mode == 0);
    float peak_nits = max(u_post.hdr_params.x, 100.0);
    float paper_white = max(u_post.hdr_params.y, 80.0);
    float headroom = is_sdr ? 1.0 : max(peak_nits / paper_white, 1.0);

    int op = int(u_post.tonemap.w + 0.5);
    vec3 mapped = apply_scene_tonemap(hdr, op, headroom, is_sdr);

    mapped = apply_contrast(mapped, u_post.tonemap.y, headroom);
    float luma = luma709(mapped);
    mapped = max(mix(vec3(luma), mapped, u_post.tonemap.z), vec3(0.0));
    vec3 graded = apply_color_grade(mapped, int(u_post.output_params.y + 0.5), headroom);
    float grade_str = clamp(u_post.post_fx_params.w, 0.0, 1.0);
    mapped = mix(mapped, graded, grade_str);
    if (is_sdr) {
        mapped = clamp(mapped, vec3(0.0), vec3(1.0));
    }

    float vig_int = u_post.bloom_vignette.y;
    if (vig_int > 0.0) {
        vec2 tex_sz = vec2(textureSize(u_hdr_scene, 0));
        float aspect = tex_sz.x / max(tex_sz.y, 1.0);
        vec2 p = (uv - vec2(0.5)) * 2.0;
        p.x *= mix(1.0, aspect / (16.0 / 9.0), 0.35);
        float dist = length(p * mix(vec2(1.0), abs(p), clamp(u_post.bloom_vignette.z, 0.0, 1.0)));
        float smooth_edge = max(u_post.bloom_vignette.w, 0.01);
        float vig = 1.0 - smoothstep(1.0 - smooth_edge, 1.45, dist) * clamp(vig_int, 0.0, 1.0);
        mapped *= vig;
    }

    float split_x = u_post.output_params.w;
    bool split_active = (split_x > 0.001 && split_x < 0.999);
    if (split_active && uv.x < split_x) {
        mapped = clamp(raw_hdr, vec3(0.0), vec3(headroom));
    }

    vec3 out_rgb = mapped;
    if (hdr_mode == 1) {
        out_rgb = max(mapped, vec3(0.0)) * (paper_white / 80.0);
    } else if (hdr_mode == 2) {
        vec3 nits = clamp(max(mapped, vec3(0.0)) * paper_white, vec3(0.0), vec3(peak_nits));
        out_rgb = linear_to_pq_st2084(nits);
    } else {
        out_rgb = u_post.output_params.x > 0.5
            ? linear_to_srgb(min(mapped, vec3(1.0)))
            : clamp(mapped, vec3(0.0), vec3(1.0));
    }
    if (split_active) {
        float seam_half = max(fwidth(uv.x) * 0.75, 0.0008);
        if (abs(uv.x - split_x) <= seam_half) {
            out_rgb = mix(out_rgb, vec3(0.92, 0.94, 0.98), 0.75);
        }
    }
    out_rgb = mix(out_rgb, u_post.fade_flash.rgb, clamp(u_post.fade_flash.a, 0.0, 1.0));
    out_color = vec4(out_rgb, 1.0);
}
