#pragma once

#include <cstdint>

namespace bof3::video {

// Borrowed until the next bind or unbind. Resolve returns a fourfold RGBA image.
// Change generation whenever a context's contents or resolver change, including
// when reusing a context address. Zero disables reuse between binds.
struct TextureSource {
    void* context{};
    bool (*resolve)(void*, std::uint32_t width, std::uint32_t height, const std::uint32_t* native,
                    std::uint32_t* output) noexcept {};
    bool (*contains)(void*, std::uint32_t width, std::uint32_t height) noexcept {};
    std::uint64_t generation{};
    bool high_resolution{};
};

} // namespace bof3::video
