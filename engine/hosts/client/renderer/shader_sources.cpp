#include "shader_sources.hpp"

namespace client::detail {

namespace {

struct PresentVariant {
    StrID id{};
    cstr path = nullptr;
    cstr body = nullptr;
};

[[nodiscard]] PresentVariant SelectPresentVariant(PresentationFilter filter) noexcept {
    switch (filter) {
    case PresentationFilter::Linear:
        return {"scene_present_linear.fs"_id, "scene_present_linear.frag", R"(
vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 coord = clamp(norm_uv, vec2(0.0), vec2(1.0)) * tex_size - vec2(0.5);
    return sample_bilinear_at(coord);
}
)"};
    case PresentationFilter::Sharp:
        return {"scene_present_sharp.fs"_id, "scene_present_sharp.frag", R"(
vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 clamped_uv = clamp(norm_uv, vec2(0.0), vec2(1.0));
    vec2 coord = clamped_uv * tex_size - vec2(0.5);
    vec2 base = floor(coord);
    vec2 frac = coord - base;
    vec2 footprint = clamp(abs(dFdx(clamped_uv)) * tex_size + abs(dFdy(clamped_uv)) * tex_size,
                           vec2(1e-5), vec2(1.0));
    vec2 weight = clamp((frac - vec2(0.5)) / footprint + vec2(0.5), vec2(0.0), vec2(1.0));
    return sample_bilinear_at(base + weight);
}
)"};
    case PresentationFilter::Cubic:
        return {"scene_present_cubic.fs"_id, "scene_present_cubic.frag", R"(
vec4 catmull_rom_weights(float x) {
    float x2 = x * x;
    float x3 = x2 * x;
    return vec4(
        -0.5 * x + x2 - 0.5 * x3,
        1.0 - 2.5 * x2 + 1.5 * x3,
        0.5 * x + 2.0 * x2 - 1.5 * x3,
        -0.5 * x2 + 0.5 * x3);
}
vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 coord = clamp(norm_uv, vec2(0.0), vec2(1.0)) * tex_size - vec2(0.5);
    vec2 base = floor(coord);
    vec2 frac = coord - base;
    vec4 wx = catmull_rom_weights(frac.x);
    vec4 wy = catmull_rom_weights(frac.y);
    vec4 sum = vec4(0.0);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            vec2 index = base + vec2(float(x) - 1.0, float(y) - 1.0);
            sum += fetch_texel(index) * (wx[x] * wy[y]);
        }
    }
    vec4 lo = min(min(fetch_texel(base), fetch_texel(base + vec2(1.0, 0.0))),
                  min(fetch_texel(base + vec2(0.0, 1.0)), fetch_texel(base + vec2(1.0, 1.0))));
    vec4 hi = max(max(fetch_texel(base), fetch_texel(base + vec2(1.0, 0.0))),
                  max(fetch_texel(base + vec2(0.0, 1.0)), fetch_texel(base + vec2(1.0, 1.0))));
    return clamp(sum, lo, hi);
}
)"};
    case PresentationFilter::Crt:
        return {"scene_present_crt.fs"_id, "scene_present_crt.frag", R"(
vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 coord = clamp(norm_uv, vec2(0.0), vec2(1.0)) * tex_size - vec2(0.5);
    vec4 color = sample_bilinear_at(coord);
    vec4 bleed = 0.25 * (
        sample_bilinear_at(coord + vec2(1.5, 0.0)) +
        sample_bilinear_at(coord - vec2(1.5, 0.0)) +
        sample_bilinear_at(coord + vec2(0.0, 1.5)) +
        sample_bilinear_at(coord - vec2(0.0, 1.5)));
    float luma = dot(bleed.rgb, vec3(0.2126, 0.7152, 0.0722));
    vec3 light_bleed = bleed.rgb * smoothstep(0.35, 0.85, luma) * 0.12;
    const float phase = 2.09439510239;
    float scan = 0.5 + 0.5 * cos(gl_FragCoord.y * phase);
    float scanline = mix(0.90, 1.0, scan) / 0.95;
    float column = floor(gl_FragCoord.x);
    vec3 mask = vec3(
        0.5 + 0.5 * cos(column * phase),
        0.5 + 0.5 * cos((column - 1.0) * phase),
        0.5 + 0.5 * cos((column - 2.0) * phase));
    vec3 mask_gain = vec3(1.0) + (mask - vec3(0.5)) * 0.12;
    vec3 rgb = color.rgb * scanline * mask_gain + light_bleed;
    return vec4(clamp(rgb, vec3(0.0), vec3(1.0)), color.a);
}
)"};
    case PresentationFilter::Scale2x:
        return {"scene_present_scale2x.fs"_id, "scene_present_scale2x.frag", R"(
vec4 sample_filter(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 cell = clamp(norm_uv, vec2(0.0), vec2(1.0)) * tex_size;
    vec2 cell_floor = floor(cell);
    vec2 local = cell - cell_floor;
    vec2 base = clamp(cell_floor, vec2(0.0), tex_size - vec2(1.0));
    bool right = local.x >= 0.5;
    bool bottom = local.y >= 0.5;
    vec4 p = fetch_texel(base);
    vec4 up = fetch_texel(base + vec2(0.0, -1.0));
    vec4 down = fetch_texel(base + vec2(0.0, 1.0));
    vec4 left = fetch_texel(base + vec2(-1.0, 0.0));
    vec4 right_px = fetch_texel(base + vec2(1.0, 0.0));
    if (all(equal(up, down)) || all(equal(left, right_px))) return p;
    if (!right && !bottom) return all(equal(left, up)) ? left : p;
    if (right && !bottom) return all(equal(up, right_px)) ? right_px : p;
    if (!right && bottom) return all(equal(left, down)) ? left : p;
    return all(equal(down, right_px)) ? right_px : p;
}
)"};
    case PresentationFilter::Nearest:
        break;
    }
    return {};
}

