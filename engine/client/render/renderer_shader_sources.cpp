#include "renderer_shader_sources.hpp"

#include <engine/client/render/shader_library.hpp>

namespace client::internal {

namespace {

constexpr StrView kMaskBody = "void main() {\n    pixel = vec4(tint.rgb, tint.a * sample_image(uv).r);\n}\n";
constexpr StrView kMaskCutoutBody = "void main() {\n    vec4 s = vec4(tint.rgb, tint.a * sample_image(uv).r);\n"
                                    "    if (s.a < 0.5) discard;\n    pixel = s;\n}\n";
constexpr StrView kHdMaskBody =
    "void main() {\n    out_hdr = shade_hd_lit(vec4(tint.rgb, tint.a * sample_albedo(uv).r), uv);\n}\n";
constexpr StrView kHdMaskCutoutBody = "void main() {\n    vec4 s = vec4(tint.rgb, tint.a * sample_albedo(uv).r);\n"
                                      "    if (s.a < 0.5) discard;\n    out_hdr = shade_hd_lit(s, uv);\n}\n";

struct PresentVariant {
    StrID id{};
    cstr path = nullptr;
    StrView key{};
};

[[nodiscard]] StrView RequireEmbedded(StrView key) noexcept {
    return client::FindEmbeddedShader(key).value_or(StrView{});
}

[[nodiscard]] PresentVariant SelectPresentVariant(PresentationFilter filter) noexcept {
    switch (filter) {
    case PresentationFilter::Linear:
        return {"scene_present_linear.fs"_id, "scene_present_linear.frag", "post/present_linear.frag"};
    case PresentationFilter::Sharp:
        return {"scene_present_sharp.fs"_id, "scene_present_sharp.frag", "post/present_sharp.frag"};
    case PresentationFilter::Cubic:
        return {"scene_present_cubic.fs"_id, "scene_present_cubic.frag", "post/present_cubic.frag"};
    case PresentationFilter::Crt:
        return {"scene_present_crt.fs"_id, "scene_present_crt.frag", "post/present_crt.frag"};
    case PresentationFilter::Scale2x:
        return {"scene_present_scale2x.fs"_id, "scene_present_scale2x.frag", "post/present_scale2x.frag"};
    case PresentationFilter::Nearest:
        break;
    }
    return {};
}

[[nodiscard]] Str MakeNoPerspectiveHeader(StrView header) {
    Str out{header};
    const auto patch = [&](StrView from, StrView to) {
        if (const usize pos = out.find(from); pos != Str::npos) {
            out.replace(pos, from.size(), to);
        }
    };
    patch(" in vec2 uv;", " noperspective in vec2 uv;");
    patch(" in vec4 tint;", " noperspective in vec4 tint;");
    return out;
}

[[nodiscard]] Str MakePerspectiveWorldVertex(StrView src) {
    Str out{src};
    const auto strip = [&](StrView from, StrView to) {
        if (const usize pos = out.find(from); pos != Str::npos) {
            out.replace(pos, from.size(), to);
        }
    };
    strip("noperspective out vec2 uv;", "out vec2 uv;");
    strip("noperspective out vec4 tint;", "out vec4 tint;");
    return out;
}

[[nodiscard]] Str InsertGlslSnippet(StrView body, StrView anchor, bool from_end, bool after_anchor, StrView snippet) {
    Str out{body};
    const usize pos = from_end ? out.rfind(anchor) : out.find(anchor);
    if (pos != Str::npos) {
        out.insert(after_anchor ? (pos + anchor.size()) : pos, snippet);
    }
    return out;
}

constexpr StrView kAuraSeedBgFrag = R"GLSL(#version 450
layout(set = 2, binding = 0) uniform sampler2D u_scene_receiver;
layout(std140, set = 3, binding = 0) uniform AuraSeedBgUniforms {
    vec4 logical_size_inv;
    vec4 depth_params;
    vec4 owner_depth_foot[6];
    vec4 owner_bounds[6];
} u_bg;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_seed;

float linearize_depth(float hw_depth) {
    float near_p = max(u_bg.depth_params.x, 0.05);
    float far_p = max(u_bg.depth_params.y, near_p + 1.0);
    float denom = max(far_p - clamp(hw_depth, 0.0, 1.0) * (far_p - near_p), 1e-4);
    return (near_p * far_p) / denom;
}

void main() {
    vec2 p = floor(gl_FragCoord.xy) + vec2(0.5);
    vec2 rcv_uv = clamp(p * u_bg.logical_size_inv.zw, vec2(0.0), vec2(1.0));
    vec4 rcv = texture(u_scene_receiver, rcv_uv);
    if (rcv.r <= 0.0005 || rcv.a > 0.5) {
        out_seed = vec4(0.0);
        return;
    }
    uint rcv_flags = uint(max(rcv.b, 0.0) + 0.5);
    bool is_occluder = ((rcv_flags & 1u) != 0u);
    bool is_water = ((rcv_flags & 2u) != 0u);
    bool is_abr = ((rcv_flags & (128u | 256u)) != 0u);
    if (is_water || is_abr) {
        out_seed = vec4(0.0);
        return;
    }

    int count = clamp(int(u_bg.depth_params.w + 0.5), 0, 6);
    bool has_depth = u_bg.depth_params.z > 0.5;
    float z_rcv = has_depth ? linearize_depth(rcv.r) : 0.0;
    bool is_shadow_floor = ((rcv_flags & 32u) != 0u);

    bool admitted = !is_occluder;
    float best_bounce = 0.0;
    for (int i = 0; i < count; ++i) {
        vec4 b = u_bg.owner_bounds[i];
        if (p.x < b.x || p.x > b.z || p.y < b.y || p.y > b.w) {
            continue;
        }
        float owner_hw = u_bg.owner_depth_foot[i].z;
        float owner_z = u_bg.owner_depth_foot[i].w;
        if (is_occluder) {
            if (owner_hw > 0.0005 && rcv.r >= owner_hw - 0.002) {
                admitted = true;
                if (has_depth && owner_z > 1e-4) {
                    float rel = abs(z_rcv - owner_z) / max(owner_z, 1e-4);
                    best_bounce = max(best_bounce, (1.0 - smoothstep(0.012, 0.04, rel)) * 0.65);
                }
            }
        } else if (is_shadow_floor && has_depth && owner_z > 1e-4) {
            float rel = abs(z_rcv - owner_z) / max(owner_z, 1e-4);
            best_bounce = max(best_bounce, 1.0 - smoothstep(0.012, 0.04, rel));
        }
    }
    out_seed = admitted ? vec4(1.0, clamp(best_bounce, 0.0, 1.0), 0.0, 0.0) : vec4(0.0);
}
)GLSL";

constexpr StrView kAuraSeedActorFrag = R"GLSL(#version 450
layout(set = 2, binding = 0) uniform sampler2D u_albedo;
layout(set = 2, binding = 1) uniform sampler2D u_scene_receiver;
layout(std140, set = 3, binding = 0) uniform AuraSeedActorUniforms {
    vec4 params; // x=support_y_px, y=row_plus_1, z=inv_logical_w, w=inv_logical_h
} u_seed;
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 tint;
layout(location = 2) in vec3 v_normal;
layout(location = 3) in vec4 v_world_pos;
layout(location = 0) out vec4 out_seed;

void main() {
    float a = texture(u_albedo, uv / vec2(textureSize(u_albedo, 0))).a * tint.a;
    if (a <= 0.01) discard;
    vec2 rcv_uv = clamp(gl_FragCoord.xy * u_seed.params.zw, vec2(0.0), vec2(1.0));
    vec4 rcv = texture(u_scene_receiver, rcv_uv);
    float frag_depth = max(clamp(gl_FragCoord.z, 0.0, 1.0), 1e-4);
    if (rcv.a < 0.5 || (rcv.r > 0.0005 && rcv.r < frag_depth - 0.004)) discard;
    float signed_h = u_seed.params.x - gl_FragCoord.y;
    out_seed = vec4(0.0, 0.0, signed_h, u_seed.params.y);
}
)GLSL";

