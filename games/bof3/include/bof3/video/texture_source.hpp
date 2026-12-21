#pragma once

#include <bof3/types.hpp>

#include <cstdint>

namespace bof3::video {

// Borrowed until the next bind or unbind. Resolve returns a fourfold RGBA image.
// Change generation whenever a context's contents or resolver change, including
// when reusing a context address. Zero disables reuse between binds.
struct TextureSource {
    void* context{};
    bool (*resolve)(void*, u32 width, u32 height, const u32* native, u32* output) noexcept {};
    bool (*contains)(void*, u32 width, u32 height) noexcept {};
    u64 generation{};
    bool high_resolution{};
};

} // namespace bof3::video
