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

[[nodiscard]] Str PatchHdFlashReceiver(StrView body) {
    Str out{body};
    if (const usize pos = out.rfind('}'); pos != Str::npos) {
        out.insert(pos, "    out_receiver = build_receiver_output(out_hdr.a);\n");
    }
    return out;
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
    const Str src_hd_flash = PatchHdFlashReceiver(RequireEmbedded("scene/hd_flash.frag"));
    const Str src_hd_flash_cutout = PatchHdFlashReceiver(RequireEmbedded("scene/hd_flash_cutout.frag"));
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
