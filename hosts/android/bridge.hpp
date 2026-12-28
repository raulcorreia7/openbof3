#pragma once

#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace android_host {

struct SafeViewportRect {
    core::i32 x = 0;
    core::i32 y = 0;
    core::i32 width = 1;
    core::i32 height = 1;
};

struct AndroidLaunchParams {
    core::Str disc_uri{};
    core::Str save_dir{};
    core::Str difficulty{};
    core::i32 dragon_tier = -1;
    bool widescreen = true;
    bool mute = false;
    bool vanilla = false;
};

[[nodiscard]] core::Str NormalizeSafUri(core::StrView uri);
[[nodiscard]] SafeViewportRect ComputeTouchSafeViewport(core::UVec2 display_px, core::i32 inset_left,
                                                        core::i32 inset_top, core::i32 inset_right,
                                                        core::i32 inset_bottom) noexcept;
[[nodiscard]] std::vector<core::Str> BuildAndroidClientArgs(const AndroidLaunchParams& params);

} // namespace android_host
