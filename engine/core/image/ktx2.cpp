#include <engine/core/bytes.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/vfs/async_vfs.hpp>

#include "../format/codecs.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>

namespace core::detail {

namespace {

constexpr u32 kVkFormatR8Unorm = 9u;
constexpr u32 kVkFormatR8Srgb = 15u;
constexpr u32 kVkFormatR8G8Unorm = 16u;
constexpr u32 kVkFormatR8G8Srgb = 22u;
constexpr u32 kVkFormatR8G8B8Unorm = 23u;
constexpr u32 kVkFormatR8G8B8Srgb = 29u;
constexpr u32 kVkFormatB8G8R8Unorm = 30u;
constexpr u32 kVkFormatB8G8R8Srgb = 36u;
constexpr u32 kVkFormatR8G8B8A8Unorm = 37u;
constexpr u32 kVkFormatR8G8B8A8Srgb = 43u;
constexpr u32 kVkFormatB8G8R8A8Unorm = 44u;
constexpr u32 kVkFormatB8G8R8A8Srgb = 50u;
constexpr u8 kRgbChannels = 3u;
constexpr u32 kCubemapFaceCount = 6u;
constexpr u32 kMaxSupercompressionScheme = 3u;
constexpr usize kKtx2MagicBytes = 12u;
constexpr usize kKtx2HeaderBytes = 80u;
constexpr usize kKtx2LevelEntryBytes = 24u;
constexpr usize kHdrVkFormatOff = 12u, kHdrTypeSizeOff = 16u, kHdrWidthOff = 20u;
constexpr usize kHdrHeightOff = 24u, kHdrDepthOff = 28u, kHdrLayerCountOff = 32u;
constexpr usize kHdrFaceCountOff = 36u, kHdrLevelCountOff = 40u, kHdrSupercompOff = 44u;
constexpr usize kRgbaAlphaChannelIdx = 3u;

struct KTX2UncompressedLayout {
    u8 channels = 0;
    bool bgr = false;
};

[[nodiscard]] constexpr KTX2UncompressedLayout Ktx2UncompressedLayout(u32 vk_format) noexcept {
    switch (vk_format) {
    case kVkFormatR8Unorm:
    case kVkFormatR8Srgb:
        return {1u, false};
    case kVkFormatR8G8Unorm:
    case kVkFormatR8G8Srgb:
        return {2u, false};
    case kVkFormatR8G8B8Unorm:
    case kVkFormatR8G8B8Srgb:
        return {kRgbChannels, false};
    case kVkFormatB8G8R8Unorm:
    case kVkFormatB8G8R8Srgb:
        return {kRgbChannels, true};
    case kVkFormatR8G8B8A8Unorm:
    case kVkFormatR8G8B8A8Srgb:
        return {static_cast<u8>(kRgbaChannels), false};
    case kVkFormatB8G8R8A8Unorm:
    case kVkFormatB8G8R8A8Srgb:
        return {static_cast<u8>(kRgbaChannels), true};
    default:
        return {};
    }
}

[[nodiscard]] bool CheckedMulU64(u64 a, u64 b, u64& out) noexcept {
    if (a != 0u && b > std::numeric_limits<u64>::max() / a) return false;
    out = a * b;
    return true;
}

[[nodiscard]] bool Ktx2ExpectedLevelBytes(const DecodedKTX2Header& hdr, u32 level, u32 channels, u64& out) noexcept {
    const u64 width = std::max<u64>(1u, static_cast<u64>(hdr.pixel_width) >> level);
    const u64 height = std::max<u64>(1u, static_cast<u64>(hdr.pixel_height) >> level);
    const u64 depth = hdr.pixel_depth == 0u ? 1u : std::max<u64>(1u, static_cast<u64>(hdr.pixel_depth) >> level);
    const u64 layers = std::max(1u, hdr.layer_count);
    const u64 faces = std::max(1u, hdr.face_count);

    u64 total = width;
    if (!CheckedMulU64(total, height, total) || !CheckedMulU64(total, depth, total) ||
        !CheckedMulU64(total, layers, total) || !CheckedMulU64(total, faces, total) ||
        !CheckedMulU64(total, channels, total)) {
        return false;
    }
    out = total;
    return true;
}

void ExpandKtx2Rgba8(ByteSpan source, u64 pixel_count, KTX2UncompressedLayout layout, std::vector<byte>& out) {
    const auto pixels = static_cast<usize>(pixel_count);
    out.resize(pixels * kRgbaChannels);
    const auto* src = reinterpret_cast<const u8*>(source.data());
    for (usize i = 0; i < pixels; ++i) {
        const u8* p = src + i * layout.channels;
        u8 r = p[0];
        u8 g = layout.channels >= 2u ? p[1] : 0u;
        u8 b = layout.channels >= kRgbChannels ? p[2] : 0u;
        const u8 a = layout.channels == kRgbaChannels ? p[kRgbaAlphaChannelIdx] : 0xFFu;
        if (layout.bgr) std::swap(r, b);

        byte* dst = out.data() + i * kRgbaChannels;
        dst[0] = static_cast<byte>(r);
        dst[1] = static_cast<byte>(g);
        dst[2] = static_cast<byte>(b);
        dst[kRgbaAlphaChannelIdx] = static_cast<byte>(a);
    }
}
[[nodiscard]] bool ValidateKtx2Header(const DecodedKTX2Header& hdr) noexcept {
    const u32 max_dimension = std::max({hdr.pixel_width, hdr.pixel_height, hdr.pixel_depth});
    return ImageDimensionsAllowed(hdr.pixel_width, hdr.pixel_height) &&
           (hdr.face_count <= 1u || hdr.face_count == kCubemapFaceCount) &&
           hdr.supercompression_scheme <= kMaxSupercompressionScheme &&
           !std::cmp_greater(hdr.level_count, std::bit_width(max_dimension));
}

[[nodiscard]] bool ParseKtx2Levels(ByteSpan raw, DecodedKTX2Header& hdr, KTX2UncompressedLayout layout) {
    const bool validate_level_sizes =
        layout.channels != 0u && (hdr.supercompression_scheme == 0u || hdr.supercompression_scheme == 2u);
    const u32 level_entries = std::max(1u, hdr.level_count);
    if (level_entries > (raw.size() - kKtx2HeaderBytes) / kKtx2LevelEntryBytes) return false;
    const usize level_table_end = kKtx2HeaderBytes + static_cast<usize>(level_entries) * kKtx2LevelEntryBytes;

    hdr.levels.reserve(level_entries);
    for (u32 i = 0; i < level_entries; ++i) {
        const usize off = kKtx2HeaderBytes + static_cast<usize>(i) * kKtx2LevelEntryBytes;
        const DecodedKTX2Level lvl{
            core::LoadLe<u64>(raw.data() + off),
            core::LoadLe<u64>(raw.data() + off + 8u),
            core::LoadLe<u64>(raw.data() + off + 16u),
        };
        if (lvl.byte_offset < level_table_end || lvl.byte_offset > raw.size() || lvl.byte_length == 0 ||
            lvl.byte_length > raw.size() - lvl.byte_offset) {
            return false;
        }
        if (validate_level_sizes) {
            u64 expected_bytes = 0;
            if (!Ktx2ExpectedLevelBytes(hdr, i, layout.channels, expected_bytes) ||
                lvl.uncompressed_byte_length != expected_bytes ||
                (hdr.supercompression_scheme == 0u && lvl.byte_length != expected_bytes)) {
                return false;
            }
        }
        hdr.levels.push_back(lvl);
    }
    return true;
}

[[nodiscard]] bool DecodeKtx2Level0Rgba8(ByteSpan raw, DecodedKTX2Header& hdr, KTX2UncompressedLayout layout) {
    // Decode uncompressed or Zstd-supercompressed 8-bit color formats to tightly packed RGBA8 level 0.
    if (layout.channels == 0u || hdr.pixel_depth != 0u || hdr.layer_count != 0u || hdr.face_count > 1u) {
        return true;
    }
    const auto& l0 = hdr.levels[0];
    const ByteSpan slice = raw.subspan(static_cast<usize>(l0.byte_offset), static_cast<usize>(l0.byte_length));
    const u64 pixel_count = static_cast<u64>(hdr.pixel_width) * hdr.pixel_height;
    const auto expected_source = static_cast<usize>(pixel_count * layout.channels);

    if (hdr.supercompression_scheme == 0u) {
        ExpandKtx2Rgba8(slice, pixel_count, layout, hdr.rgba8_level0);
    } else if (hdr.supercompression_scheme == 2u) {
        auto inflated = io::ZstdDecompress(slice, expected_source);
        if (!inflated || inflated->size() != expected_source) {
            return false;
        }
        ExpandKtx2Rgba8(ByteSpan{inflated->data(), inflated->size()}, pixel_count, layout, hdr.rgba8_level0);
    }
    return true;
}
} // namespace

Expected<AssetPayload, AssetError> DecodeKtx2(ByteSpan raw) {
    static constexpr u8 kKtx2Magic[kKtx2MagicBytes] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32,
                                                       0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
    if (raw.size() < kKtx2HeaderBytes || std::memcmp(raw.data(), kKtx2Magic, kKtx2MagicBytes) != 0) {
        return std::unexpected(AssetError::DecodeFailed);
    }

    auto read_u32 = [&](usize off) noexcept -> u32 { return core::LoadLe<u32>(raw.data() + off); };

    auto hdr = std::make_shared<DecodedKTX2Header>();
    hdr->vk_format = read_u32(kHdrVkFormatOff);
    hdr->type_size = read_u32(kHdrTypeSizeOff);
    hdr->pixel_width = read_u32(kHdrWidthOff);
    hdr->pixel_height = read_u32(kHdrHeightOff);
    hdr->pixel_depth = read_u32(kHdrDepthOff);
    hdr->layer_count = read_u32(kHdrLayerCountOff);
    hdr->face_count = read_u32(kHdrFaceCountOff);
    hdr->level_count = read_u32(kHdrLevelCountOff);
    hdr->supercompression_scheme = read_u32(kHdrSupercompOff);

    if (!ValidateKtx2Header(*hdr)) {
        return std::unexpected(AssetError::DecodeFailed);
    }
    const KTX2UncompressedLayout layout = Ktx2UncompressedLayout(hdr->vk_format);
    if (!ParseKtx2Levels(raw, *hdr, layout) || !DecodeKtx2Level0Rgba8(raw, *hdr, layout)) {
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

} // namespace core::detail