constexpr StrView kAuraFieldFrag = R"GLSL(#version 450
layout(set = 2, binding = 0) uniform sampler2D source0;
layout(set = 2, binding = 1) uniform sampler2D rowPass;
layout(std140, set = 3, binding = 0) uniform Propagation {
    ivec2 sizePx;
    int vertical;
    int reserved;
} u_prop;
layout(location = 0) out vec4 out_field;

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec4 nil = vec4(0.0);
    float best = 144.0;
    vec4 hit = nil;
    for (int j = -11; j <= 11; ++j) {
        ivec2 q = p + (u_prop.vertical != 0 ? ivec2(0, j) : ivec2(j, 0));
        if (q.x < 0 || q.y < 0 || q.x >= u_prop.sizePx.x || q.y >= u_prop.sizePx.y) continue;
        vec4 t = (u_prop.vertical == 0) ? texelFetch(source0, q, 0) : texelFetch(rowPass, q, 0);
        if (t.w < 0.5) continue;
        vec2 delta = (u_prop.vertical == 0) ? vec2(float(-j), 0.0) : vec2(t.x, float(-j));
        float cost = dot(delta, delta);
        if (cost < best || (cost == best && t.w < hit.w)) {
            best = cost;
            hit = vec4(delta, t.zw);
        }
    }
    if (u_prop.vertical == 0 || hit.w < 0.5) {
        out_field = hit;
        return;
    }
    vec4 dst = texelFetch(source0, p, 0);
    if (dst.x <= 0.0 || best < 0.25) {
        out_field = nil;
        return;
    }
    ivec2 v = ivec2(hit.xy);
    ivec2 extent = abs(v);
    ivec2 stepDir = ivec2(v.x < 0 ? -1 : 1, v.y < 0 ? -1 : 1);
    ivec2 done = ivec2(0);
    ivec2 q = p;
    for (int n = 0; n < 22; ++n) {
        int a = (2 * done.x + 1) * extent.y;
        int b = (2 * done.y + 1) * extent.x;
        if (a == b) {
            if (texelFetch(source0, q - ivec2(stepDir.x, 0), 0).x <= 0.0 ||
                texelFetch(source0, q - ivec2(0, stepDir.y), 0).x <= 0.0) {
                out_field = nil;
                return;
            }
        }
        if (a <= b) { q.x -= stepDir.x; done.x++; }
        if (a >= b) { q.y -= stepDir.y; done.y++; }
        if (done.x == extent.x && done.y == extent.y) break;
        if (texelFetch(source0, q, 0).x <= 0.0) {
            out_field = nil;
            return;
        }
    }
    hit.w += 0.25 * clamp(dst.y, 0.0, 1.0);
    out_field = hit;
}
)GLSL";

