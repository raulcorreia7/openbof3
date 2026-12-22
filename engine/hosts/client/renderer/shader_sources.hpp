#pragma once

#include "internal.hpp"

namespace client::detail {

struct SceneShaderSources {
    Str vertex;
    Str frag_normal;
    Str frag_cutout;
    Str frag_flash;
    Str frag_flash_cutout;
    Str frag_present;
    StrID present_id{};
    cstr present_path = nullptr;
};

[[nodiscard]] SceneShaderSources BuildSceneShaderSources(PresentationFilter filter);

} // namespace client::detail
