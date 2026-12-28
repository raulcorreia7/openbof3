#pragma once

#include "renderer_internal.hpp"

namespace client::internal {

struct SceneShaderSources {
    Str vertex;
    Str world_vertex;
    Str world_frag_normal;
    Str world_frag_cutout;
    Str world_frag_flash;
    Str world_frag_flash_cutout;
    Str world_frag_hd_normal;
    Str world_frag_hd_cutout;
    Str world_frag_hd_flash;
    Str world_frag_hd_flash_cutout;
    Str frag_normal;
    Str frag_cutout;
    Str frag_flash;
    Str frag_flash_cutout;
    Str frag_mask;
    Str frag_mask_cutout;
    Str frag_present;
    Str frag_hd_normal;
    Str frag_hd_cutout;
    Str frag_hd_flash;
    Str frag_hd_flash_cutout;
    Str frag_hd_mask;
    Str frag_hd_mask_cutout;
    Str fullscreen_vert;
    Str frag_bloom_extract;
    Str frag_bloom_blur;
    Str frag_hd2d_composite;
    StrID present_id{};
    cstr present_path = nullptr;
};

[[nodiscard]] SceneShaderSources BuildSceneShaderSources(PresentationFilter filter);

} // namespace client::internal
