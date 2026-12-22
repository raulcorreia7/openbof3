#include <engine/core/format_adapters.hpp>
#include <engine/core/vfs.hpp>
#include <foundation/base/bytes.hpp>

#include "codecs.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>

namespace engine::core::detail {

namespace {

struct Ktx2UncompressedLayout {
    u8 channels = 0;
    bool bgr = false;
};

[[nodiscard]] constexpr Ktx2UncompressedLayout ktx2_uncompressed_layout(u32 vk_format) noexcept {
    switch (vk_format) {
    case 9u:  // VK_FORMAT_R8_UNORM
    case 15u: // VK_FORMAT_R8_SRGB
        return {1u, false};
    case 16u: // VK_FORMAT_R8G8_UNORM
    case 22u: // VK_FORMAT_R8G8_SRGB
        return {2u, false};
    case 23u: // VK_FORMAT_R8G8B8_UNORM
    case 29u: // VK_FORMAT_R8G8B8_SRGB
        return {3u, false};
    case 30u: // VK_FORMAT_B8G8R8_UNORM
    case 36u: // VK_FORMAT_B8G8R8_SRGB
        return {3u, true};
    case 37u: // VK_FORMAT_R8G8B8A8_UNORM
    case 43u: // VK_FORMAT_R8G8B8A8_SRGB
        return {4u, false};
    case 44u: // VK_FORMAT_B8G8R8A8_UNORM
    case 50u: // VK_FORMAT_B8G8R8A8_SRGB
        return {4u, true};
    default:
        return {};
    }
}

[[nodiscard]] bool checked_mul_u64(u64 a, u64 b, u64& out) noexcept {
    if (a != 0u && b > std::numeric_limits<u64>::max() / a) return false;
    out = a * b;
    return true;
}

[[nodiscard]] bool ktx2_expected_level_bytes(const DecodedKtx2Header& hdr, u32 level, u32 channels, u64& out) noexcept {
    const u64 width = std::max<u64>(1u, static_cast<u64>(hdr.pixel_width) >> level);
    const u64 height = std::max<u64>(1u, static_cast<u64>(hdr.pixel_height) >> level);
    const u64 depth = hdr.pixel_depth == 0u ? 1u : std::max<u64>(1u, static_cast<u64>(hdr.pixel_depth) >> level);
    const u64 layers = std::max(1u, hdr.layer_count);
    const u64 faces = std::max(1u, hdr.face_count);

    u64 total = width;
    if (!checked_mul_u64(total, height, total) || !checked_mul_u64(total, depth, total) ||
        !checked_mul_u64(total, layers, total) || !checked_mul_u64(total, faces, total) ||
        !checked_mul_u64(total, channels, total)) {
        return false;
    }
    out = total;
    return true;
}

void expand_ktx2_rgba8(ByteSpan source, u64 pixel_count, Ktx2UncompressedLayout layout, std::vector<byte>& out) {
    const auto pixels = static_cast<usize>(pixel_count);
    out.resize(pixels * 4u);
    const auto* src = reinterpret_cast<const u8*>(source.data());
    for (usize i = 0; i < pixels; ++i) {
        const u8* p = src + i * layout.channels;
        u8 r = p[0];
        u8 g = layout.channels >= 2u ? p[1] : 0u;
        u8 b = layout.channels >= 3u ? p[2] : 0u;
        const u8 a = layout.channels == 4u ? p[3] : 0xFFu;
        if (layout.bgr) std::swap(r, b);

        byte* dst = out.data() + i * 4u;
        dst[0] = static_cast<byte>(r);
        dst[1] = static_cast<byte>(g);
        dst[2] = static_cast<byte>(b);
        dst[3] = static_cast<byte>(a);
    }
}
[[nodiscard]] bool validate_ktx2_header(const DecodedKtx2Header& hdr) noexcept {
    const u32 max_dimension = std::max({hdr.pixel_width, hdr.pixel_height, hdr.pixel_depth});
    return image_dimensions_allowed(hdr.pixel_width, hdr.pixel_height) &&
           (hdr.face_count <= 1u || hdr.face_count == 6u) && hdr.supercompression_scheme <= 3u &&
           !std::cmp_greater(hdr.level_count, std::bit_width(max_dimension));
}

[[nodiscard]] bool parse_ktx2_levels(ByteSpan raw, DecodedKtx2Header& hdr, Ktx2UncompressedLayout layout) {
    const bool validate_level_sizes =
        layout.channels != 0u && (hdr.supercompression_scheme == 0u || hdr.supercompression_scheme == 2u);
    const u32 level_entries = std::max(1u, hdr.level_count);
    if (level_entries > (raw.size() - 80u) / 24u) return false;
    const usize level_table_end = 80u + static_cast<usize>(level_entries) * 24u;

    hdr.levels.reserve(level_entries);
    for (u32 i = 0; i < level_entries; ++i) {
        const usize off = 80u + static_cast<usize>(i) * 24u;
        const DecodedKtx2Level lvl{
            foundation::base::load_le<u64>(raw.data() + off),
            foundation::base::load_le<u64>(raw.data() + off + 8u),
            foundation::base::load_le<u64>(raw.data() + off + 16u),
        };
        if (lvl.byte_offset < level_table_end || lvl.byte_offset > raw.size() || lvl.byte_length == 0 ||
            lvl.byte_length > raw.size() - lvl.byte_offset) {
            return false;
        }
        if (validate_level_sizes) {
            u64 expected_bytes = 0;
            if (!ktx2_expected_level_bytes(hdr, i, layout.channels, expected_bytes) ||
                lvl.uncompressed_byte_length != expected_bytes ||
                (hdr.supercompression_scheme == 0u && lvl.byte_length != expected_bytes)) {
                return false;
            }
        }
        hdr.levels.push_back(lvl);
    }
    return true;
}

[[nodiscard]] bool decode_ktx2_level0_rgba8(ByteSpan raw, DecodedKtx2Header& hdr, Ktx2UncompressedLayout layout) {
    // Decode uncompressed or Zstd-supercompressed 8-bit color formats to tightly packed RGBA8 level 0.
    if (layout.channels == 0u || hdr.pixel_depth != 0u || hdr.layer_count != 0u || hdr.face_count > 1u) {
        return true;
    }
    const auto& l0 = hdr.levels[0];
    const ByteSpan slice = raw.subspan(static_cast<usize>(l0.byte_offset), static_cast<usize>(l0.byte_length));
    const u64 pixel_count = static_cast<u64>(hdr.pixel_width) * hdr.pixel_height;
    const auto expected_source = static_cast<usize>(pixel_count * layout.channels);

    if (hdr.supercompression_scheme == 0u) {
        expand_ktx2_rgba8(slice, pixel_count, layout, hdr.rgba8_level0);
    } else if (hdr.supercompression_scheme == 2u) {
        auto inflated = zstd_decompress(slice, expected_source);
        if (!inflated || inflated->size() != expected_source) {
            return false;
        }
        expand_ktx2_rgba8(ByteSpan{inflated->data(), inflated->size()}, pixel_count, layout, hdr.rgba8_level0);
    }
    return true;
}
} // namespace

Expected<AssetPayload, AssetError> decode_ktx2(ByteSpan raw) {
    static constexpr u8 kKtx2Magic[12] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
    if (raw.size() < 80u || std::memcmp(raw.data(), kKtx2Magic, 12) != 0) {
        return std::unexpected(AssetError::DecodeFailed);
    }

    auto read_u32 = [&](usize off) noexcept -> u32 { return foundation::base::load_le<u32>(raw.data() + off); };

    auto hdr = std::make_shared<DecodedKtx2Header>();
    hdr->vk_format = read_u32(12);
    hdr->type_size = read_u32(16);
    hdr->pixel_width = read_u32(20);
    hdr->pixel_height = read_u32(24);
    hdr->pixel_depth = read_u32(28);
    hdr->layer_count = read_u32(32);
    hdr->face_count = read_u32(36);
    hdr->level_count = read_u32(40);
    hdr->supercompression_scheme = read_u32(44);

    if (!validate_ktx2_header(*hdr)) {
        return std::unexpected(AssetError::DecodeFailed);
    }
    const Ktx2UncompressedLayout layout = ktx2_uncompressed_layout(hdr->vk_format);
    if (!parse_ktx2_levels(raw, *hdr, layout) || !decode_ktx2_level0_rgba8(raw, *hdr, layout)) {
        return std::unexpected(AssetError::DecodeFailed);
    }

    AssetPayload out{};
    out.format = kFormatKtx2;
    // Avoid duplicating uncompressed/decoded RGBA8 bytes in both out.bytes and hdr->rgba8_level0.
    if (hdr->rgba8_level0.empty()) {
        out.bytes.assign(raw.begin(), raw.end());
    }
    out.custom = std::move(hdr);
    return out;
}

} // namespace engine::core::detail
