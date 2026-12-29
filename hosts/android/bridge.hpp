#pragma once

#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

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

struct AndroidDiscImportRequest {
    core::Str primary_uri{};
    std::vector<core::Str> companion_uris{};
    bool grant_persisted = false;
    core::u64 byte_size = 0u;
};

struct TouchPadConfig {
    core::i32 opacity = 65;
    core::i32 scale = 100;
    core::i32 layout = 1;
    core::i32 stick_mode = 0;
    bool auto_dim = true;
    bool haptics = true;

    void Clamp() noexcept;
};

struct TouchLifecycleState {
    core::u32 active_pointer_mask = 0u;
    bool paused = false;
    bool audio_interrupted = false;
    bool low_memory_trimmed = false;

    void ReleaseAllTouches() noexcept;
    void OnPause() noexcept;
    void OnResume() noexcept;
    void OnAudioFocusLost() noexcept;
    void OnAudioFocusGained() noexcept;
    void OnLowMemory() noexcept;
};

[[nodiscard]] core::Str NormalizeSafUri(core::StrView uri);
[[nodiscard]] SafeViewportRect ComputeTouchSafeViewport(core::UVec2 display_px, core::i32 inset_left,
                                                        core::i32 inset_top, core::i32 inset_right,
                                                        core::i32 inset_bottom) noexcept;
[[nodiscard]] std::vector<core::Str> BuildAndroidClientArgs(const AndroidLaunchParams& params);
[[nodiscard]] core::Expected<void, core::Str> ValidateAndroidDiscImport(const AndroidDiscImportRequest& req);

} // namespace android_host
