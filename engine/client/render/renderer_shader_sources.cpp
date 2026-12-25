#include "renderer_shader_sources.hpp"

#include <engine/client/shader_library.hpp>

namespace client::detail {

namespace {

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

} // namespace

SceneShaderSources BuildSceneShaderSources(PresentationFilter filter) {
    const Str frag_header{RequireEmbedded("common/scene_header.glsl")};
    const Str hd_header{RequireEmbedded("scene/scene_hd_header.glsl")};
    const Str world_header = MakeNoPerspectiveHeader(frag_header);
    const Str world_hd_header = MakeNoPerspectiveHeader(hd_header);
    const Str src_normal{RequireEmbedded("scene/scene.frag")};
    const Str src_cutout{RequireEmbedded("scene/scene_cutout.frag")};
    const Str src_flash{RequireEmbedded("scene/scene_flash.frag")};
    const Str src_flash_cutout{RequireEmbedded("scene/scene_flash_cutout.frag")};
    const Str src_hd_normal{RequireEmbedded("scene/scene_hd.frag")};
    const Str src_hd_cutout{RequireEmbedded("scene/scene_hd_cutout.frag")};
    const Str src_hd_flash{RequireEmbedded("scene/scene_hd_flash.frag")};
    const Str src_hd_flash_cutout{RequireEmbedded("scene/scene_hd_flash_cutout.frag")};
    SceneShaderSources out{};
    out.vertex = Str{RequireEmbedded("scene/scene.vert")};
    out.world_vertex = Str{RequireEmbedded("scene/scene_world.vert")};
    // Match legacy screen-space affine interpolation (gl_Position.w == 1.0) while keeping w == cz clipping.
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
    out.frag_hd_normal = hd_header + src_hd_normal;
    out.frag_hd_cutout = hd_header + src_hd_cutout;
    out.frag_hd_flash = hd_header + src_hd_flash;
    out.frag_hd_flash_cutout = hd_header + src_hd_flash_cutout;
    out.fullscreen_vert = Str{RequireEmbedded("post/fullscreen.vert")};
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

} // namespace client::detail
