#include "bridge.hpp"

#include <algorithm>
#include <string>

namespace android_host {
namespace {

constexpr core::i32 kMinTouchOpacity = 0;
constexpr core::i32 kMaxTouchOpacity = 100;
constexpr core::i32 kMinTouchScale = 50;
constexpr core::i32 kMaxTouchScale = 150;
constexpr core::i32 kMinTouchLayout = 0;
constexpr core::i32 kMaxTouchLayout = 2;
constexpr core::i32 kMinTouchStickMode = 0;
constexpr core::i32 kMaxTouchStickMode = 2;

[[nodiscard]] bool HasPathTraversal(core::StrView uri) {
    if (uri.find("..") != core::StrView::npos) return true;
    const core::Str lower = core::ToLowerAscii(uri);
    return lower.find("%2e%2e") != core::Str::npos;
}

[[nodiscard]] bool IsCueUri(core::StrView uri) {
    const core::usize query_pos = uri.find_first_of("?#");
    const core::StrView stripped = query_pos == core::StrView::npos ? uri : uri.substr(0u, query_pos);
    const core::Str lower = core::ToLowerAscii(core::TrimAscii(stripped));
    return lower.ends_with(".cue");
}

} // namespace

void TouchPadConfig::Clamp() noexcept {
    opacity = std::clamp(opacity, kMinTouchOpacity, kMaxTouchOpacity);
    scale = std::clamp(scale, kMinTouchScale, kMaxTouchScale);
    layout = std::clamp(layout, kMinTouchLayout, kMaxTouchLayout);
    stick_mode = std::clamp(stick_mode, kMinTouchStickMode, kMaxTouchStickMode);
}

void TouchLifecycleState::ReleaseAllTouches() noexcept {
    active_pointer_mask = 0u;
}

void TouchLifecycleState::OnPause() noexcept {
    paused = true;
    ReleaseAllTouches();
}

void TouchLifecycleState::OnResume() noexcept {
    paused = false;
    low_memory_trimmed = false;
    ReleaseAllTouches();
}

void TouchLifecycleState::OnAudioFocusLost() noexcept {
    audio_interrupted = true;
}

void TouchLifecycleState::OnAudioFocusGained() noexcept {
    audio_interrupted = false;
}

void TouchLifecycleState::OnLowMemory() noexcept {
    low_memory_trimmed = true;
}

core::Str NormalizeSafUri(core::StrView uri) {
    constexpr core::StrView kFilePrefix = "file://";
    constexpr core::StrView kContentPrefix = "content://";
    if (uri.starts_with(kFilePrefix)) {
        return core::Str{uri.substr(kFilePrefix.size())};
    }
    if (uri.starts_with(kContentPrefix)) {
        core::Str out{"saf:/"};
        out.append(uri.substr(kContentPrefix.size()));
        return out;
    }
    return core::Str{uri};
}

SafeViewportRect ComputeTouchSafeViewport(core::UVec2 display_px, core::i32 inset_left, core::i32 inset_top,
                                          core::i32 inset_right, core::i32 inset_bottom) noexcept {
    const core::i32 w = std::max<core::i32>(1, static_cast<core::i32>(display_px.x));
    const core::i32 h = std::max<core::i32>(1, static_cast<core::i32>(display_px.y));
    const core::i32 left = std::clamp(inset_left, 0, w - 1);
    const core::i32 top = std::clamp(inset_top, 0, h - 1);
    const core::i32 right = std::clamp(inset_right, 0, w - left - 1);
    const core::i32 bottom = std::clamp(inset_bottom, 0, h - top - 1);
    return SafeViewportRect{
        .x = left,
        .y = top,
        .width = std::max(1, w - left - right),
        .height = std::max(1, h - top - bottom),
    };
}

std::vector<core::Str> BuildAndroidClientArgs(const AndroidLaunchParams& params) {
    std::vector<core::Str> args{};
    args.emplace_back("android_client");
    if (!params.disc_uri.empty()) {
        args.emplace_back("--disc");
        args.emplace_back(NormalizeSafUri(params.disc_uri));
    }
    if (!params.save_dir.empty()) {
        args.emplace_back("--save-dir");
        args.emplace_back(params.save_dir);
    }
    if (!params.difficulty.empty()) {
        args.emplace_back("--difficulty");
        args.emplace_back(params.difficulty);
    }
    if (params.dragon_tier >= 0) {
        args.emplace_back("--dragon-tier");
        args.emplace_back(std::to_string(params.dragon_tier));
    }
    if (params.widescreen) {
        args.emplace_back("--widescreen");
        args.emplace_back("on");
    }
    if (params.mute) args.emplace_back("--mute");
    if (params.vanilla) args.emplace_back("--vanilla");
    return args;
}

core::Expected<void, core::Str> ValidateAndroidDiscImport(const AndroidDiscImportRequest& req) {
    const core::StrView primary = core::TrimAscii(req.primary_uri);
    if (primary.empty()) {
        return std::unexpected(core::Str{"android disc import primary_uri is empty"});
    }
    if (!req.grant_persisted) {
        return std::unexpected(core::Str{"android disc import requires a persisted SAF URI permission grant"});
    }
    if (HasPathTraversal(primary)) {
        return std::unexpected(core::Str{"android disc import primary_uri contains path traversal"});
    }
    if (req.byte_size == 0u) {
        return std::unexpected(core::Str{"android disc import byte_size must be non-zero"});
    }

    bool has_non_empty_companion = false;
    for (const core::Str& companion : req.companion_uris) {
        const core::StrView trimmed = core::TrimAscii(companion);
        if (trimmed.empty()) continue;
        if (HasPathTraversal(trimmed)) {
            return std::unexpected(core::Str{"android disc import companion_uri contains path traversal"});
        }
        has_non_empty_companion = true;
    }

    if (IsCueUri(primary) && !has_non_empty_companion) {
        return std::unexpected(core::Str{"android disc import .cue sheet requires at least one companion track URI"});
    }
    return {};
}

} // namespace android_host
