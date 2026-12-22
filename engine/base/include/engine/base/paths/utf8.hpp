#pragma once

#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

// Narrow filesystem paths use the active code page on Windows. The engine exchanges UTF-8 bytes.
// An invalid native conversion or embedded NUL must not select a different path.
namespace core {

[[nodiscard]] inline std::filesystem::path PathFromUtf8(std::string_view text) noexcept {
    if (text.contains('\0')) return {};
    try {
        return std::filesystem::path{std::u8string{text.begin(), text.end()}};
    } catch (...) {
        return {};
    }
}

[[nodiscard]] inline std::string PathToUtf8(const std::filesystem::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

} // namespace core
