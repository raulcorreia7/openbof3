#pragma once

#include <bof3/types.hpp>
#include <engine/base/format_adapters.hpp>

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace bof3::texture_detail {

using namespace core;
using Image = std::shared_ptr<const core::DecodedImage>;

inline constexpr usize kScale = 4;
inline constexpr usize kMaxEncoded = 16 * 1024 * 1024;
inline constexpr usize kMaxSnapshot = 1024 * 1024 * 1024;
// Mirrors the engine format-adapter guard so oversized keys fail before decoding.
inline constexpr u64 kMaxImageDimension = 16384;
inline constexpr u64 kMaxImagePixels = u64{64} * 1024 * 1024;

enum class TextureFormat : u8 { Png, Jpeg, Bmp, Gif, Tga, Webp, Qoi, Ktx2, Raw };

struct TextureID {
    u32 width;
    u32 height;
    u64 digest;
    bool operator==(const TextureID&) const = default;
};

struct ParsedName {
    TextureID id;
    TextureFormat format{};
};

struct RawLayout {
    u32 width;
    u32 height;
    u64 bytes;
};

struct Hash {
    usize operator()(const TextureID& id) const noexcept { return static_cast<usize>(id.digest); }
};

std::optional<ParsedName> ParseName(std::string_view name);
std::optional<RawLayout> ComputeRawLayout(const TextureID& id) noexcept;
std::optional<RawLayout> ComputeImageLayout(const TextureID& id) noexcept;
Image DecodeSource(const core::FormatRegistry& codecs, TextureFormat format, const RawLayout& layout,
                   std::span<const byte> bytes);
std::string InvalidTextureMessage(TextureFormat format, const std::string& path);

} // namespace bof3::texture_detail
