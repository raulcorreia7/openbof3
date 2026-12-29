#version 450
layout(set = 2, binding = 0) uniform sampler2D u_hdr_scene;
layout(set = 2, binding = 1) uniform sampler2D u_bloom_tex;
layout(set = 2, binding = 2) uniform sampler2D u_scene_receiver;
layout(std140, set = 3, binding = 0) uniform Hd2dCompositeUniforms {
    vec4 tonemap;
    vec4 bloom_vignette;
    vec4 fade_flash;
    vec4 output_params; // x = 1.0 for UNORM SDR shader sRGB encode, 0.0 for SRGB/HDR linear output
} u_post;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_color;

vec3 khronos_pbr_neutral(vec3 color) {
    const float start_compression = 0.8 - 0.04;
    const float desaturation = 0.15;
    vec3 c = max(color, vec3(0.0));
    float x = min(c.r, min(c.g, c.b));
    float offset = x < 0.08 ? (x - 6.25 * x * x) : 0.04;
    c = max(c - vec3(offset), vec3(0.0));
    float peak = max(c.r, max(c.g, c.b));
    if (peak < start_compression) {
        return clamp(c, vec3(0.0), vec3(1.0));
    }
    float d = 1.0 - start_compression;
    float new_peak = 1.0 - d * d / (peak + d - start_compression);
    c *= new_peak / peak;
    float g = 1.0 - 1.0 / (desaturation * (peak - new_peak) + 1.0);
    return clamp(mix(c, vec3(new_peak), g), vec3(0.0), vec3(1.0));
}

float aces20_channel(float x) {
    float num = x * (2.51 * x + 0.03);
    float den = x * (2.43 * x + 0.59) + 0.14;
    return clamp(num / den, 0.0, 1.0);
}

vec3 agx_rolloff(vec3 rgb) {
    vec3 safe = max(rgb, vec3(0.0));
    float luma = dot(safe, vec3(0.2126, 0.7152, 0.0722));
    float desat = clamp(luma / (luma + 2.5), 0.0, 0.35);
    vec3 inset = mix(safe, vec3(luma), desat);
    return clamp(inset / (inset + vec3(1.0)), vec3(0.0), vec3(1.0));
}

void main() {
    vec3 hdr = max(texture(u_hdr_scene, uv).rgb, vec3(0.0));
    vec3 bloom = max(texture(u_bloom_tex, uv).rgb, vec3(0.0));
    float actor_mask = texture(u_scene_receiver, uv).a;
    hdr += bloom * u_post.bloom_vignette.x * (1.0 - step(0.75, actor_mask));
    hdr *= u_post.tonemap.x;

    int op = int(u_post.tonemap.w + 0.5);
    vec3 mapped = clamp(hdr, vec3(0.0), vec3(1.0));
    if (op == 1) {
        mapped = khronos_pbr_neutral(hdr);
    } else if (op == 2) {
        mapped = agx_rolloff(hdr);
    } else if (op == 3) {
        mapped = vec3(aces20_channel(hdr.r), aces20_channel(hdr.g), aces20_channel(hdr.b));
    }

    vec3 centered = (mapped - vec3(0.5)) * u_post.tonemap.y + vec3(0.5);
    mapped = max(centered, vec3(0.0));
    float luma = dot(mapped, vec3(0.2126, 0.7152, 0.0722));
    mapped = clamp(mix(vec3(luma), mapped, u_post.tonemap.z), vec3(0.0), vec3(1.0));

    float vig_int = u_post.bloom_vignette.y;
    if (vig_int > 0.0) {
        vec2 p = (uv - vec2(0.5)) * 2.0;
        float dist = length(p * mix(vec2(1.0), abs(p), clamp(u_post.bloom_vignette.z, 0.0, 1.0)));
        float smooth_edge = max(u_post.bloom_vignette.w, 0.01);
        float vig = 1.0 - smoothstep(1.0 - smooth_edge, 1.45, dist) * clamp(vig_int, 0.0, 1.0);
        mapped *= vig;
    }

    vec3 out_rgb = u_post.output_params.x > 0.5
        ? pow(max(mapped, vec3(0.0)), vec3(1.0 / 2.2))
        : max(mapped, vec3(0.0));
    out_rgb = mix(out_rgb, u_post.fade_flash.rgb, clamp(u_post.fade_flash.a, 0.0, 1.0));
    out_color = vec4(out_rgb, 1.0);
}
