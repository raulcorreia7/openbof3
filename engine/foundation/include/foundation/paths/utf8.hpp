#pragma once

#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

// Narrow filesystem paths use the active code page on Windows. The engine exchanges UTF-8 bytes.
// An invalid native conversion or embedded NUL must not select a different path.
namespace foundation::paths {

[[nodiscard]] inline std::filesystem::path path_from_utf8(std::string_view text) noexcept {
    if (text.contains('\0')) return {};
    try {
        return std::filesystem::path{std::u8string{text.begin(), text.end()}};
    } catch (...) {
        return {};
    }
}

[[nodiscard]] inline std::string path_to_utf8(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

} // namespace foundation::paths
