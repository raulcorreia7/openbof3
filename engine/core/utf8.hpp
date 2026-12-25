#pragma once

#include <engine/core/scalars.hpp>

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

inline void AppendUtf8Codepoint(std::string& out, u32 cp) {
    constexpr u32 kMaxUnicode = 0x10FFFFu;
    constexpr u32 kSurrogateMin = 0xD800u;
    constexpr u32 kSurrogateMax = 0xDFFFu;
    constexpr u32 kReplacement = 0xFFFDu;
    constexpr u32 kMaxOneByte = 0x7Fu;
    constexpr u32 kMaxTwoByte = 0x7FFu;
    constexpr u32 kMaxThreeByte = 0xFFFFu;
    constexpr u32 kTwoByteTag = 0xC0u;
    constexpr u32 kTwoByteMask = 0x1Fu;
    constexpr u32 kThreeByteTag = 0xE0u;
    constexpr u32 kThreeByteMask = 0x0Fu;
    constexpr u32 kFourByteTag = 0xF0u;
    constexpr u32 kFourByteMask = 0x07u;
    constexpr u32 kContTag = 0x80u;
    constexpr u32 kContMask = 0x3Fu;
    constexpr u32 kShift1 = 6u;
    constexpr u32 kShift2 = 12u;
    constexpr u32 kShift3 = 18u;

    if (cp == 0u || cp > kMaxUnicode || (cp >= kSurrogateMin && cp <= kSurrogateMax)) {
        cp = kReplacement;
    }
    if (cp <= kMaxOneByte) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= kMaxTwoByte) {
        out.push_back(static_cast<char>(kTwoByteTag | ((cp >> kShift1) & kTwoByteMask)));
        out.push_back(static_cast<char>(kContTag | (cp & kContMask)));
    } else if (cp <= kMaxThreeByte) {
        out.push_back(static_cast<char>(kThreeByteTag | ((cp >> kShift2) & kThreeByteMask)));
        out.push_back(static_cast<char>(kContTag | ((cp >> kShift1) & kContMask)));
        out.push_back(static_cast<char>(kContTag | (cp & kContMask)));
    } else {
        out.push_back(static_cast<char>(kFourByteTag | ((cp >> kShift3) & kFourByteMask)));
        out.push_back(static_cast<char>(kContTag | ((cp >> kShift2) & kContMask)));
        out.push_back(static_cast<char>(kContTag | ((cp >> kShift1) & kContMask)));
        out.push_back(static_cast<char>(kContTag | (cp & kContMask)));
    }
}

} // namespace core