void AssignPostAndAuraSources(SceneShaderSources& out) {
    out.fullscreen_vert = Str{RequireEmbedded("post/fullscreen.vert")};
    out.comp_light_rc = Str{RequireEmbedded("post/light_rc.comp")};
    out.vert_shadow_cast = Str{RequireEmbedded("scene/shadow_cast.vert")};
    out.frag_shadow_cast = Str{RequireEmbedded("scene/shadow_cast.frag")};
    out.vert_shadow_atlas = Str{RequireEmbedded("scene/shadow_atlas.vert")};
    out.frag_shadow_atlas = Str{RequireEmbedded("scene/shadow_atlas.frag")};
    out.frag_shadow_atlas_r32 = Str{RequireEmbedded("scene/shadow_atlas_r32.frag")};
    out.frag_light_ao_shadow = Str{RequireEmbedded("post/light_ao_shadow.frag")};
    out.frag_bloom_extract = Str{RequireEmbedded("post/hd2d_bloom_extract.frag")};
    out.frag_bloom_blur = Str{RequireEmbedded("post/hd2d_bloom_blur.frag")};
    out.frag_hd2d_composite = Str{RequireEmbedded("post/hd2d_composite.frag")};
    out.frag_hd2d_composite_aura =
        InsertGlslSnippet(out.frag_hd2d_composite, "#version 450\n", false, true, "#define ENABLE_ORGANIC_AURA 1\n");
    out.frag_aura_seed_bg = Str{kAuraSeedBgFrag};
    out.frag_aura_seed_actor = Str{kAuraSeedActorFrag};
    out.frag_aura_field = Str{kAuraFieldFrag};
    out.frag_aura_resolve = Str{RequireEmbedded("scene/aura_tailored_resolve.frag")};
}

} // namespace