constexpr cstr kVertexSource = R"(#version 450
layout(location = 0) in vec3 position;
layout(location = 1) in vec2 texel;
layout(location = 2) in vec4 color;
layout(location = 0) out vec2 uv;
layout(location = 1) out vec4 tint;
void main() {
    gl_Position = vec4(position.x * 2.0 - 1.0, 1.0 - position.y * 2.0, position.z, 1.0);
    tint = color;
    uv = texel;
}
)";

constexpr cstr kFragHeader = R"(#version 450
layout(set = 2, binding = 0) uniform sampler2D image;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 0) out vec4 pixel;
vec4 sample_image(vec2 texel_uv) {
    return texture(image, texel_uv / vec2(textureSize(image, 0)));
}
vec4 sample_present(vec2 norm_uv) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 center = clamp(floor(norm_uv * tex_size) + vec2(0.5), vec2(0.5), tex_size - vec2(0.5));
    return texture(image, center * (vec2(1.0) / tex_size));
}
)";

constexpr cstr kPresentHelpers = R"(
vec4 fetch_texel(vec2 index) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 texel = clamp(index, vec2(0.0), tex_size - vec2(1.0));
    return texture(image, (texel + vec2(0.5)) / tex_size);
}
vec4 sample_bilinear_at(vec2 center_coord) {
    vec2 tex_size = vec2(textureSize(image, 0));
    vec2 coord = clamp(center_coord, vec2(0.0), tex_size - vec2(1.0));
    vec2 base = floor(coord);
    vec2 frac = coord - base;
    vec2 hi = min(base + vec2(1.0), tex_size - vec2(1.0));
    vec4 a = fetch_texel(base);
    vec4 b = fetch_texel(vec2(hi.x, base.y));
    vec4 c = fetch_texel(vec2(base.x, hi.y));
    vec4 d = fetch_texel(hi);
    return mix(mix(a, b, frac.x), mix(c, d, frac.x), frac.y);
}
)";

} // namespace

SceneShaderSources BuildSceneShaderSources(PresentationFilter filter) {
    const Str frag_header = kFragHeader;
    SceneShaderSources out{};
    out.vertex = kVertexSource;
    out.frag_normal = frag_header + R"(void main() {
    pixel = tint * sample_image(uv);
}
)";
    out.frag_cutout = frag_header + R"(void main() {
    pixel = tint * sample_image(uv);
    if (pixel.a < 0.5) discard;
}
)";
    out.frag_flash = frag_header + R"(void main() {
    vec4 s = sample_image(uv);
    pixel = vec4(tint.rgb, s.a * tint.a);
}
)";
    out.frag_flash_cutout = frag_header + R"(void main() {
    vec4 s = sample_image(uv);
    float a = s.a * tint.a;
    if (a < 0.5) discard;
    pixel = vec4(tint.rgb, a);
}
)";
    out.frag_present = frag_header + R"(void main() {
    pixel = tint * sample_present(uv);
}
)";
    out.present_id = "scene_present.fs"_id;
    out.present_path = "scene_present.frag";
    if (const PresentVariant variant = SelectPresentVariant(filter); variant.body != nullptr) {
        out.frag_present = frag_header + kPresentHelpers + variant.body + R"(void main() {
    pixel = tint * sample_filter(uv);
}
)";
        out.present_id = variant.id;
        out.present_path = variant.path;
    }
    return out;
}

} // namespace client::detail
