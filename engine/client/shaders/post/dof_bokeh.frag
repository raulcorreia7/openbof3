#version 450

// 2-pass bokeh Depth of Field shader (pass 0: CoC + prefilter, pass 1: disk bokeh gather).

layout(set = 2, binding = 0) uniform sampler2D u_hdr_color;
layout(set = 2, binding = 1) uniform sampler2D u_depth_map;
layout(set = 2, binding = 2) uniform sampler2D u_coc_map;

layout(set = 3, binding = 0) uniform DofBokehParams {
    vec4 focus_params; // x: focus_center_y, y: band_half_height, z: falloff_width, w: max_blur_px
    vec4 pass_params;  // x: pass_mode (0=coc, 1=bokeh), y: inv_width, z: inv_height, w: depth_weight
} u_params;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

const int kBokehSamples = 12;
const float kGoldenAngle = 2.39996323;

float ComputeCoc(vec2 uv) {
    float band_dist = abs(uv.y - u_params.focus_params.x) - u_params.focus_params.y;
    float tilt_coc = clamp(band_dist / max(u_params.focus_params.z, 1e-4), 0.0, 1.0);
    float depth = texture(u_depth_map, uv).r;
    float depth_coc = abs(depth - 0.5) * 2.0 * clamp(u_params.pass_params.w, 0.0, 1.0);
    return clamp(max(tilt_coc, depth_coc), 0.0, 1.0);
}

void main() {
    vec2 texel = u_params.pass_params.yz;
    if (u_params.pass_params.x < 0.5) {
        float coc = ComputeCoc(v_uv);
        vec3 pref = texture(u_hdr_color, v_uv).rgb * 0.4;
        pref += texture(u_hdr_color, v_uv + vec2(texel.x, texel.y)).rgb * 0.15;
        pref += texture(u_hdr_color, v_uv + vec2(-texel.x, texel.y)).rgb * 0.15;
        pref += texture(u_hdr_color, v_uv + vec2(texel.x, -texel.y)).rgb * 0.15;
        pref += texture(u_hdr_color, v_uv + vec2(-texel.x, -texel.y)).rgb * 0.15;
        out_color = vec4(pref, coc);
        return;
    }

    float center_coc = texture(u_coc_map, v_uv).a;
    float radius_px = center_coc * u_params.focus_params.w;
    if (radius_px < 0.25) {
        out_color = vec4(texture(u_hdr_color, v_uv).rgb, 1.0);
        return;
    }

    vec3 sum_color = vec3(0.0);
    float sum_weight = 0.0;
    for (int i = 0; i < kBokehSamples; ++i) {
        float frac = (float(i) + 0.5) / float(kBokehSamples);
        float r = sqrt(frac) * radius_px;
        float theta = float(i) * kGoldenAngle;
        vec2 offset = vec2(cos(theta), sin(theta)) * r * texel;
        vec4 tap = texture(u_coc_map, clamp(v_uv + offset, vec2(0.0), vec2(1.0)));
        float w = max(tap.a, 0.1);
        sum_color += tap.rgb * w;
        sum_weight += w;
    }

    vec3 sharp = texture(u_hdr_color, v_uv).rgb;
    vec3 blurred = sum_color / max(sum_weight, 1e-4);
    out_color = vec4(mix(sharp, blurred, center_coc), 1.0);
}