SceneShaderSources BuildSceneShaderSources(PresentationFilter filter) {
    const Str frag_header{RequireEmbedded("common/scene_header.glsl")};
    const Str hd_header{RequireEmbedded("scene/hd_header.glsl")};
    const Str world_header = MakeNoPerspectiveHeader(frag_header);
    const Str world_hd_header = MakeNoPerspectiveHeader(hd_header);
    const Str src_normal{RequireEmbedded("scene/scene.frag")};
    const Str src_cutout{RequireEmbedded("scene/cutout.frag")};
    const Str src_flash{RequireEmbedded("scene/flash.frag")};
    const Str src_flash_cutout{RequireEmbedded("scene/flash_cutout.frag")};
    const Str src_hd_normal{RequireEmbedded("scene/hd.frag")};
    const Str src_hd_cutout{RequireEmbedded("scene/hd_cutout.frag")};
    const StrView kRcvPatch = "    out_receiver = build_receiver_output(out_hdr.a);\n";
    const Str src_hd_flash = InsertGlslSnippet(RequireEmbedded("scene/hd_flash.frag"), "}", true, false, kRcvPatch);
    const Str src_hd_flash_cutout =
        InsertGlslSnippet(RequireEmbedded("scene/hd_flash_cutout.frag"), "}", true, false, kRcvPatch);
    SceneShaderSources out{};
    out.vertex = Str{RequireEmbedded("scene/scene.vert")};
    out.world_vertex = Str{RequireEmbedded("scene/world.vert")};
    out.world_vertex_precise = MakePerspectiveWorldVertex(out.world_vertex);
    out.world_frag_normal = world_header + src_normal;
    out.world_frag_cutout = world_header + src_cutout;
    out.world_frag_flash = world_header + src_flash;
    out.world_frag_flash_cutout = world_header + src_flash_cutout;
    out.world_frag_hd_normal = world_hd_header + src_hd_normal;
    out.world_frag_hd_cutout = world_hd_header + src_hd_cutout;
    out.world_frag_hd_flash = world_hd_header + src_hd_flash;
    out.world_frag_hd_flash_cutout = world_hd_header + src_hd_flash_cutout;
    out.frag_normal = frag_header + src_normal;
    out.frag_cutout = frag_header + src_cutout;
    out.frag_flash = frag_header + src_flash;
    out.frag_flash_cutout = frag_header + src_flash_cutout;
    out.frag_mask = frag_header + Str{kMaskBody};
    out.frag_mask_cutout = frag_header + Str{kMaskCutoutBody};
    out.frag_hd_normal = hd_header + src_hd_normal;
    out.frag_hd_cutout = hd_header + src_hd_cutout;
    out.frag_hd_flash = hd_header + src_hd_flash;
    out.frag_hd_flash_cutout = hd_header + src_hd_flash_cutout;
    out.frag_hd_mask = hd_header + Str{kHdMaskBody};
    out.frag_hd_mask_cutout = hd_header + Str{kHdMaskCutoutBody};
    AssignPostAndAuraSources(out);
    out.frag_present = frag_header + Str{RequireEmbedded("post/present_nearest.frag")};
    out.present_id = "scene_present.fs"_id;
    out.present_path = "scene_present.frag";
    if (const PresentVariant variant = SelectPresentVariant(filter); !variant.key.empty()) {
        out.frag_present =
            frag_header + Str{RequireEmbedded("common/present_helpers.glsl")} + Str{RequireEmbedded(variant.key)};
        out.present_id = variant.id;
        out.present_path = variant.path;
    }
    return out;
}

} // namespace client::internal
