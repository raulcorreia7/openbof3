#pragma once

// Internal helpers shared across the updater translation units.

#include <engine/client/updater/updater.hpp>

#include <algorithm>

namespace client::updater::internal {

inline constexpr core::u8 kMinPrintableAscii = 0x20u;

[[nodiscard]] inline bool HasControlChars(core::StrView text) noexcept {
    return std::ranges::any_of(text,
                               [](core::c8 ch) noexcept { return static_cast<core::u8>(ch) < kMinPrintableAscii; });
}

[[nodiscard]] inline bool ContainsPathTraversal(core::StrView path) noexcept {
    core::usize pos = 0u;
    while (pos <= path.size()) {
        const core::usize sep = path.find_first_of("/\\", pos);
        const core::StrView seg = sep == core::StrView::npos ? path.substr(pos) : path.substr(pos, sep - pos);
        if (seg == "..") return true;
        if (sep == core::StrView::npos) break;
        pos = sep + 1u;
    }
    return false;
}

[[nodiscard]] inline core::StrView TrimHorizontalSpace(core::StrView text) noexcept {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1u);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1u);
    return text;
}

[[nodiscard]] inline core::StrView TakeNextLine(core::StrView text, core::usize& pos) noexcept {
    const core::usize end = text.find('\n', pos);
    core::StrView line = end == core::StrView::npos ? text.substr(pos) : text.substr(pos, end - pos);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1u);
    pos = end == core::StrView::npos ? text.size() : end + 1u;
    return line;
}

[[nodiscard]] core::Expected<void, core::Str> ValidateFetchResponse(const UpdateFetchResponse& resp,
                                                                    core::usize max_bytes, bool allow_custom_source);
[[nodiscard]] core::Expected<void, core::Str> ValidateReleaseUrls(const ReleaseInfo& info, bool allow_custom_source);

} // namespace client::updater::internal
